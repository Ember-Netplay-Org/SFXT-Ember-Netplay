// A room match's replay file (ReplayRecording.hxx).
#include "ember/ReplayRecording.hxx"

#include "ember/ReplayFolder.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtPick.hxx"
#include "game/BattleAddresses.hxx"
#include "sfxt/CrashNote.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"
#include "Version.hxx"

#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeSession.hxx"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <ctime>
#include <string>
#include <system_error>
#include <utility>
#include <variant>

namespace sfxte {

struct ReplayRecording::OpenFile {
	HANDLE handle = INVALID_HANDLE_VALUE;
	std::atomic<bool> failed{false};
	bool played = false;
};

namespace {

namespace replay = sfxt::replay;

constexpr char kProduct[] = "SFxT Ember";
// A file name is taken: the next tries "_2" up to this.
constexpr int kMostCopies = 9;

std::string Code(const std::array<char, 4>& code)
{
	return std::string(code.data(), strnlen(code.data(), 3));
}

// "2026-12-05_21-30-15_RYU-KAZ": the local time and the points' codes, so the folder sorts by time and names the fighters.
// Only ASCII: no player's name is in it.
std::string FileStem(const sfxt::game::BattleLaunch& launch, std::time_t now)
{
	std::tm local{};
	localtime_s(&local, &now);
	char time[32] = {};
	std::strftime(time, sizeof time, "%Y-%m-%d_%H-%M-%S", &local);
	return std::string(time) + "_" + Code(launch.teams[0].point.code) + "-" + Code(launch.teams[1].point.code);
}

// A new file in `folder` named from `stem`: its handle, or INVALID_HANDLE_VALUE (GetLastError says why).
HANDLE CreateReplayFile(const std::filesystem::path& folder, const std::string& stem, std::filesystem::path* path)
{
	for (int copy = 1; copy <= kMostCopies; ++copy) {
		std::filesystem::path candidate = folder / (copy == 1 ? stem : stem + "_" + std::to_string(copy));
		candidate += replay::kExtension;
		// DELETE: a file with no match in it is dropped through its own handle (Close). Others may read it as it grows.
		const HANDLE handle = CreateFileW(candidate.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
			CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (handle != INVALID_HANDLE_VALUE) {
			*path = std::move(candidate);
			return handle;
		}
		if (GetLastError() != ERROR_FILE_EXISTS) break;
	}
	return INVALID_HANDLE_VALUE;
}

bool WriteAll(HANDLE handle, std::string_view bytes)
{
	while (!bytes.empty()) {
		DWORD wrote = 0;
		if (!WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr) || !wrote) return false;
		bytes.remove_prefix(wrote);
	}
	return true;
}

} // namespace

sfxt::replay::Copy ThisCopy(std::string_view battleId)
{
	replay::Copy copy;
	if (const std::string* build = ReadBuildId()) copy.build = *build;
	const auto* exe = std::get_if<sfxt::game::ExeBuild>(&sfxt::game::RunningExe());
	copy.exe = exe ? sfxt::game::Name(*exe) : "unknown";
	if (const std::string* data = sfxt::ReadDataFingerprint()) copy.data = *data;
	copy.battle = std::string(battleId);
	return copy;
}

namespace {

replay::Header HeaderFor(const RoomMatch& room, const sfxt::game::BattleLaunch& launch, std::string_view battleId, std::time_t now)
{
	replay::Header header;
	header.product = kProduct;
	header.version = SFXT_EMBER_VERSION;
	header.copy = ThisCopy(battleId);
	header.startedAt = static_cast<std::uint64_t>(now);
	for (std::size_t side = 0; side < 2; ++side) {
		const picks::SeatTeam seat = picks::FromSeat(room.picks[side], room.payloads[side]);
		header.teams[side] = {seat.team.point.id, seat.team.partner.id};
	}
	header.stageChoice = room.stage;
	header.gameRule = room.gameRule;
	header.launch = launch;
	return header;
}

replay::End EndOf(const sfxt::battle::Ending& ending, const sfxt::netplay::RollbackSession& session)
{
	using Kind = sfxt::battle::Ending::Kind;
	switch (ending.kind) {
	case Kind::Finished: return {replay::EndKind::Finished, {}};
	case Kind::Failed: return {replay::EndKind::Failed, std::string(session.FailureReason())};
	case Kind::Left:
	case Kind::NotPlayed: break;
	}
	return {replay::EndKind::Left, {}};
}

} // namespace

void ReplayRecording::SetDataDir(const std::filesystem::path& dataDir)
{
	folder_ = replays::FolderOf(dataDir);
	if (folder_.empty()) sfxt::Log("replay: no data folder: room matches are not recorded");
}

void ReplayRecording::Begin(const RoomMatch& room, const sfxt::game::BattleLaunch& launch, std::string_view battleId)
{
	if (folder_.empty()) return;
	if (file_) { // never expected: every match's end closes its file
		sfxt::Log("replay: a new match began before %s ended: it is closed as cut", path_.filename().string().c_str());
		recorder_.Finish({replay::EndKind::Cut, "a new match began before its end"}, {});
		Close(Disposition::KeepLocal);
	}
	if (!writer_.Start()) {
		sfxt::Log("replay: the writer's thread did not start: this match is not recorded");
		return;
	}
	std::error_code error;
	std::filesystem::create_directories(folder_, error);
	const std::time_t now = std::time(nullptr);
	const HANDLE handle = CreateReplayFile(folder_, FileStem(launch, now), &path_);
	if (handle == INVALID_HANDLE_VALUE) {
		sfxt::Log("replay: no file could be made in the replays folder (error %lu): this match is not recorded", GetLastError());
		return;
	}
	file_ = std::make_shared<OpenFile>();
	file_->handle = handle;
	if (!recorder_.Begin(HeaderFor(room, launch, battleId, now), [this](std::string_view bytes) { return Queue(bytes); })) {
		sfxt::Log("replay: %s could not be started: this match is not recorded", path_.filename().string().c_str());
		Close(Disposition::Drop);
		return;
	}
	sfxt::Log("replay: recording %s", path_.filename().string().c_str());
	sfxt::crash::RecordingReplay().Set(path_.wstring()); // a crash from now on names it last in the log
}

void ReplayRecording::Session(const sfxt::netplay::Seat& seat)
{
	if (!file_) return;
	const auto* fighter = std::get_if<sfxt::netplay::FighterSeat>(&seat);
	if (!fighter) {
		const auto snapshot = sf4e::NetplayFacade::GetRuntimeSnapshotShared();
		if (!std::holds_alternative<sfxt::netplay::WatcherSeat>(seat) || !snapshot || !snapshot->preferences.recordWatched) {
			Close(Disposition::Drop);
			return;
		}
	} else if (fighter->machines != sfxt::netplay::kMinMachines) {
		sfxt::Log("replay: %s dropped: a replay holds a 1v1's two players, and this is a table of pairs' match",
			path_.filename().string().c_str());
		Close(Disposition::Drop);
		return;
	}
	replay::Session session;
	if (fighter) {
		file_->played = true;
		session.side = fighter->Side();
		session.inputDelay = fighter->inputDelay;
	}
	if (const auto& netplay = ember::RuntimeSession::netplay) {
		for (std::size_t side = 0; side < 2; ++side) session.names[side] = netplay->matchSeats[side].name;
	}
	recorder_.Session(session);
}

void ReplayRecording::Follow(const sfxt::battle::NetplayBattle& battle)
{
	if (!file_) return;
	recorder_.Follow(battle.Session().Inputs(), battle.Checkpoints());
	writer_.Pump();
}

void ReplayRecording::Result(const sfxt::battle::BattleResult& result)
{
	if (!file_) return;
	recorder_.Result({result.stateFrame, result.confirmedInput, result.winnerSide, {result.roundsWon[0], result.roundsWon[1]}});
}

void ReplayRecording::Finish(const sfxt::battle::Ending& ending, const sfxt::battle::NetplayBattle& battle)
{
	if (!file_) return;
	Follow(battle);
	const std::string name = path_.filename().string();
	if (recorder_.Frames() == 0) {
		sfxt::Log("replay: %s dropped: the match ended with no frame played", name.c_str());
		Close(Disposition::Drop);
		return;
	}
	if (!recorder_.Recording()) {
		sfxt::Log("replay: %s stopped at frame %d: %s", name.c_str(), recorder_.WrittenFrames(), recorder_.Lost().c_str());
		Close(Disposition::KeepLocal);
		return;
	}
	const replay::End end = EndOf(ending, battle.Session());
	recorder_.Finish(end, battle.Checkpoints());
	if (!recorder_.Lost().empty()) {
		sfxt::Log("replay: %s closed, cut at frame %d: %s", name.c_str(), recorder_.WrittenFrames(), recorder_.Lost().c_str());
	} else {
		sfxt::Log("replay: %s closed: %d frames, %s%s%s", name.c_str(), recorder_.WrittenFrames(), replay::Name(end.kind),
			end.why.empty() ? "" : ": ", end.why.c_str());
	}
	Close(file_->played && end.kind == replay::EndKind::Finished && recorder_.Lost().empty()
	          ? Disposition::Played : Disposition::KeepLocal);
}

bool ReplayRecording::Queue(std::string_view bytes)
{
	if (!file_ || file_->failed) return false;
	writer_.Submit([file = file_, record = std::string(bytes)]() -> JobThread::Apply {
		if (!file->failed && !WriteAll(file->handle, record)) file->failed = true;
		return {};
	});
	return true;
}

void ReplayRecording::Close(Disposition disposition)
{
	if (!file_) return;
	recorder_.Abandon(); // a no-op after Finish; a dropped file's recording ends here, so the next match records
	sfxt::crash::RecordingReplay().Clear();
	writer_.Submit([file = file_, disposition, path = path_]() -> JobThread::Apply {
		if (disposition == Disposition::Drop) {
			FILE_DISPOSITION_INFO dispose{TRUE};
			SetFileInformationByHandle(file->handle, FileDispositionInfo, &dispose, sizeof dispose);
		}
		CloseHandle(file->handle);
		if (disposition == Disposition::Played && !file->failed) replays::MarkRecorded(path);
		return {};
	});
	file_.reset();
	writer_.Pump();
}

} // namespace sfxte
