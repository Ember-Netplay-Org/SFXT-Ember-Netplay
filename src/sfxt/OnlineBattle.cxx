#include "OnlineBattle.hxx"

#include <windows.h>

#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "EmberNetClient.hxx"
#include "OnlineBattleLog.hxx"
#include "OnlineBuild.hxx"
#include "Sfxt.hxx"

namespace sfxt::online {
namespace {

// No Update on the battle's System for this long: it is gone (the next Update on that address is a new battle).
constexpr DWORD kGoneMs = 2000;
// Updates of a new System to find its Input::Director in, before it is taken for a System without one.
constexpr int kSearchUpdates = 120;

// The room's arm for the next battle (ArmRoomBattle): this machine's slots, or nothing armed. The room runs on Present's
// thread, the battle on the game's, so it is behind g_lock.
std::optional<uint32_t> g_armed;

// Every field is a u32 (Community fc1d9604, Hex-Rays 2026-11-08: the round reset C 0x823040 writes D+0x4C/+0x50/+0x54
// and D+0x20110..+0x20118 as dwords; the message handler C 0x823600 tests D+0x10/+0x14 as dwords, sets D+0x88 = 2
// and D+0x20128 = 1 on the message that starts the fight when online and not spectating, and clears D+0x20128 on
// RoundStart).
DirectorSample Read(const BYTE* d) {
	using namespace director;
	auto at = [d](size_t o) { return *reinterpret_cast<const uint32_t*>(d + o); };
	DirectorSample s;
	s.online = at(kOnline);
	s.spectator = at(kSpectator);
	s.delay = at(kDelay);
	s.key = at(kKey);
	s.slots = at(kSlots);
	s.humans = at(kHumans);
	s.local = at(kLocal);
	s.remote = at(kRemote);
	s.frame = at(kFrame);
	s.mode = at(kMode);
	s.rollbackRequest = at(kRollbackRequest);
	s.rollbackFrom = at(kRollbackFrom);
	s.rollbackCount = at(kRollbackCount);
	s.fighting = at(kFighting);
	return s;
}

double NowMs() {
	static const double msPerTick = [] {
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		return 1000.0 / f.QuadPart;
	}();
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return t.QuadPart * msPerTick;
}

void LogLines(const std::vector<std::string>& lines) {
	for (const std::string& line : lines) Log("%s", line.c_str());
}

// The battle the game runs, from its System's first Update to its System gone.
struct Battle {
	enum class State {
		Idle,      // no battle System seen yet
		Searching, // a new System: its Input::Director not found yet
		Open,      // logging it
		Done,      // its match was counted (or it has no director): nothing more until it is gone or restarts
	} state = State::Idle;
	// Done: the director's key and frame at the last update. A rematch runs on the same System (Versus "Rematch"):
	// its MatchRestart resets the director (round reset C 0x823040), so the key changes or the frame goes back.
	uint32_t doneKey = 0, doneFrame = 0;
	void* system = nullptr;
	DWORD lastUpdate = 0; // GetTickCount of its System's last Update
	int searched = 0;
	BYTE* d = nullptr;
	BYTE* time = nullptr; // its time state (one reference held, TimeStateOf), null when not found
	bool room = false;        // armed by the room: the sidecar's GGPO netplay runs it
	uint32_t localMask = 0;   // as armed
	bool startLogged = false; // the I10 start line (it waits for the plan, LogGgpoStart)
	int number = 0; // the room battle counter (I10; SC2's bslots n)
	bool haveResults = false;
	TeamResults start{}, latest{}; // latest: read on the game thread each update, so a gone System is never read
	BattleTracker tracker;
	GgpoTotals ggpoTotals;
	DirectorSample before{};
	double updateStartMs = 0, openedMs = 0;
};

std::mutex g_lock; // the Updates run on the game thread; FrameEnd may not
Battle g_battle;
int g_roomBattles;

const OnlineBuild* Addresses() {
	static const OnlineBuild* build = g_build ? FindOnlineBuild(g_build->name) : nullptr;
	return build;
}

// The Input::Director's data and the time state, from the System's director map.
void Find(Battle& b) {
	const uintptr_t inputVftable = Rebase(Addresses()->inputDirectorVftable), timeVftable = Rebase(g_build->timeDirectorVftable);
	void* timeDirector = nullptr;
	System(b.system).ForEachObject([&](void* object) {
		const auto vftable = *static_cast<uintptr_t*>(object);
		if (vftable == inputVftable && !b.d) b.d = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(object) + director::kDirectorData);
		else if (vftable == timeVftable && !timeDirector) timeDirector = object;
	});
	if (b.d && timeDirector) b.time = TimeStateOf(timeDirector);
}

// The roles this machine knows from the room alone (a room battle whose plan never came).
Roles RoomRoles(bool spectator) {
	EmberNetMember self{}, list[8]{};
	const int selfSeat = EmberNetClient::Get().Self(self) ? self.seat : -1;
	const int n = EmberNetClient::Get().Members(list, static_cast<int>(std::size(list)));
	std::vector<Member> members;
	for (int i = 0; i < n && i < static_cast<int>(std::size(list)); ++i) members.push_back({list[i].seat, list[i].up != 0});
	return BattleRoles(members, selfSeat, spectator);
}

// A new battle, or a rematch on the same System: a room battle when the room armed one (the arm is taken by it).
void Open(Battle& b) {
	const DirectorSample d = Read(b.d);
	b.room = g_armed.has_value();
	b.localMask = g_armed.value_or(0);
	g_armed.reset();
	b.startLogged = false;
	b.ggpoTotals = {};
	b.haveResults = b.time && ReadTeamResults(b.time, b.start);
	b.latest = b.start;
	b.openedMs = NowMs();
	Log("%s", DirectorSlotsLine(d).c_str());
	Log("input: director %p mode %u delay %u key %u frame %u%s", static_cast<void*>(b.d), d.mode, d.delay, d.key, d.frame,
	    b.room ? " (room battle: GGPO netplay)" : "");
	if (b.room) b.number = ++g_roomBattles; // its start line comes with its plan (LogGgpoStart)
}

// The round line, then the over and summary lines (room battles), then one line for every battle.
void Close(Battle& b, const char* why) {
	std::vector<std::string> lines;
	b.tracker.Finish(lines);
	LogLines(lines);
	const int a = b.haveResults ? b.latest.roundsWon[0] - b.start.roundsWon[0] : 0;
	const int c = b.haveResults ? b.latest.roundsWon[1] - b.start.roundsWon[1] : 0;
	const BattleCounters& counters = b.tracker.Counters();
	if (b.room) {
		if (!b.startLogged) {
			// A room battle whose plan never opened a session: what the room says, delay 0 (none was set).
			Log("%s", BattleStartLine(b.number, RoomRoles(b.localMask == 0), 0, "ggpo").c_str());
			b.startLogged = true;
		}
		Log("%s", BattleOverLine(b.number, counters.frames, a, c).c_str());
		Log("%s", GgpoSummaryLine(b.number, b.ggpoTotals, counters.slowestMs).c_str());
	}
	Log("input: battle over (%s) after %.1f s: frames %d rounds %d-%d%s", why, (NowMs() - b.openedMs) / 1000, counters.frames, a, c,
	    b.haveResults ? "" : " (no team counters)");
}

} // namespace

void BeforeUpdate(void* system) {
	if (!Addresses()) return;
	std::lock_guard<std::mutex> lock(g_lock);
	Battle& b = g_battle;
	const DWORD now = GetTickCount();
	if (b.state != Battle::State::Idle && (b.system != system || now - b.lastUpdate > kGoneMs)) {
		if (b.state == Battle::State::Open) Close(b, "system gone");
		b = Battle{};
	}
	if (b.state == Battle::State::Idle) {
		b.state = Battle::State::Searching;
		b.system = system;
	}
	b.lastUpdate = now;
	if (b.state == Battle::State::Searching) {
		Find(b);
		if (b.d) {
			Open(b);
			b.state = Battle::State::Open;
		} else if (++b.searched == kSearchUpdates) {
			Log("input: no Input::Director in battle System %p after %d updates", system, kSearchUpdates);
			b.state = Battle::State::Done;
		}
	} else if (b.state == Battle::State::Done && b.d) {
		const DirectorSample s = Read(b.d);
		if (s.key == b.doneKey && s.frame >= b.doneFrame) {
			b.doneFrame = s.frame;
			return;
		}
		Log("input: battle System %p restarts its match", system);
		b.tracker = BattleTracker{};
		Open(b);
		b.state = Battle::State::Open;
	}
	if (b.state != Battle::State::Open) return;
	b.before = Read(b.d);
	b.updateStartMs = NowMs();
}

void AfterUpdate(void* system) {
	if (!Addresses()) return;
	std::lock_guard<std::mutex> lock(g_lock);
	Battle& b = g_battle;
	if (b.state != Battle::State::Open || b.system != system) return;
	const DirectorSample after = Read(b.d);
	std::vector<std::string> lines;
	b.tracker.Step(b.before, after, NowMs() - b.updateStartMs, lines);
	LogLines(lines);
	if (!b.haveResults) return;
	ReadTeamResults(b.time, b.latest);
	// The match's result is in once both teams count it as played; the outro still runs on this System.
	if (b.latest.matchesPlayed[0] > b.start.matchesPlayed[0]) {
		Close(b, "match counted");
		b.state = Battle::State::Done;
		b.doneKey = after.key;
		b.doneFrame = after.frame;
	}
}

void Tick() {
	if (!Addresses()) return;
	std::lock_guard<std::mutex> lock(g_lock);
	Battle& b = g_battle;
	if (b.state == Battle::State::Idle || GetTickCount() - b.lastUpdate <= kGoneMs) return;
	if (b.state == Battle::State::Open) Close(b, "system gone");
	b = Battle{};
}

void ArmRoomBattle(uint32_t localMask) {
	std::lock_guard<std::mutex> lock(g_lock);
	g_armed = localMask;
}

bool RoomBattleNow() {
	std::lock_guard<std::mutex> lock(g_lock);
	return g_armed || (g_battle.state != Battle::State::Idle && g_battle.room);
}

bool RoomBattleOf(void* system, RoomBattle& out) {
	if (!Addresses()) return false;
	std::lock_guard<std::mutex> lock(g_lock);
	const Battle& b = g_battle;
	// Open, or Done after its match was counted while its System still runs the outro on the GGPO session.
	if ((b.state != Battle::State::Open && b.state != Battle::State::Done) || b.system != system || !b.room) return false;
	const DirectorSample d = Read(b.d);
	out = {};
	out.number = b.number;
	out.system = b.system;
	out.localMask = b.localMask;
	out.humans = d.humans;
	out.slots = d.slots;
	out.spectator = b.localMask == 0;
	return true;
}

bool RoomBattleAlive(int number) {
	if (!Addresses()) return false;
	std::lock_guard<std::mutex> lock(g_lock);
	const Battle& b = g_battle;
	return b.state != Battle::State::Idle && b.room && b.number == number && GetTickCount() - b.lastUpdate <= kGoneMs;
}

void LogGgpoStart(int number, int members, const std::vector<int>& machines, const std::vector<int>& spectators, int delay) {
	std::lock_guard<std::mutex> lock(g_lock);
	Battle& b = g_battle;
	if (!b.room || b.number != number || b.startLogged) return;
	Roles roles;
	roles.members = members;
	roles.machines = machines;
	roles.spectators = spectators;
	Log("%s", BattleStartLine(number, roles, delay, "ggpo").c_str());
	b.startLogged = true;
}

void ReportGgpo(int number, const GgpoTotals& totals) {
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_battle.room && g_battle.number == number) g_battle.ggpoTotals = totals;
}

} // namespace sfxt::online
