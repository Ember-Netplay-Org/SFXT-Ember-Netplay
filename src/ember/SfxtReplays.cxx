// The library's Replays service for SFxT (SfxtReplays.hxx).
#include "ember/SfxtReplays.hxx"

#include "ember/ReplayFolder.hxx"
#include "ember/ReplayInputs.hxx"
#include "common/ReplayInputDetails.hxx"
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
namespace inputs = sf4e::replayinputs;

// The screen requests a file from the listing by revision. Only its worker reads and decodes the file.
inputs::DetailCompletion ReadDetail(const inputs::DetailRequests::Request& request, const fs::path& folder)
{
	const fs::path path(sf4e::platform::Utf8ToWide(request.file.c_str()));
	std::string error;
	sfxt::replay::Replay replay;
	const auto bytes = path.parent_path() == folder ? replays::ReadFile(path, &error) : std::nullopt;
	if (!bytes || !sfxt::replay::Decode(*bytes, &replay, &error) || replay.frames.empty())
		return {request.revision, inputs::DetailState::Unreadable, {}};
	auto detail = std::make_shared<inputs::Detail>();
	detail->file = request.file;
	detail->time = replay.header.startedAt;
	detail->label = sf4e::replayfiles::ReplayDateLabel(detail->time);
	for (int side = 0; side < 2; ++side) {
		detail->fighters[side] = replay.header.teams[side].point;
		if (replay.session) detail->names[side] = replay.session->names[side];
	}
	detail->match = replays::RecordedInputs(replay);
	detail->summary = inputs::Summarize(detail->match);
	for (const auto& round : detail->match.rounds) detail->logs.push_back(inputs::Log(round));
	return {request.revision, inputs::DetailState::Ready, std::move(detail)};
}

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
	void WantDetail(const std::string& file, std::uint64_t revision)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (details_.Want(file, revision)) wake_.notify_one();
	}
	inputs::DetailCompletion Detail()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return details_.Latest();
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
			if (details_.Pending()) {
				const auto request = details_.Take();
				const auto folder = folder_;
				lock.unlock();
				inputs::DetailCompletion result{request.revision, inputs::DetailState::Failed, {}};
				try {
					result = ReadDetail(request, folder);
				} catch (const std::exception& e) {
					sfxt::Log("replay: inputs not read: %s", e.what());
				}
				lock.lock();
				details_.Complete(std::move(result));
				continue;
			}
			if (!wanted_) {
				wake_.wait(lock);
				continue;
			}
			if (std::chrono::steady_clock::now() < next) {
				wake_.wait_until(lock, next, [this] { return stop_ || details_.Pending(); });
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
	inputs::DetailRequests details_;
	std::thread thread_;
};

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
		if (const auto why = RoomBattles().Playback().Play(fs::path(sf4e::platform::Utf8ToWide(request.path.c_str())), {}, request.meter))
			return Say("This replay cannot be played: " + *why + ".", true);
		Say({}, false);
		status_.step = Step::Playing;
		++status_.logOpens;

	}

	void Tick(bool, bool) override
	{
		if (status_.step != Step::Playing || RoomBattles().Playback().Playing()) return;
		status_.step = Step::Idle;
		++status_.returns;

		if (const auto played = RoomBattles().Playback().TakePlayed()) {
			if (played->failed) Say("Playback could not continue. Try another replay or reopen this recording.", true);
			else if (played->apartFrom) Say("Replay verification differed at frame " + std::to_string(*played->apartFrom) +
			                                ". Older versions may use different checks.", true);
		}
		WantListing(); // a replay that was playing as it was recorded may have ended since
	}

	// The same game-thread playback supplies the menu and developer replay paths.
	void TickPlayback(int, int, bool) override { RoomBattles().Playback().PollControls(); }
	const sf4e::replaytransport::View& Playback() override { return RoomBattles().Playback().Controls().View(); }
	std::shared_ptr<const sf4e::replaylane::Lanes> PlaybackLanes() override { return RoomBattles().Playback().Lanes(); }

	fs::path ArchivePath() override { return RoomBattles().ReplaysFolder(); }
	void WantListing() override { lister_.Want(ArchivePath()); }
	Listing LatestListing() override { return lister_.Latest(); }
	void WantDetail(const std::string& file, std::uint64_t revision) override { lister_.WantDetail(file, revision); }
	inputs::DetailCompletion LatestDetail() override { return lister_.Detail(); }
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

	sf4e::replaystore::Status status_;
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


} // namespace sfxte
