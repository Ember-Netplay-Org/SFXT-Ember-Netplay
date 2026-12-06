#include "ember/SfxtDesyncReporter.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtDesyncReport.hxx"
#include "ember/SfxtGame.hxx"
#include "sfxt/Sfxt.hxx"

#include "launcher/update/PackageInstaller.hxx"
#include "netplay/SettingsStore.hxx"
#include "platform/DesyncSpool.hxx"
#include "platform/ReportWorkflow.hxx"
#include "session/RoomQueries.hxx"
#include "session/sf4e__SessionClient.hxx"

#include "SfxtBuildIdentity.hxx"
#include "Version.hxx"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>

namespace sfxte {

namespace {

namespace fs = std::filesystem;
namespace spool = sf4e::reports::desync;

// How much of sfxt.log is read for the tail: kTailLines lines and room to spare.
constexpr std::size_t kLogReadBytes = 256 * 1024;
// Reports gathered and not yet written; more are dropped (the check finds at most one a battle, so this is never reached
// in play).
constexpr std::size_t kQueued = 2;

desync::FighterFacts FighterOf(const sfxt::game::LaunchFighter& fighter) {
	return {std::string(fighter.code.data()), fighter.costume, fighter.colour, fighter.gems};
}

// Both teams and the stage as this copy launched the room's match.
void LaunchFacts(desync::Facts& facts, const sfxt::game::BattleLaunch& launch) {
	facts.teamsKnown = true;
	for (std::size_t side = 0; side < 2; ++side)
		facts.teams[side] = {FighterOf(launch.teams[side].point), FighterOf(launch.teams[side].partner)};
	facts.stage = std::string(launch.stage.data());
	if (!launch.floors.AllFloors()) facts.stage += " floor " + std::to_string(launch.floors.StartingFloor());
}

// The room's match at the table this copy sits at: both players' copies name the same epoch, table, generation and
// game of the set.
void RoomFacts(desync::Facts& facts, const sf4e::room::Snapshot& room) {
	const sf4e::room::Table* table = sf4e::room::LocalTable(room);
	if (!room.roomEpoch || !table) return;
	facts.roomEpoch = room.roomEpoch;
	facts.table = table->id;
	facts.generation = table->matchGeneration;
	facts.game = table->score[0] + table->score[1] + 1;
}

desync::Facts Gather(const sfxt::battle::NetplayBattle& battle, const sf4e::SessionClient& client, int frame, std::uint64_t local,
                     std::uint64_t remote) {
	desync::Facts facts;
	facts.seen = RoomBattles().ForcedDesyncFrom() >= 0 ? spool::Seen::Test : spool::Seen::Fighter;
	facts.side = battle.LocalSide();
	RoomFacts(facts, client.GetRoomSnapshot());
	facts.round = battle.Round().value_or(0);
	if (const auto& launch = RoomBattles().Launched()) LaunchFacts(facts, *launch);
	const sfxt::netplay::RollbackSession& session = battle.Session();
	facts.frame = frame;
	facts.local = local;
	facts.remote = remote;
	facts.confirmed = session.LastConfirmedFrame();
	facts.delay = session.LinkState().appliedDelay;
	facts.rollbacks = session.GetStats().rollbacks;
	facts.deepestRollback = session.GetStats().deepest;
	if (const std::string* build = ReadBuildId()) facts.matchBuild = *build;
	return facts;
}

// The sidecar's SHA-256, the build id the intake files reports under; empty when it cannot be read.
std::string ModuleHash() {
	static const int anchor = 0; // an address inside the sidecar
	HMODULE module = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                        reinterpret_cast<LPCWSTR>(&anchor), &module))
		return {};
	wchar_t path[MAX_PATH] = {};
	const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
	if (!length || length >= MAX_PATH) return {};
	try {
		return sf4e::launcher::Sha256Hex(path);
	} catch (...) {
		return {};
	}
}

// sfxt.log's lines before the desync (the library's TailLines), once what the log queued is on disk.
std::string LogTail() {
	sfxt::FlushLog();
	const std::wstring path = sfxt::LogPath();
	if (path.empty()) return {};
	std::ifstream file(fs::path(path), std::ios::binary | std::ios::ate);
	if (!file) return {};
	const std::streamoff end = file.tellg();
	if (end < 0) return {};
	const std::size_t size = static_cast<std::size_t>(end);
	const std::size_t kept = (std::min)(size, kLogReadBytes);
	std::string bytes(kept, '\0');
	file.seekg(static_cast<std::streamoff>(size - kept));
	if (kept && !file.read(bytes.data(), static_cast<std::streamsize>(kept))) return {};
	return spool::TailLines(bytes, size > kept, {});
}

// The report's own thread: writes one gathered report down for the launcher.
void WriteDown(const desync::Facts& facts) {
	const std::wstring settings = sf4e::netplay::SettingsStore::DefaultDirectory();
	if (settings.empty()) {
		sfxt::Log("desync report: no settings folder, so nothing is written");
		return;
	}
	const std::optional<bool> on = sf4e::reports::ReportsOn(settings);
	if (!on || !*on) {
		sfxt::Log("desync report: %s, so this desync's report is not written", on ? "Send problem reports is off" : "the settings cannot be read");
		return;
	}
	spool::Spooled spooled;
	spooled.buildId = ModuleHash();
	if (spooled.buildId.size() != 64) {
		sfxt::Log("desync report: the sidecar's build id could not be read; not written");
		return;
	}
	spooled.appVersion = SFXT_EMBER_VERSION;
	spooled.sourceRevision = SF4E_SOURCE_REVISION;
	spooled.time = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	spooled.comment = desync::Comment(facts, spooled.buildId);
	spooled.logTail = LogTail();
	const std::wstring tag = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(facts.frame);
	std::string error;
	switch (spool::WriteSpool(spool::SpoolFolder(settings), spooled, tag, error)) {
	case spool::Written::Written:
		sfxt::Log("desync report: written (match %s, %zu bytes of the log's tail); the launcher sends it", desync::MatchId(facts).c_str(),
		          spooled.logTail.size());
		return;
	case spool::Written::Full:
		sfxt::Log("desync report: %zu reports already wait for the launcher; this one is not written", spool::kSpoolLimit);
		return;
	case spool::Written::Failed:
		sfxt::Log("desync report: not written (%s)", error.c_str());
		return;
	}
}

// The thread and its queue live for the process: the thread may still be waiting as the game exits, so nothing of it is
// ever destroyed.
struct Writer {
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<desync::Facts> queue;
	bool started = false;
};

Writer& TheWriter() {
	static Writer* writer = new Writer;
	return *writer;
}

void Run() {
	Writer& writer = TheWriter();
	for (;;) {
		desync::Facts facts;
		{
			std::unique_lock lock(writer.mutex);
			writer.wake.wait(lock, [&] { return !writer.queue.empty(); });
			facts = std::move(writer.queue.front());
			writer.queue.pop_front();
		}
		try {
			WriteDown(facts);
		} catch (...) {
			sfxt::Log("desync report: writing it failed; not written");
		}
	}
}

} // namespace

void ReportDesync(const sfxt::battle::NetplayBattle& battle, const sf4e::SessionClient& client, int frame, std::uint64_t local,
                  std::uint64_t remote) {
	desync::Facts facts = Gather(battle, client, frame, local, remote);
	sfxt::Log("desync report: checkpoint %d, match %s; written down off the game thread", frame, desync::MatchId(facts).c_str());
	Writer& writer = TheWriter();
	std::lock_guard lock(writer.mutex);
	if (writer.queue.size() >= kQueued) {
		sfxt::Log("desync report: %zu reports still wait to be written; this one is dropped", writer.queue.size());
		return;
	}
	if (!writer.started) {
		try {
			std::thread(&Run).detach();
		} catch (const std::system_error& error) {
			sfxt::Log("desync report: no thread to write it (%s); not written", error.what());
			return;
		}
		writer.started = true;
	}
	writer.queue.push_back(std::move(facts));
	writer.wake.notify_one();
}

} // namespace sfxte
