#include "OnlineBattle.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "EmberNetClient.hxx"
#include "Instance.hxx"
#include "OnlineBattleLog.hxx"
#include "OnlineBuild.hxx"
#include "Sfxt.hxx"
#include "net/DirectorOverride.hxx"

namespace sfxt::online {
namespace {

// No Update on the battle's System for this long: it is gone (the next Update on that address is a new battle).
constexpr DWORD kGoneMs = 2000;
// Updates of a new System to find its Input::Director in, before it is taken for a System without one.
constexpr int kSearchUpdates = 120;

// The I9 director override (SC2): what the round reset hook learned about the newest director it rewrote. One battle
// runs at a time, so one record. The hooks run on the game thread, inside a System::Update or the battle's Init, and
// take this lock without g_lock; RollbackBattleOf, Read and Open take it (through OverrideOf) while holding g_lock.
// The order is g_lock -> g_overrideLock, never the reverse.
std::mutex g_overrideLock;
net::OverrideRecord g_override;
bool g_newestOverridden; // the newest reset hook call applied the override

// The override's record for D, if the hooks rewrote it.
std::optional<net::OverrideRecord> OverrideOf(const BYTE* d) {
	std::lock_guard<std::mutex> lock(g_overrideLock);
	if (!d || g_override.d != d || !g_override.resets) return std::nullopt;
	return g_override;
}

// Every field is a u32 (Community fc1d9604, Hex-Rays 2026-11-08: the round reset C 0x823040 writes D+0x4C/+0x50/+0x54
// and D+0x20110..+0x20118 as dwords; the message handler C 0x823600 tests D+0x10/+0x14 as dwords, sets D+0x88 = 2
// and D+0x20128 = 1 on the message that starts the fight when online and not spectating, and clears D+0x20128 on
// RoundStart). Under the override, the role fields read as the game set the battle up (the record), not as the
// override rewrote them, so the e2e lines say who plays here.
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
	s.confirmed = at(kConfirmed);
	s.mode = at(kMode);
	s.rollbackRequest = at(kRollbackRequest);
	s.rollbackFrom = at(kRollbackFrom);
	s.rollbackCount = at(kRollbackCount);
	s.fighting = at(kFighting);
	if (const std::optional<net::OverrideRecord> o = OverrideOf(d)) {
		s.spectator = o->wasSpectator ? 1 : 0;
		s.local = o->localHumans | (net::AllSlotsOf(s.slots) & ~s.humans); // its humans, and the computers (types 2, 3)
		s.remote = s.humans & ~o->localHumans;
	}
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
	bool online = false;
	bool ggpo = false;        // the director override rewrote it: the sidecar's GGPO netplay runs it (SC2)
	bool startLogged = false; // the I10 start line (a GGPO battle's waits for its plan, LogGgpoStart)
	int number = 0; // the online battle counter (I10; SC2's bslots n)
	bool haveResults = false;
	TeamResults start{}, latest{}; // latest: read on the game thread each update, so a gone System is never read
	BattleTracker tracker;
	GgpoTotals ggpoTotals;
	DirectorSample before{};
	double updateStartMs = 0, openedMs = 0;
};

std::mutex g_lock; // the Updates run on the game thread; FrameEnd may not
Battle g_battle;
int g_onlineBattles;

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

// The roles this machine knows from the room alone (native netcode, or a GGPO battle whose plan never came).
Roles NativeRoles(bool spectator) {
	EmberNetMember self{}, list[8]{};
	const int selfSeat = EmberNetClient::Get().Self(self) ? self.seat : -1;
	const int n = EmberNetClient::Get().Members(list, static_cast<int>(std::size(list)));
	std::vector<Member> members;
	for (int i = 0; i < n && i < static_cast<int>(std::size(list)); ++i) members.push_back({list[i].seat, list[i].up != 0});
	return BattleRoles(members, selfSeat, spectator);
}

void Open(Battle& b) {
	const DirectorSample d = Read(b.d);
	b.online = d.online != 0;
	b.ggpo = b.online && OverrideOf(b.d).has_value();
	b.startLogged = false;
	b.ggpoTotals = {};
	b.haveResults = b.time && ReadTeamResults(b.time, b.start);
	b.latest = b.start;
	b.openedMs = NowMs();
	Log("%s", DirectorSlotsLine(d).c_str());
	Log("input: director %p mode %u delay %u key %u frame %u%s", static_cast<void*>(b.d), d.mode, d.delay, d.key, d.frame,
	    b.ggpo ? " (override on: GGPO netplay)" : "");
	if (!b.online) return;
	b.number = ++g_onlineBattles;
	if (b.ggpo) return; // its start line comes with its plan (LogGgpoStart)
	Log("%s", BattleStartLine(b.number, NativeRoles(d.spectator != 0), static_cast<int>(d.delay), "native").c_str());
	b.startLogged = true;
}

// The round line, then the over and summary lines (online battles), then one line for every battle.
void Close(Battle& b, const char* why) {
	std::vector<std::string> lines;
	b.tracker.Finish(lines);
	LogLines(lines);
	const int a = b.haveResults ? b.latest.roundsWon[0] - b.start.roundsWon[0] : 0;
	const int c = b.haveResults ? b.latest.roundsWon[1] - b.start.roundsWon[1] : 0;
	const BattleCounters& counters = b.tracker.Counters();
	if (b.online) {
		if (!b.startLogged) {
			// A GGPO battle whose plan never opened a session: what the room says, delay 0 (none was set).
			Log("%s", BattleStartLine(b.number, NativeRoles(b.before.spectator != 0), 0, "ggpo").c_str());
			b.startLogged = true;
		}
		Log("%s", BattleOverLine(b.number, counters.frames, a, c).c_str());
		Log("%s", (b.ggpo ? GgpoSummaryLine(b.number, b.ggpoTotals, counters.slowestMs) : BattleSummaryLine(b.number, counters)).c_str());
	}
	Log("input: battle over (%s) after %.1f s: frames %d rounds %d-%d%s", why, (NowMs() - b.openedMs) / 1000, counters.frames, a, c,
	    b.haveResults ? "" : " (no team counters)");
}

// The native checksum: the gameplay state without the Input::Director's rings. On the native netcode each machine's
// rings hold its own confirmed slots and predictions for the others, so they differ between peers whose battles
// agree. The rings are D's own memento (Detail::Director, the MementoTable key); the Input::Director facade has no
// memento, so the walk never yields it.
} // namespace

bool FighterComponentRange(const void* fighter, int k, size_t& begin, size_t& end) {
	if (!g_build || k < 0 || k >= kFighterComponents) return false;
	if (*static_cast<const uintptr_t*>(fighter) != Rebase(g_build->charaActorVftable)) return false;
	void* mementoable = const_cast<BYTE*>(static_cast<const BYTE*>(fighter)) + kFighterMementoable;
	void** vt = *static_cast<void***>(mementoable);
	const size_t size = static_cast<size_t>(reinterpret_cast<int(__thiscall*)(void*)>(vt[0])(mementoable));
	if (size < kFighterComponentTable + 4 * kFighterComponents) return false;
	std::vector<BYTE> buffer(size, 0);
	reinterpret_cast<void(__thiscall*)(void*, void*)>(vt[1])(mementoable, buffer.data());
	std::array<uint32_t, kFighterComponents> table{};
	memcpy(table.data(), &buffer[kFighterComponentTable], sizeof table);
	reinterpret_cast<void(__thiscall*)(void*, void*)>(vt[2])(mementoable, buffer.data());
	uint32_t b = 0, e = 0;
	if (!ComponentSpan(table.data(), kFighterComponents, k, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buffer.data())),
	                   static_cast<uint32_t>(size), b, e) || b < 4)
		return false;
	begin = b - 4; // the hashed bytes leave out the memento's vftable
	end = e - 4;
	return true;
}

namespace {

uint32_t NativeChecksum(void* system, const BYTE* d, int battle, const DirectorSample& at) {
	auto states = System(system).GameplayStates();
	for (auto& s : states) {
		if (s.object == d) s.bytes.clear();
		// Each fighter's Command::Component (its input command buffers). The frames between the confirmed frame
		// (D+0x60) and Finish ran on the other machines' predicted input, and Finish puts the director in mode 1
		// (C 0x823600: D+0x88 = 1), where a late input that contradicts a prediction asks for no replay (C 0x822890
		// requests one only in mode 2). The buffers keep those inputs, differently on each machine, into the next
		// rounds. SFXT_LAB_KO (test PC lab 2026-11-09, ko2): with one slot's input predicted over the 8 frames up
		// to a KO, the only hashed bytes that changed were that team's fighters' +0x22f2..+0x254c, inside the
		// component's +0x21bc..+0x25ac; nothing else, and no change from the global seeds or the x87 precision.
		size_t begin = 0, end = 0;
		if (FighterComponentRange(s.object, kFighterCommandComponent, begin, end))
			for (size_t o = begin; o < end && o < s.bytes.size(); ++o) s.bytes[o] = 0;
	}
	// SFXT_STATE_DUMP=1: the hashed state behind each native sum, one "class hexbytes" line per object, to
	// native-<battle>-<round>-<frame>.txt in the data folder, so two machines' dumps diff object by object.
	static const bool dump = getenv("SFXT_STATE_DUMP") != nullptr;
	if (dump) {
		wchar_t name[64];
		swprintf_s(name, L"native-%d-%u-%u.txt", battle, at.key, at.frame);
		if (const std::wstring path = instance::DataPath(name); !path.empty()) {
			if (FILE* f = _wfopen(path.c_str(), L"w")) {
				static const char digits[] = "0123456789abcdef";
				std::string line;
				for (const auto& s : states) {
					line.assign(ClassName(s.object));
					line += ' ';
					for (BYTE b : s.bytes) line += digits[b >> 4], line += digits[b & 15];
					line += '\n';
					fputs(line.c_str(), f);
				}
				fclose(f);
			}
		}
	}
	return System::Checksum(states);
}

// The native checksum walks the game's mementos on the retail netcode path: only in harness runs (SFXT_BOT, as
// BotSlots).
bool NativeChecksums() {
	static const bool on = getenv("SFXT_BOT") != nullptr;
	return on;
}

// I9 hooks. The round reset is also called from the message handler (RoundStart, RoundJump, MatchRestart), so the
// reset hook runs nested inside the message hook: neither holds a lock while it calls the game.
using RoundResetFn = int(__stdcall*)(BYTE* d, uint32_t key);
using MessageFn = int(__stdcall*)(BYTE* d, void* message);
RoundResetFn g_roundReset;
MessageFn g_message;

bool OverrideNow(const BYTE* d) {
	return net::OverrideActive(RollbackSwitch(), *reinterpret_cast<const uint32_t*>(d + net::override_offsets::kOnline),
	                           RollbackSwitch() && EmberNetClient::Get().Present());
}

int __stdcall RoundResetHook(BYTE* d, uint32_t key) {
	if (!d || !OverrideNow(d)) {
		{
			std::lock_guard<std::mutex> lock(g_overrideLock);
			g_newestOverridden = false;
		}
		return g_roundReset(d, key);
	}
	{
		std::lock_guard<std::mutex> lock(g_overrideLock);
		net::PreRoundReset(d, key, g_override);
		g_newestOverridden = true;
	}
	const int result = g_roundReset(d, key);
	net::OverrideRecord record;
	{
		std::lock_guard<std::mutex> lock(g_overrideLock);
		net::PostRoundReset(d, key, g_override);
		record = g_override;
	}
	// Once per reset outside a resimulation is at most a few per battle; a rollback across a reset is refused anyway.
	static int logged;
	if (logged++ < 64)
		Log("input: override round reset key %u: local 0x%x humans 0x%x slots %u%s%s", key, record.localHumans, record.humans, record.slots,
		    record.wasSpectator ? " (spectator)" : "", record.readyOutOfRange ? " (no ready word for this key)" : "");
	return result;
}

int __stdcall MessageHook(BYTE* d, void* message) {
	const int result = g_message(d, message);
	if (d && OverrideNow(d) && net::PostMessage(d)) {
		static int logged;
		if (logged++ < 16) Log("input: override mode 2 -> 1 (the rings stay in the memento)");
	}
	return result;
}

} // namespace

bool RollbackSwitch() {
	static const bool on = net::OnlineRollbackEnabled(getenv("SFXT_ONLINE_ROLLBACK"));
	return on;
}

void AttachDirectorHooks() {
	const OnlineBuild* online = Addresses();
	if (!online || !online->inputRoundReset || !online->inputMessage) return;
	g_roundReset = reinterpret_cast<RoundResetFn>(Rebase(online->inputRoundReset));
	DetourAttach(reinterpret_cast<PVOID*>(&g_roundReset), reinterpret_cast<PVOID>(RoundResetHook));
	g_message = reinterpret_cast<MessageFn>(Rebase(online->inputMessage));
	DetourAttach(reinterpret_cast<PVOID*>(&g_message), reinterpret_cast<PVOID>(MessageHook));
	Log("input: director override hooks %s (SFXT_ONLINE_ROLLBACK %s)", "attached", RollbackSwitch() ? "on" : "off");
}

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
	// Not on GGPO: the native sums compare the native netcode's peers (a GGPO battle has its own, the `sum` lines).
	if (b.online && !b.ggpo && NativeChecksums() && b.tracker.ChecksumDue(after))
		lines.push_back(b.tracker.Checksum(after, NativeChecksum(system, b.d, b.number, after)));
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

uint32_t BotSlots(const void* director) {
	static const bool bot = getenv("SFXT_BOT") != nullptr;
	if (!bot) return 0;
	std::lock_guard<std::mutex> lock(g_lock);
	const Battle& b = g_battle;
	if (b.state != Battle::State::Open || !b.online || b.ggpo || b.d != director) return 0;
	const DirectorSample d = Read(b.d);
	return d.fighting ? d.LocalHumans() : 0;
}

bool OverrideOnNewestDirector() {
	std::lock_guard<std::mutex> lock(g_overrideLock);
	return g_newestOverridden;
}

bool RollbackBattleOf(void* system, RollbackBattle& out) {
	if (!Addresses()) return false;
	std::optional<net::OverrideRecord> record;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		const Battle& b = g_battle;
		// Open, or Done after its match was counted while its System still runs the outro on the GGPO session.
		if ((b.state != Battle::State::Open && b.state != Battle::State::Done) || b.system != system || !b.ggpo) return false;
		out = {};
		out.number = b.number;
		out.system = b.system;
		record = OverrideOf(b.d);
	}
	if (!record) return false;
	out.localMask = record->localHumans;
	out.humans = record->humans;
	out.slots = record->slots;
	out.spectator = record->wasSpectator;
	return true;
}

bool RollbackBattleAlive(int number) {
	if (!Addresses()) return false;
	std::lock_guard<std::mutex> lock(g_lock);
	const Battle& b = g_battle;
	return b.state != Battle::State::Idle && b.ggpo && b.number == number && GetTickCount() - b.lastUpdate <= kGoneMs;
}

void LogGgpoStart(int number, int members, const std::vector<int>& machines, const std::vector<int>& spectators, int delay) {
	std::lock_guard<std::mutex> lock(g_lock);
	Battle& b = g_battle;
	if (!b.ggpo || b.number != number || b.startLogged) return;
	Roles roles;
	roles.members = members;
	roles.machines = machines;
	roles.spectators = spectators;
	Log("%s", BattleStartLine(number, roles, delay, "ggpo").c_str());
	b.startLogged = true;
}

void ReportGgpo(int number, const GgpoTotals& totals) {
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_battle.ggpo && g_battle.number == number) g_battle.ggpoTotals = totals;
}

} // namespace sfxt::online
