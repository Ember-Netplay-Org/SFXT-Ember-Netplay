// The library's Replays service for SFxT (SfxtReplays.hxx).
#include "ember/SfxtReplays.hxx"

#include "ember/ReplayFolder.hxx"
#include "ember/ReplayRender.hxx"
#include "common/Localization.hxx"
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
		detail->partners[side] = replay.header.teams[side].partner;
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
		using Mode = sf4e::replay::Mode;
		if (request.mode == Mode::CancelExport) {
			if (request.id && render_.Busy() && request.id != activeId_) return;
			if (request.batch.id && request.batch.id != render_.BatchId()) return;
			return CancelExport();
		}
		if (request.mode != Mode::Watch && request.mode != Mode::Export) return;
		const bool exporting = request.mode == Mode::Export;
		const auto refuse = [&](std::string why) {
			if (exporting) {
				status_.exportEnded = request.id;
				status_.exportSaved = false;
				if (!render_.Busy()) render_.ResetBatch();
			} else {
				status_.watchEnded = request.id;
				status_.watchOutcome = sf4e::replay::WatchOutcome::Failed;
			}
			Say(std::move(why), true);
		};
		if (status_.step != Step::Idle) return refuse("A replay is already playing.");
		if (!atMainMenu || !noRoom) return refuse("A replay plays from the main menu, out of a room.");
		auto& playback = RoomBattles().Playback();
		const fs::path path(sf4e::platform::Utf8ToWide(request.path.c_str()));
		const auto purpose = exporting ? ReplayPlayback::Purpose::Render : ReplayPlayback::Purpose::Watch;
		if (const auto why = playback.Play(path, {}, request.meter, purpose))
			return refuse("This replay cannot be played: " + *why + ".");
		activeId_ = request.id;
		status_.caption = request.caption;
		status_.captionShown = !exporting && request.caption.Any();
		if (exporting) {
			render_.Begin(path, ArchivePath(), request.batch, playback.Position().games);
			status_.exportStage = sf4e::replay::ExportStage::Starting;
			status_.exportTotal = playback.Controls().View().seek.total;
			status_.exportFrames = 0;
			status_.exportVideo.clear();
		} else replays::MarkWatched(ArchivePath(), path);
		Say({}, false);
		status_.step = Step::Playing;
		++status_.logOpens;
	}

	void CancelExport()
	{
		if (status_.step == Step::Idle) render_.ResetBatch();
		else if (sf4e::replay::ExportCancellable(render_.StageOf())) {
			cancelled_ = true;
			render_.Cancel();
		}
	}

	void Tick(bool, bool) override
	{
		if (status_.step != Step::Playing) return;
		auto& playback = RoomBattles().Playback();
		if (status_.exportStage != sf4e::replay::ExportStage::None) {
			if (!TickRender(playback)) return;
		} else {
			if (playback.Playing()) return;
			const auto played = playback.TakePlayed();
			status_.watchEnded = activeId_;
			status_.watchOutcome = played ? played->outcome : sf4e::replay::WatchOutcome::Failed;
			if (status_.watchOutcome == sf4e::replay::WatchOutcome::Failed)
				Say("Playback could not continue. Try another replay or reopen this recording.", true);
			else if (played && played->apartFrom)
				Say("Replay verification differed at frame " + std::to_string(*played->apartFrom) + ". Older versions may use different checks.", true);
		}
		status_.step = Step::Idle;
		status_.captionShown = false;
		++status_.returns;
		WantListing();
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
	void MarkSent(const fs::path& file) override { replays::MarkSent(ArchivePath(), file); }
	void MarkSetClosed(const fs::path&) override {}
	fs::path SetPackPath(const std::string&) override { return {}; }
	std::size_t ImportReplayFile(const fs::path& file) override { return replays::Import(ArchivePath(), file); }
	fs::path ArchiveWatchPath(const std::string& digest) override { return replays::WatchPath(ArchivePath(), digest); }
	void PruneArchiveWatching(const fs::path& keep) override { replays::PruneWatching(ArchivePath(), keep); }
	void ClearArchiveWatching() override { PruneArchiveWatching({}); }

private:
	bool TickRender(ReplayPlayback& playback)
	{
		using Stage = sf4e::replay::ExportStage;
		const auto position = playback.Position();
		if (position.failed && render_.Busy()) render_.Cancel();
		if (render_.Busy()) render_.Tick(position.running, position.ended, position.game);
		playback.Controls().HoldForEncoder(render_.Hold());
		status_.captionShown = render_.Recording();
		if (playback.Playing()) {
			status_.exportFrames = static_cast<std::uint32_t>(playback.Session().Frame());
			if (!render_.Busy() && !position.ended) playback.Stop();
		}
		if (render_.Busy() || playback.Playing()) {
			status_.exportStage = render_.Busy() ? render_.StageOf() : Stage::Finishing;
			return false;
		}
		playback.TakePlayed();
		status_.exportEnded = activeId_;
		status_.exportSaved = render_.Saved();
		status_.exportStage = Stage::None;
		if (status_.exportSaved) status_.exportVideo = sf4e::platform::WideToUtf8(render_.Output().wstring());
		if (!status_.exportSaved || !status_.exportVideo.empty()) {
			const auto result = sf4e::replay::ExportEndOf(status_.exportSaved, cancelled_);
			Say(status_.exportSaved ? sf4e::loc::Tf(result.key, status_.exportVideo) : sf4e::loc::T(result.key), result.error);
		}
		cancelled_ = false;
		return true;
	}

	void Say(std::string notice, bool error)
	{
		if (!notice.empty()) sfxt::Log("replay: %s", notice.c_str());
		status_.notice = std::move(notice);
		status_.noticeError = error;
	}

	sf4e::replaystore::Status status_;
	ReplayRender render_;
	std::uint64_t activeId_ = 0;
	bool cancelled_ = false;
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

void CancelReplayExport()
{
	s_replays.CancelExport();
}


} // namespace sfxte
