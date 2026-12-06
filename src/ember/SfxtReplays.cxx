// The library's Replays service for SFxT (SfxtReplays.hxx).
#include "ember/SfxtReplays.hxx"

#include "ember/ReplayFolder.hxx"
#include "ember/RoomBattle.hxx"
#include "sfxt/Sfxt.hxx"

#include "platform/Utf8.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"

#include <chrono>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace sfxte {

namespace {

namespace fs = std::filesystem;
using sf4e::platform::replays::ArchivedReplay;
using Listing = std::shared_ptr<const std::vector<ArchivedReplay>>;
using Step = sf4e::replaystore::Step;

// The folder's listings, made on a thread of their own at most every two seconds however often they are asked for. Any
// thread asks and reads; Stop ends the thread and waits for a listing in progress (once, at the runtime's stop).
class Lister {
public:
	void Want(const fs::path& folder)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stop_ || folder.empty()) return;
		folder_ = folder;
		wanted_ = true;
		wake_.notify_all();
		if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
	}
	Listing Latest()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return latest_;
	}
	void Stop()
	{
		std::thread thread;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			stop_ = true;
			wake_.notify_all();
			thread = std::move(thread_);
		}
		if (thread.joinable()) thread.join();
	}

private:
	void Run()
	{
		replays::FolderListing listing; // this thread's own
		auto next = std::chrono::steady_clock::now();
		std::unique_lock<std::mutex> lock(mutex_);
		while (!stop_) {
			if (!wanted_) {
				wake_.wait(lock, [this] { return wanted_ || stop_; });
				continue;
			}
			if (std::chrono::steady_clock::now() < next) {
				wake_.wait_until(lock, next, [this] { return stop_; });
				continue;
			}
			wanted_ = false;
			const fs::path folder = folder_;
			lock.unlock();
			Listing listed;
			// Whatever a file or the folder throws ends this listing, not the game.
			try {
				listed = std::make_shared<const std::vector<ArchivedReplay>>(listing.List(folder));
			} catch (const std::exception& e) {
				sfxt::Log("replay: the replays folder was not listed: %s", e.what());
			}
			lock.lock();
			if (listed) latest_ = std::move(listed);
			next = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		}
	}

	std::mutex mutex_;
	std::condition_variable wake_;
	bool wanted_ = false, stop_ = false;
	fs::path folder_;
	Listing latest_;
	std::thread thread_;
};

// The shell's Stop watching asks (AskReplayStop), for the service's status tick.
StopAsk s_stopAsk;

class SfxtReplays final : public ember::game::Replays {
public:
	bool Ready() override { return RoomBattles().Playback().Ready() && status_.step == Step::Idle; }
	const sf4e::replaystore::Status& Status() override { return status_; }

	void Start(const sf4e::replay::Request& request, bool atMainMenu, bool noRoom) override
	{
		// Keep and Import are the runtime's (MarkKept, ImportReplayFile); the screen offers Watch alone of the rest.
		if (request.mode != sf4e::replay::Mode::Watch) {
			sfxt::Log("replay: request %d is not one SFxT Ember takes", static_cast<int>(request.mode));
			return;
		}
		if (status_.step != Step::Idle) return Say("A replay is already playing.", true);
		if (!atMainMenu || !noRoom) return Say("A replay plays from the main menu, out of a room.", true);
		if (const std::optional<std::string> why = RoomBattles().Playback().Play(fs::path(sf4e::platform::Utf8ToWide(request.path.c_str()))))
			return Say("This replay cannot be played: " + *why + ".", true);
		Say({}, false);
		status_.step = Step::Playing;
		++status_.logOpens;
		NewView(true);
	}

	void Tick(bool, bool) override
	{
		if (status_.step != Step::Playing || RoomBattles().Playback().Playing()) return;
		status_.step = Step::Idle;
		++status_.returns;
		NewView(false);
		if (const std::optional<ReplayPlayback::Played> played = RoomBattles().Playback().TakePlayed(); played && played->apartFrom)
			Say("This replay did not play as it was recorded, from frame " + std::to_string(*played->apartFrom) + " on.", true);
		WantListing(); // a replay that was playing as it was recorded may have ended since
	}

	// Each status tick, before the runtime publishes Playback(): Stop acts while the replay's session plays, and an ask
	// for this playback stops it. The pad's View is read by the shell's pad update (SfxtShell), not here.
	void TickPlayback(int, int, bool) override
	{
		ReplayPlayback& playback = RoomBattles().Playback();
		view_.armed = view_.playback && playback.Stoppable();
		if (s_stopAsk.Take(view_.session) && view_.armed) playback.Stop();
	}
	const sf4e::replaytransport::View& Playback() override { return view_; }
	std::shared_ptr<const sf4e::replaylane::Lanes> PlaybackLanes() override { return nullptr; }

	fs::path ArchivePath() override { return RoomBattles().ReplaysFolder(); }
	void WantListing() override { lister_.Want(ArchivePath()); }
	Listing LatestListing() override { return lister_.Latest(); }
	void WantDetail(const std::string&, std::uint64_t) override {}
	sf4e::replayinputs::DetailCompletion LatestDetail() override { return {}; }
	void StopListing() override { lister_.Stop(); }

	void MarkKept(const fs::path& file, bool kept) override { replays::MarkKept(ArchivePath(), file, kept); }
	void MarkSent(const fs::path&) override {}
	void MarkSetClosed(const fs::path&) override {}
	fs::path SetPackPath(const std::string&) override { return {}; }
	std::size_t ImportReplayFile(const fs::path& file) override { return replays::Import(ArchivePath(), file); }
	fs::path ArchiveWatchPath(const std::string&) override { return {}; }
	void PruneArchiveWatching(const fs::path&) override {}
	void ClearArchiveWatching() override {}

private:
	void Say(std::string notice, bool error)
	{
		if (!notice.empty()) sfxt::Log("replay: %s", notice.c_str());
		status_.notice = std::move(notice);
		status_.noticeError = error;
	}

	// The playback the runtime publishes: a new session as each replay starts and as it ends (asks made under the
	// last one are then stale), playing in between, with what SFxT's replay player offers (ReplayOffer: Stop watching).
	void NewView(bool playing)
	{
		view_ = {};
		view_.session = ++sessions_;
		view_.playback = playing;
		view_.offer = ember::game::ReplayOffer(ember::game::Game().caps);
	}

	sf4e::replaystore::Status status_;
	sf4e::replaytransport::View view_{};
	std::uint32_t sessions_ = 0;
	// Never destroyed, as the library's own lister: a process that ends without the runtime's StopListing must not end
	// on a thread still joinable.
	Lister& lister_ = *new Lister;
};

SfxtReplays s_replays;

} // namespace

ember::game::Replays& SfxtReplaysService()
{
	return s_replays;
}

void AskReplayStop(std::uint32_t session)
{
	s_stopAsk.Ask(session);
}

} // namespace sfxte
