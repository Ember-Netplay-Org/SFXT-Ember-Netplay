// SFxT prototype sidecar: hooks the battle step and, with SFXT_ROLLBACK_STRESS=N,
// rolls the battle back N frames every N frames, resimulates and compares the
// state hash of every mementoable object with the one the first run produced.
// Log: <data dir>\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\sfxt; Instance.cxx). An overlay in the top left shows the same
// results on screen (SFXT_OVERLAY=0 turns it off).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <algorithm>
#include <bitset>
#include <intrin.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <share.h>
#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <set>
#include <vector>

#include <tlhelp32.h>

#include <detours/detours.h>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <ggponet.h>
#include <common/sf4e__PacingController.hxx>

#include "AsyncWriter.hxx"
#include "ConsoleColours.hxx"
#include "Documents.hxx"
#include "EmberNetClient.hxx"
#include "Expiry.hxx"
#include "Guests.hxx"
#include "Hitch.hxx"
#include "Instance.hxx"
#include "NativeRoom.hxx"
#include "NetSession.hxx"
#include "Reports.hxx"
#include "SidecarSound.hxx"
#include "Room.hxx"
#include "Version.hxx"
#include "net/ActorTimers.hxx"
#include "net/FighterTail.hxx"
#include "net/MotionTracks.hxx"
#include "net/SoundQueueMap.hxx"
#include "net/BattleNet.hxx"
#include "net/BotIdle.hxx"
#include "net/DelayChoice.hxx"
#include "net/DirectorOverride.hxx"
#include "net/HudFollow.hxx"
#include "net/SoundStubs.hxx"
#include "net/StartGate.hxx"
#include "OnlineBattle.hxx"
#include "LobbyPairing.hxx"
#include "OnlineLobby.hxx"
#include "Sfxt.hxx"
#include "patch/Redirect.hxx"
#include "RoomLink.hxx"
#include "RoomOverlay.hxx"
#include "ui/Cursor.hxx"

// imgui_impl_win32.h declares this only under #if 0; forward-declare at global scope.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace sfxt {

bool g_resimulating; // a rollback replays frames (also read by SidecarSound.cxx)

namespace {

using UpdateFn = int(__thiscall*)(void* system);
UpdateFn g_update;
int g_stress; // rollback distance in frames, 0 = off
DWORD g_frame;
void* g_system;
volatile LONG g_updates;   // System::Update calls, for the hang watchdog
volatile LONG g_inUpdate;  // the game thread is inside one (the watchdog only looks then)
HANDLE g_gameThread;       // the thread that runs them

// The game's own battle update: every call of it from a battle update goes through here, timed for the hitch lines as
// the sim, or the resim while a rollback replays (HITCH).
int GameUpdate(void* system) {
	if (g_resimulating) hitch::Resimulated();
	const hitch::Timer timer(g_resimulating ? net::FramePart::Resim : net::FramePart::Sim);
	return g_update(system);
}
// Rollback must not run during a round's intro/round-start: restoring there rewinds
// the flow so control never transfers. Recording is harmless; only the check (which
// restores) is gated. The lock covers the first round's intro and re-arms whenever the
// memento rings wipe (a round restarting), detected by RingValidCount dropping.
constexpr int kIntroFrames = 240; // ~4 s at 60 fps, longer than any intro
int g_introLock;
DWORD g_prevRingValid;

// What the overlay shows. Written by the battle step, read by Present.
// ponytail: unsynchronized; both run on the game's main thread so far, and a torn int only misdraws one frame.
struct Stats {
	int checks, failed, skipped;
	DWORD lastFrame, firstDesync;
	size_t objects;
	int mismatches;
	double ms;
} g_stats;

// Inputs per battle frame, as first read from the pads. A resimulated frame
// reads them back instead of the live pads, so it replays exactly.
// ponytail: grows for the whole battle (16 bytes a frame); a ring once GGPO owns inputs.
using Pads = std::array<DWORD, kPadSlots>;
std::vector<Pads> g_inputs;
size_t g_inputCursor;
std::vector<size_t> g_inputAtFrame; // g_inputs index when frame f's update began

// State the native mementos miss, snapshotted per frame and written back on
// rollback. On in netplay, else SFXT_EXTRA=1.
// - Each fighter's tail (actor +0x1C30..): the box transforms and the input history. Its heap-holding words (the hit
//   vector and three others, net/FighterTail.hxx) stay live: putting back an older hit vector freed its buffer twice.
// - Each fighter's ActionComponent motion controller (+0x5C0, 0x8F0 bytes): the
//   animation tracks and blend ring the pose is evaluated from. The game's memento
//   skips it and only marks every track dirty on restore, so the first resimulated
//   frame re-samples instead of blending: bones, world transforms and hitboxes come
//   out different, which is what desyncs supers and tags. Its 80 track shared_ptrs are
//   set once in the ctor, so a raw copy keeps them; +0x8B4 is a shared_ptr to the current
//   Action that a restore leaves live (kMotionAction): a raw copy of it freed an Action
//   still in use (the Deck's R6025 pure virtual call). The game's memento restores the
//   current Action itself (ActionComponent +0x580).
// - Each projectile's and fighter's actor timers (+0x60..+0xA4, net/ActorTimers.hxx): they gate a projectile's
//   movement, and left live they desynced a beta 4 match.
// ponytail: fixed windows, raw copy, pruned to a short ring; widen if a desync shows more.
bool g_extra;
constexpr size_t kExtraBegin = net::kFighterTailBegin, kExtraEnd = net::kFighterTailEnd; // its heap words stay live
constexpr size_t kMotionBegin = 0x5C0, kMotionEnd = 0xEB0, kMotionAction = 0x8B4;
// Keyed by the address copied from: the fighter tail or its motion controller.
std::unordered_map<BYTE*, std::unordered_map<DWORD, std::vector<BYTE>>> g_extraState;
std::unordered_map<void*, BYTE*> g_actionComponents; // fighter -> its ActionComponent, Time director -> its time state, per battle
std::vector<void*> g_fighterOrder; // the fighters in the order the first save met them, per battle (the lab's numbers)
// BETA13: each fighter's voice component's last voice handle (+0x170, written by 0x8AB800) and next event (+0x174:
// 0x8AAFE0 sets 1/3/5/6, the voice chain -1), which no memento holds: the voice chain now runs in the sim (a stub's end),
// so a rollback across that end must give it back its +0x174, and the partner's, which the chain's own 0x8AAFE0 writes.
// Not hashed, not sent.
std::unordered_map<void*, BYTE*> g_voiceComponents; // fighter -> its voice component, per battle
constexpr size_t kVoiceHandle = 0x170, kVoiceStateEnd = 0x178;
constexpr size_t kFinishReason = 0x4D8; // time state: why the round ended (KO, time out), 0 while it runs; past its memento
// Time state past its memento (+0x184..+0x1F4): the KO frame records the round there
// (rounds played, the round history, the match result, the current round with its finish
// reason) and in each team (+0x40..+0x80: streak, matches, rounds, wins, finish types).
constexpr size_t kRoundsPlayed = 0x200, kHistoryBegin = 0x208, kHistoryEnd = 0x3CC, kCurrentRound = 0x4C8, kCurrentRoundEnd = 0x504;
constexpr size_t kTeamSize = 0x304, kTeamBegin = 0x40, kTeamEnd = 0x80;
BYTE* g_timeState; // this battle's (one reference to it is kept, below), for the match's winner

// Each team's rounds won this match: its result counters (+0x40..+0x80) hold, as words, the match
// won, matches played, wins, rounds played, rounds won (+0x50), rounds lost, then finish types
// (mapped from the first winner-stays test's matches).
constexpr size_t kMatchesPlayed = 0x44, kRoundsWon = 0x50;
constexpr size_t kTeams = 0x74; // vector<Team> begin/end in the time state
bool TeamTotals(long long (&totals)[2]) {
	TeamResults results;
	if (!g_timeState || !ReadTeamResults(g_timeState, results)) return false;
	for (int side = 0; side < 2; ++side) totals[side] = results.roundsWon[side];
	return true;
}
long long g_teamStart[2];
bool g_teamStartTaken;

} // namespace

BYTE* TimeStateOf(void* timeDirector) {
	void* owner = *reinterpret_cast<void**>(static_cast<BYTE*>(timeDirector) + 0x4C);
	void* out[2] = {};
	// ponytail: (director+0x4C)->vf13 hands back a shared_ptr; its one reference is kept (one per battle).
	reinterpret_cast<void(__thiscall*)(void*, void**)>((*static_cast<void***>(owner))[13])(owner, out);
	return static_cast<BYTE*>(out[0]);
}

bool ReadTeamResults(const BYTE* timeState, TeamResults& out) {
	auto* const* teams = reinterpret_cast<const BYTE* const*>(timeState + kTeams);
	if (!teams[0] || teams[1] - teams[0] < static_cast<ptrdiff_t>(2 * kTeamSize)) return false;
	for (int side = 0; side < 2; ++side) {
		const BYTE* counters = teams[0] + side * kTeamSize;
		out.matchesPlayed[side] = *reinterpret_cast<const int*>(counters + kMatchesPlayed);
		out.roundsWon[side] = *reinterpret_cast<const int*>(counters + kRoundsWon);
	}
	return true;
}

namespace {

// The KO freeze pauses the battle clocks with a pause mask (pause object at System+0x54:
// +0x14 mask, +0x18 release), which no memento holds and the Match director's own restore
// clears; it ends when the input frame latched at Match director +0x1E4 is passed.
constexpr size_t kPauseObject = 0x54, kPauseMasks = 0x14, kFreezeLatch = 0x1E4, kTimeFlags = 0x1F4;

// The replay recorder (Battle::ReplayIO, a process singleton outside every memento). The input director's step
// (S 0x82A290 / C 0x8250A0) appends each frame's pads from its record cursor (D+0x6C, in the pad window, so a rollback
// rewinds it) to one run-length stream per slot and round through ReplayIO vf8, and its Finish frame stops the recording
// (S 0x823110 / C 0x81DF10, vf7: flush, slot state 0). Replay::Director's step (its vf9, S 0x8238E0 / C 0x81E6E0)
// counts each slot's frames while it records or plays (+0x58..+0x64, its memento): the playback index, read only when a
// slot plays (S 0x822F00 / C 0x81DD00, state 2, a replay being watched). A rollback that left the recorder as it was appended the replayed frames a second time (BATTLE_INPUT Q5,
// U19), and one across a KO replayed the last Fight frames with recording already stopped, so those counters came out
// short on the peer that rolled back more (M3 150/30/3: 0x1f vs 0x21). Saved with the frame: each slot (5 round streams
// {+4 codec, +8 buffer, +0xC capacity, +0x10 bytes, +0x14 frames}, +0x8C state 0 idle / 1 record / 2 play, +0x90 round)
// and the recorded round's codec state past its vftable (+4 frames, +8 bytes, +0xC buffer, +0x10 write pointer, +0x14
// capacity, +0x18 last pad, +0x1C repeat count). The codec only writes at its write pointer, and the saved replay is
// cut at the stream's byte count, so a rewound stream overwrites what the abandoned frames wrote. The buffers and
// codecs are made once with the singleton; vf2 (loading a replay to watch) is the only other writer and runs outside
// a battle. The codec never reallocates: its append (vf3, S 0x57D830 / C 0x57D570, same code) writes only while the
// write pointer is below buffer + capacity, and its reset (vf1) takes the stream's buffer and capacity. RestoreExtra
// still checks those words before it copies a slot or codec back (RestoreReplayRegion). The counters are also saved
// here: the director's memento ring is made with 20 or 50 slots (its record, S 0x8229E0 / C 0x81D7E0), and HasId only
// checks the Time director's 50, so a deep rollback's re-saves could evict the frame from the shorter ring and its
// restore would silently keep the live counters.
constexpr size_t kReplaySlots = 0x10, kReplaySlotCount = 4, kReplaySlotSize = 0x94, kReplayRounds = 5, kReplayStreamSize = 0x1C, kReplayCodec = 4;
constexpr size_t kReplayState = 0x8C, kReplayRound = 0x90, kReplayStreamBuffer = 8, kReplayStreamCapacity = 0xC, kReplayStreamBytes = 0x10,
                 kReplayStreamFrames = 0x14;
constexpr size_t kReplayCodecState = 4, kReplayCodecStateEnd = 0x20, kReplayCodecBuffer = 0xC, kReplayCodecCapacity = 0x14,
                 kReplayCodecLastPad = 0x18, kReplayCodecRepeat = 0x1C, kReplayCounters = 0x58, kReplayCountersSize = 0x10;

// What a ForEachExtra region is, for the restores that treat one specially (the callback's third argument).
enum class ExtraKind { Plain, Motion, FighterTail, ReplaySlot, ReplayCodec };

const OnlineBuild* ReplayBuild() {
	static const OnlineBuild* online = [] {
		const OnlineBuild* b = FindOnlineBuild(g_build->name);
		return b && b->replayIoGlobal ? b : nullptr;
	}();
	return online;
}

bool IsReplayDirector(const void* object) {
	return ReplayBuild() && *static_cast<const uintptr_t*>(object) == Rebase(ReplayBuild()->replayDirectorVftable);
}

BYTE* ReplayIo() {
	if (!ReplayBuild()) return nullptr;
	auto* io = *reinterpret_cast<BYTE**>(Rebase(ReplayBuild()->replayIoGlobal));
	return io && *reinterpret_cast<uintptr_t*>(io) == Rebase(ReplayBuild()->replayIoVftable) ? io : nullptr;
}

template <class F> void ForEachReplayExtra(F&& f) {
	BYTE* io = ReplayIo();
	if (!io) return;
	for (size_t slot = 0; slot < kReplaySlotCount; ++slot) {
		BYTE* s = io + kReplaySlots + slot * kReplaySlotSize;
		f(s, kReplaySlotSize, ExtraKind::ReplaySlot);
		// Only the round being recorded writes. Read after f: a restore picks the codec of the restored round. A
		// rollback across "Ready" restores the slot to round r-1 and that round's codec, and leaves round r's codec as
		// the abandoned frames wrote it. The re-sim's Ready step (the director's vf15, S 0x8234F0 / C 0x81E2F0, calls
		// S 0x823350 / C 0x81E150 at +0x10E) then starts the recording again through ReplayIO vf6 (S 0x80D510 /
		// C 0x808310, same code), which for each slot it records sets state 1 and the round, zeroes that round's stream
		// bytes and frames and resets its codec (vf1 with the stream's buffer and capacity), so round r is written from
		// its start again. The lab does not run this path: SFXT_LAB_RECORD calls vf6 outside the simulation.
		const DWORD round = *reinterpret_cast<const DWORD*>(s + kReplayRound);
		BYTE* codec = round < kReplayRounds ? *reinterpret_cast<BYTE**>(s + round * kReplayStreamSize + kReplayCodec) : nullptr;
		if (codec && *reinterpret_cast<uintptr_t*>(codec) == Rebase(ReplayBuild()->replayCodecVftable))
			f(codec + kReplayCodecState, kReplayCodecStateEnd - kReplayCodecState, ExtraKind::ReplayCodec);
	}
}

template <class F> void ForEachExtra(System& system, F&& f) {
	if (BYTE* pause = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(g_system) + kPauseObject)) f(pause + kPauseMasks, 8);
	ForEachReplayExtra(f);
	static uintptr_t matchDirector, projectileActor;
	system.ForEachObject([&](void* object) {
		const auto vftable = reinterpret_cast<uintptr_t>(*static_cast<void**>(object));
		if (!matchDirector && strstr(ClassName(object), "?AVDirector@Match@Battle")) matchDirector = vftable;
		if (!projectileActor && strstr(ClassName(object), "?AVActor@Detail@Projectile@Battle")) projectileActor = vftable;
		// Every projectile's and fighter's actor timers, which no memento holds (net/ActorTimers.hxx).
		if (vftable == projectileActor || vftable == Rebase(g_build->charaActorVftable))
			f(static_cast<BYTE*>(object) + net::kActorTimersBegin, net::kActorTimersEnd - net::kActorTimersBegin);
		if (vftable == matchDirector) {
			f(static_cast<BYTE*>(object) + kFreezeLatch, 4);
			return;
		}
		if (IsReplayDirector(object)) {
			f(static_cast<BYTE*>(object) + kReplayCounters, kReplayCountersSize);
			return;
		}
		if (vftable == Rebase(g_build->timeDirectorVftable)) {
			// A rollback across a KO must take the recorded round back, or the replay
			// counts the KO twice (and the Fight scene asks for Finish while it is set).
			BYTE*& time = g_actionComponents[object];
			if (!time) time = TimeStateOf(object);
			if (time) {
				g_timeState = time;
				f(time + kTimeFlags, 4); // Fight active (bit 2), freeze release (bit 4)
				f(time + kRoundsPlayed, 4);
				f(time + kHistoryBegin, kHistoryEnd - kHistoryBegin); // history, then the match result
				f(time + kCurrentRound, kCurrentRoundEnd - kCurrentRound);
				auto* const* teams = reinterpret_cast<BYTE* const*>(time + kTeams);
				for (BYTE* team = teams[0]; team && team < teams[1]; team += kTeamSize) f(team + kTeamBegin, kTeamEnd - kTeamBegin);
			}
			return;
		}
		if (vftable != Rebase(g_build->charaActorVftable)) return;
		auto* p = static_cast<BYTE*>(object);
		f(p + kExtraBegin, kExtraEnd - kExtraBegin, ExtraKind::FighterTail);
		BYTE*& action = g_actionComponents[object];
		if (!action) {
			void* component[2] = {};
			// The getter's reference is never released: one leak per fighter per battle, on purpose (Beta 14). The real
			// hazard is the motion memento's raw restore of +0x5C0..+0xEB0, which holds the ActionComponent's 80 track
			// shared_ptrs (released by 0x479790): if a track changes during a battle, a restore puts back a pointer whose
			// count was not taken. The kept reference only keeps the component alive past battle exit, which hid that;
			// releasing it crashed (B14, SFTK+0x84740, a weak release on a freed control block in CommandSequencer::Detail's
			// dtor 0x4846F0). Re-land the release only with a per-element restore of the tracks, or a lab proof that they
			// never change (a read-only check, off by default, kept out of the desync hash).
			reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(g_build->actionComponent))(component, object);
			action = static_cast<BYTE*>(component[0]);
			g_fighterOrder.push_back(object);
		}
		if (action) f(action + kMotionBegin, kMotionEnd - kMotionBegin, ExtraKind::Motion);
		static const uintptr_t voiceComponentOf = [] {
			const OnlineBuild* online = FindOnlineBuild(g_build->name);
			return online && online->voiceComponent ? Rebase(online->voiceComponent) : 0;
		}();
		if (voiceComponentOf) {
			BYTE*& voice = g_voiceComponents[object];
			if (!voice) {
				void* component[2] = {};
				void* fighter[2] = {object, nullptr}; // 0x4FC680 reads only the object of the shared_ptr it is given
				// Never released either (one leak per fighter per battle), out of caution only: no hazard is known for the
				// voice component's few bytes; it follows the ActionComponent above until that one is settled.
				reinterpret_cast<void*(__stdcall*)(void**, void**)>(voiceComponentOf)(component, fighter);
				voice = static_cast<BYTE*>(component[0]);
			}
			if (voice) f(voice + kVoiceHandle, kVoiceStateEnd - kVoiceHandle);
		}
	});
}

// Lab line: each slot's recorder state, round and recorded frames, the FNV-1a hash of that round's recorded bytes and
// its codec's last pad and repeat count, and the Replay director's counters. The hash and the codec words catch a
// replayed string that differs from the live one with the same frame count.
std::string ReplayRecorderState(System& system) {
	std::string out;
	char buf[96];
	if (BYTE* io = ReplayIo()) {
		for (size_t slot = 0; slot < kReplaySlotCount; ++slot) {
			const BYTE* s = io + kReplaySlots + slot * kReplaySlotSize;
			const DWORD state = *reinterpret_cast<const DWORD*>(s + kReplayState), round = *reinterpret_cast<const DWORD*>(s + kReplayRound);
			DWORD frames = 0, hash = 0, lastPad = 0, repeat = 0;
			if (round < kReplayRounds) {
				const BYTE* stream = s + round * kReplayStreamSize;
				frames = *reinterpret_cast<const DWORD*>(stream + kReplayStreamFrames);
				const BYTE* data = *reinterpret_cast<const BYTE* const*>(stream + kReplayStreamBuffer);
				const DWORD bytes = *reinterpret_cast<const DWORD*>(stream + kReplayStreamBytes);
				if (data && bytes <= *reinterpret_cast<const DWORD*>(stream + kReplayStreamCapacity)) {
					hash = 2166136261u;
					for (DWORD i = 0; i < bytes; ++i) hash = (hash ^ data[i]) * 16777619u;
				}
				const BYTE* codec = *reinterpret_cast<const BYTE* const*>(stream + kReplayCodec);
				if (codec && *reinterpret_cast<const uintptr_t*>(codec) == Rebase(ReplayBuild()->replayCodecVftable)) {
					lastPad = *reinterpret_cast<const DWORD*>(codec + kReplayCodecLastPad);
					repeat = *reinterpret_cast<const DWORD*>(codec + kReplayCodecRepeat);
				}
			}
			sprintf_s(buf, " %zu:%lu/r%lu/%lu h%08lx p%lx c%lu", slot, state, round, frames, hash, lastPad, repeat);
			out += buf;
		}
	} else {
		out += " no recorder";
	}
	system.ForEachObject([&](void* object) {
		if (!IsReplayDirector(object)) return;
		const auto* c = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(object) + kReplayCounters);
		sprintf_s(buf, ", counters %lu %lu %lu %lu", c[0], c[1], c[2], c[3]);
		out += buf;
	});
	return out;
}

void RecordExtra(System& system, DWORD id) {
	if (!g_extra) return;
	ForEachExtra(system, [&](BYTE* p, size_t n, ExtraKind = ExtraKind::Plain) {
		auto& ring = g_extraState[p];
		ring[id].assign(p, p + n);
		if (id > 120) ring.erase(id - 120);
	});
}

// A replay slot or codec is copied back raw, buffer pointers and capacities included: the same bytes while those have
// not moved. If one did (a replay loaded, or a reallocation not seen in IDA), the saved copy would write back a stale
// pointer, so the region is left live instead (logged once). Offsets are into the region ForEachReplayExtra passes.
bool ReplayPointersMoved(const BYTE* live, const BYTE* saved, ExtraKind kind) {
	const auto moved = [&](size_t offset) { return memcmp(live + offset, saved + offset, sizeof(DWORD)) != 0; };
	if (kind == ExtraKind::ReplayCodec)
		return moved(kReplayCodecBuffer - kReplayCodecState) || moved(kReplayCodecCapacity - kReplayCodecState);
	for (size_t round = 0; round < kReplayRounds; ++round) {
		const size_t stream = round * kReplayStreamSize;
		if (moved(stream + kReplayCodec) || moved(stream + kReplayStreamBuffer) || moved(stream + kReplayStreamCapacity)) return true;
	}
	return false;
}

// Lab only (SFXT_LAB), read-only: the check the ForEachExtra comment asks for. Before a restore writes a fighter's motion
// block back, its 80 track shared_ptrs (net/MotionTracks.hxx) are compared with the copy it writes; one line per
// fighter and track the first time they differ (the raw copy would put back a pointer whose count was not taken).
// The fighter number is the order the first save met the fighters; its code is the forced pick of that number, which
// assumes that order is the slots' (not verified: compare the motion pointer with the "chara %p" lines).
// Nothing is changed and nothing reaches the checksums.
void CheckMotionTracks(const BYTE* live, const BYTE* saved, DWORD id) {
	static const bool lab = getenv("SFXT_LAB") != nullptr;
	if (!lab) return;
	int fighter = -1;
	for (const auto& [object, action] : g_actionComponents)
		if (action && action + kMotionBegin == live) {
			const auto at = std::find(g_fighterOrder.begin(), g_fighterOrder.end(), object);
			if (at != g_fighterOrder.end()) fighter = static_cast<int>(at - g_fighterOrder.begin());
		}
	static std::set<std::pair<const BYTE*, size_t>> told; // per motion block and track, for the process
	net::TrackChanges(saved, live, [&](size_t slot, net::TrackWords was, net::TrackWords now) {
		if (!told.insert({live, slot}).second) return;
		const char* code = ForcedPickCode(fighter);
		// saved -> live: what the save held, what is there now (and the restore is about to overwrite)
		Log("lab: tracks: fighter %d slot %zu changed %08x -> %08x (chara %s; control %08x -> %08x; restore of frame %lu, motion %p)",
		    fighter, slot, was.object, now.object, *code ? code : "?", was.control, now.control, id, live);
	});
}

void RestoreExtra(System& system, DWORD id) {
	if (!g_extra) return;
	ForEachExtra(system, [&](BYTE* p, size_t n, ExtraKind kind = ExtraKind::Plain) {
		auto it = g_extraState.find(p);
		if (it == g_extraState.end()) return;
		auto jt = it->second.find(id);
		if (jt == it->second.end() || jt->second.size() != n) return;
		if ((kind == ExtraKind::ReplaySlot || kind == ExtraKind::ReplayCodec) && ReplayPointersMoved(p, jt->second.data(), kind)) {
			static bool logged;
			if (!logged) {
				logged = true;
				Log("replay: %s buffer moved since frame %lu, restore skipped", kind == ExtraKind::ReplaySlot ? "slot" : "codec", id);
			}
			return;
		}
		if (kind == ExtraKind::FighterTail) {
			// The tail's heap-holding words (the hit vector, ...) stay live: a raw copy put back freed buffers.
			net::RestoreFighterTail(p, jt->second.data(), n, [&](const net::LiveWords& w) {
				static std::set<std::pair<const BYTE*, size_t>> told;
				if (told.size() < 64 && told.insert({p, w.begin}).second)
					Log("extra: fighter %p tail +0x%zx..+0x%zx moved since frame %lu: left live", p - kExtraBegin, w.begin, w.end, id);
			});
			return;
		}
		const bool motion = kind == ExtraKind::Motion;
		BYTE action[8];
		if (motion) CheckMotionTracks(p, jt->second.data(), id);
		if (motion) std::copy_n(p + kMotionAction, 8, action);
		std::copy(jt->second.begin(), jt->second.end(), p);
		if (motion) std::copy_n(action, 8, p + kMotionAction);
	});
}

using ReadPadsFn = int(__thiscall*)(BYTE* input);
ReadPadsFn g_readPads;

// GGPO owns the inputs when a session runs: the pads the game reads for a frame
// are the ones GGPO handed back from ggpo_synchronize_input (set per frame below).
bool g_ggpoInject;
Pads g_ggpoPads;
Pads g_livePads; // last real pads, fed to ggpo_add_local_input

// The battle input object (readPads' this) is in no memento, yet it carries input
// state across frames: the pads (+0x2C), the previous pads (+0x3C), per-frame counters
// (+0x58..+0x6C) and a press history (+0xC0..). A resim that does not start from the
// restored frame's copy counts a held button as a fresh press, so it is saved per frame.
// Pointers sit at +0x4..+0xC only (checked in a live dump); the window starts past them.
// ponytail: fixed window seen in one dump; widen if a lab check shows diffs past +0x100.
constexpr size_t kPadStateBegin = 0x10, kPadStateEnd = 0x100;
BYTE* g_padInput;
std::array<std::array<BYTE, kPadStateEnd - kPadStateBegin>, 128> g_padRing;

int __fastcall ReadPadsHook(BYTE* input, void* /*edx*/) {
	g_padInput = input;
	int result = g_readPads(input);
	MatchBattleStarted();
	auto* pads = reinterpret_cast<DWORD*>(input + kPadButtons);
	std::copy_n(pads, kPadSlots, g_livePads.begin());
	if (g_ggpoInject) {
		std::copy_n(g_ggpoPads.begin(), kPadSlots, pads);
		return result;
	}
	if (!g_stress) return result;
	if (g_resimulating && g_inputCursor < g_inputs.size()) {
		std::copy_n(g_inputs[g_inputCursor++].begin(), kPadSlots, pads);
	} else {
		g_inputs.resize(g_inputCursor);
		g_inputs.push_back({pads[0], pads[1], pads[2], pads[3]});
		++g_inputCursor;
	}
	return result;
}

// This peer's pad as of now. The game's own read was in the last update, a frame before the
// input is sent, as Ember reads it at the start of the battle frame. readPads only fills the
// pad words (+0x2C..+0x3B) from the pad manager, so the update's own read overwrites this one.
DWORD LivePad() {
	if (!g_padInput) return g_livePads[0];
	g_readPads(g_padInput);
	return reinterpret_cast<DWORD*>(g_padInput + kPadButtons)[0];
}

// On MatchStart (stdcall director) the game seeds each fighter's EmRandom (Chara actor
// +0x1C28) with X+0x70 + its index, X from the director's [+0x4C]->vf0 (out shared_ptr).
// That base differs per machine, so in netplay both peers set the same one first.
using MatchSeedFn = void(__stdcall*)(BYTE* director);
MatchSeedFn g_matchSeed;
extern GGPOSession* g_ggpo;
void __stdcall MatchSeedHook(BYTE* director) {
	// An online battle under the override (SC2) seeds too: its GGPO session opens only once its plan is decided, after
	// MatchStart.
	if (BYTE* holder = g_ggpo || online::OverrideOnNewestDirector() ? *reinterpret_cast<BYTE**>(director + 0x4C) : nullptr) {
		BYTE* x[2] = {};
		// ponytail: keeps the one reference vf0 hands out, per match.
		reinterpret_cast<void(__thiscall*)(BYTE*, BYTE**)>((*reinterpret_cast<void***>(holder))[0])(holder, x);
		if (x[0]) {
			Log("match: fighter seed base %08lx -> 5eed0000", *reinterpret_cast<DWORD*>(x[0] + 0x70)); // X has no vftable
			*reinterpret_cast<DWORD*>(x[0] + 0x70) = 0x5EED0000;
		}
	}
	g_matchSeed(director);
	guests::ResetCaches(); // every mode: offline battles never reach the stepped reset
}

// The room blanks the game's menu pads, so the title would count down to the attract demo
// behind it: its waiting states pause while the room is open. Fast boot's Start still reaches
// titleWait then (its countdown is frozen, FastBootAtTitle), so a room at boot does not hold the
// boot at the title.
using TitleStateFn = void(__fastcall*)(void* title, void* edx, void* slot);
TitleStateFn g_titleWait, g_titleDemoWait;
extern bool g_roomOpen;
bool TitlePaused() {
	static bool logged;
	if (g_roomOpen && !logged) Log("room: title countdown paused while the room is open");
	logged = logged || g_roomOpen;
	return g_roomOpen;
}
void __fastcall TitleWaitHook(void* title, void* edx, void* slot) {
	const bool fastBoot = FastBootAtTitle();
	if (!TitlePaused() || fastBoot) g_titleWait(title, edx, slot);
}
void __fastcall TitleDemoWaitHook(void* title, void* edx, void* slot) {
	if (!TitlePaused()) g_titleDemoWait(title, edx, slot);
}


// The game checks each character's regulation files (path in eax, character code std::string
// in esi, extension in edi) by hashing a fresh read against a table that has no entries for
// the PS3/Vita characters whose files ship anyway: BLC (Kuro), CMG (Cole), WHC (Toro). Any
// load of them (the attract demo picks at random) failed the check and the game quit
// ("Error when loading assets"). The real load reads the file separately afterwards.
// MGM (Mega Man) and PCM (Pac-Man) have entries, with the PC data's checksums; GUESTS lets them
// through too rather than list the Complete PC Fix's: the room's fingerprint hashes every guest
// file already (manifest class gameplay), and a data update would change those checksums.
uintptr_t g_integrity;

bool __stdcall Unlisted(const BYTE* code) {
	const size_t size = *reinterpret_cast<const size_t*>(code + 0x10), capacity = *reinterpret_cast<const size_t*>(code + 0x14);
	const char* chars = capacity < 16 ? reinterpret_cast<const char*>(code) : *reinterpret_cast<const char* const*>(code);
	for (const char* unlisted : {"BLC", "CMG", "WHC", "MGM", "PCM"})
		if (size == 3 && !memcmp(chars, unlisted, 3)) {
			if (static int logged; logged++ < 8)
				Log("assets: %s %s (PS3/Vita character), allowed", unlisted,
				    unlisted[0] == 'M' || unlisted[0] == 'P' ? "not checked against the PC data's integrity entries" : "has no integrity entry");
			return true;
		}
	return false;
}

__declspec(naked) void IntegrityHook() {
	__asm {
		push ecx
		push edx
		push eax
		push esi
		call Unlisted
		test al, al
		pop eax
		pop edx
		pop ecx
		jz check
		mov eax, 1
		ret
	check:
		jmp dword ptr [g_integrity]
	}
}

int g_simFrame;   // the GGPO frame being simulated (the last saved or loaded)

// The HUD swaps a team's life bars on the sim's tag message, but only while its cached
// point index still names the character tagging out, and that cache is in no memento:
// one swap a rollback took back left the bars stuck for the rest of the battle. So the
// cache goes back with each restored frame, a replayed frame updates only the cache,
// and after a live frame that followed a rollback the bars are swapped to match it.
using HudChangeFn = void(__fastcall*)(DWORD index, BYTE* data, int side);
HudChangeFn g_hudChange;
BYTE* g_hud;                     // cockpit data +0x44, per battle (seen at its first tag)
std::array<DWORD, 4> g_hudBase;  // the cache before that first tag
std::array<std::array<DWORD, 4>, 128> g_hudRing;
std::bitset<128> g_hudSaved;
std::array<DWORD, 2> g_hudShown; // the point index the bars show, per side
bool g_hudDirty;                 // a rollback touched the cache
bool g_hudStepped;               // the sidecar steps this battle (Update), so the HUD follows its cockpit (B162)
DWORD* HudCache() { return reinterpret_cast<DWORD*>(g_hud + 8); } // cur, prev of side 0, then side 1

void __fastcall HudChangeHook(DWORD index, BYTE* data, int side) {
	const net::HudSwap swap = net::ClassifyHudSwap(g_hud, data, g_hudStepped);
	if (swap == net::HudSwap::Adopt) {
		std::copy_n(HudCache(), 4, g_hudBase.begin());
		g_hudShown = {HudCache()[0], HudCache()[2]};
	}
	if (static int logged; logged++ < 64) { // lab: which swaps reach the bars (the swapped cockpit's cache: g_hud may be another)
		const DWORD* cache = reinterpret_cast<const DWORD*>(data + 8);
		Log("hud: change side %d to %lu (cur %lu %lu, shown %lu %lu)%s", side, index, cache[0], cache[2], g_hudShown[0], g_hudShown[1], g_resimulating ? " in a resim" : "");
	}
	if (swap == net::HudSwap::Pass || side < 0 || side > 1) return g_hudChange(index, data, side);
	if (g_resimulating) {
		HudCache()[2 * side + 1] = HudCache()[2 * side];
		HudCache()[2 * side] = index;
		return;
	}
	g_hudChange(index, data, side);
	g_hudShown[side] = index;
}

// The cockpit also rewinds its newest n events itself, n from an input counter and a frame
// count that the sidecar's frame stepping leaves far apart: it undid each swap a frame
// later. Rollback restores the bars itself (HudResync), so the cockpit never rewinds.
using HudCancelSwapsFn = void(__stdcall*)(BYTE* data, int n);
using HudCancelEventsFn = void(__fastcall*)(BYTE* data, void* edx, int n);
HudCancelSwapsFn g_hudCancelSwaps;
HudCancelEventsFn g_hudCancelEvents;
void __stdcall HudCancelSwapsHook(BYTE* data, int) { g_hudCancelSwaps(data, 0); }
void __fastcall HudCancelEventsHook(BYTE* data, void* edx, int) { g_hudCancelEvents(data, edx, 0); }

void HudResync() {
	if (!g_hud) return;
	if (!g_hudDirty) { // the game's own swaps keep the bars and the cache together
		g_hudShown = {HudCache()[0], HudCache()[2]};
		return;
	}
	g_hudDirty = false;
	auto* lock = reinterpret_cast<CRITICAL_SECTION*>(g_hud - 0x44); // the cockpit data starts with it
	for (int side = 0; side < 2; ++side) {
		const DWORD index = HudCache()[2 * side];
		if (index == g_hudShown[side]) continue;
		EnterCriticalSection(lock);
		HudCache()[2 * side] = g_hudShown[side]; // the swap then records it as prev
		g_hudChange(index, g_hud, side);
		reinterpret_cast<void(__thiscall*)(BYTE*, int)>(Rebase(g_build->hudRefresh))(g_hud - 0x44 + 0x100, side);
		LeaveCriticalSection(lock);
		g_hudShown[side] = index;
		static int logged;
		if (logged++ < 32) Log("hud: side %d life bars swapped to %lu after a rollback", side, index);
	}
}

// The check is a gameplay-determinism gate, so by default it ignores state that
// a rollback never has to reproduce for a correct match (proven render/mode-local
// by SFXT_DOUBLE: these are the only fields that differ between two resims):
//  - the fighters' 40 bone matrices (actor +0x1080..+0x1A80): skeleton from the
//    VisualComponent, hair/cloth from an unrestored EmRandom, recomputed per draw;
//  - whole AI actors (CPU decision timers, no AI in a 2-human match);
//  - the Training director (training mode only).
// SFXT_CHECK_ALL=1 compares everything (for RE of the render path).
bool g_checkAll, g_double;
constexpr size_t kBonesBegin = 0x102C, kBonesEnd = 0x1A2C;
constexpr size_t kBoxesBegin = 0x2100, kBoxesEnd = 0x2700;

bool NonGameplay(const void* object) {
	const char* name = ClassName(object);
	return strstr(name, "AI@Battle") || strstr(name, "Training@Battle");
}

// Render state the checksum also skips (see System::GameplayChecksum): bones and
// the VisualComponent-derived box transforms, both netplay-safe.
bool FighterRenderByte(size_t o) {
	return (o >= kBonesBegin && o < kBonesEnd) || (o >= kBoxesBegin && o < kBoxesEnd);
}

// Counts objects whose gameplay state differs and logs where for the first few
// (offsets are into the memento after its vftable).
int Compare(const std::vector<System::ObjectState>& expected, const std::vector<System::ObjectState>& actual) {
	int mismatches = 0;
	for (size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
		if (!g_checkAll && NonGameplay(actual[i].object)) continue;
		const auto& a = expected[i].bytes;
		const auto& b = actual[i].bytes;
		bool fighter = reinterpret_cast<uintptr_t>(*static_cast<void**>(actual[i].object)) == Rebase(g_build->charaActorVftable);
		char diff[1100] = "";
		int bytes = 0;
		for (size_t o = 0; o < a.size() && o < b.size(); ++o) {
			if (a[o] == b[o]) continue;
			if (!g_checkAll && fighter && FighterRenderByte(o)) continue;
			if (++bytes <= 40) sprintf_s(diff + strlen(diff), sizeof(diff) - strlen(diff), " +%zx:%02x>%02x", o, a[o], b[o]);
		}
		if (!bytes && expected[i].object == actual[i].object && a.size() == b.size()) continue;
		++mismatches;
		if (mismatches <= 4) Log("  desync %s @%p size %zu, %d bytes:%s", ClassName(actual[i].object), actual[i].object, a.size(), bytes, diff);
		// Lab: where does a projectile's differing timeline value (memento +0x538, 16.16) live? The actor's Action::Component
		// and the object it holds at +0x414 are searched for the resim's value (they hold it now) and the live one.
		if (mismatches <= 4 && strstr(ClassName(actual[i].object), "?AVActor@Detail@Projectile@Battle") && a.size() > 0x540) {
			void* component[2] = {};
			reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(g_build->actionComponent))(component, actual[i].object);
			const BYTE* action = static_cast<const BYTE*>(component[0]);
			const BYTE* nested = action ? *reinterpret_cast<const BYTE* const*>(action + 0x430) : nullptr;
			Log("  projectile component %p, nested %p (vftable %p, class %s)", action, nested, nested ? *reinterpret_cast<void* const*>(nested) : nullptr,
			    nested ? ClassName(nested) : "-");
			for (int which = 0; which < 2; ++which) {
				DWORD value;
				memcpy(&value, (which ? a : b).data() + 0x538, 4);
				char hits[400] = "";
				auto scan = [&](const char* tag, const BYTE* base, size_t size) {
					for (size_t o = 0; base && o + 4 <= size; o += 4)
						if (*reinterpret_cast<const DWORD*>(base + o) == value && strlen(hits) < 350) sprintf_s(hits + strlen(hits), sizeof(hits) - strlen(hits), " %s+%zx", tag, o);
				};
				scan("comp", action, 0x460);
				scan("nested", nested, 0x200);
				Log("  timeline %s value %08lx found at:%s", which ? "live" : "resim", value, hits);
			}
		}
	}
	if (expected.size() != actual.size()) Log("  object count %zu -> %zu", expected.size(), actual.size());
	return mismatches;
}

// Resimulates the last g_stress frames and reports any object whose state differs.
void StressCheck(System& system, DWORD frame) {
	DWORD from = frame - g_stress + 1;
	if (!system.HasId(from)) {
		Log("frame %lu: id %lu no longer in the rings (round transition?), skipped", frame, from);
		++g_stats.skipped;
		g_introLock = kIntroFrames; // a round is restarting; pause through its intro
		return;
	}
	auto start = std::chrono::steady_clock::now();
	auto expected = system.SaveStates();
	system.RestoreAll(from);
	system.RestoreRng(from);
	RestoreExtra(system, from);
	g_inputCursor = g_inputAtFrame[from];
	g_resimulating = true;
	for (DWORD f = from; f <= frame; ++f) {
		if (f != from) system.RecordAll(f);
		GameUpdate(g_system);
	}
	g_resimulating = false;
	auto actual = system.SaveStates();
	int mismatches = Compare(expected, actual);

	// SFXT_DOUBLE=1: resim the same span a second time. actual2 vs actual isolates
	// the cause: differ => resim is nondeterministic (state read but not restored,
	// e.g. RNG); identical but != expected => resim is deterministic yet the forward
	// path kept state a restore does not, so only the first pass through diverges.
	if (g_double) {
		system.RestoreAll(from);
		system.RestoreRng(from);
		g_inputCursor = g_inputAtFrame[from];
		g_resimulating = true;
		for (DWORD f = from; f <= frame; ++f) {
			if (f != from) system.RecordAll(f);
			GameUpdate(g_system);
		}
		g_resimulating = false;
		auto actual2 = system.SaveStates();
		Log("frame %lu: resim-vs-resim %d, resim-vs-forward %d", frame, Compare(actual, actual2), mismatches);
	}
	g_stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	++g_stats.checks;
	g_stats.lastFrame = frame;
	g_stats.objects = actual.size();
	g_stats.mismatches = mismatches;
	if (mismatches && !g_stats.failed++) g_stats.firstDesync = frame;
	Log("frame %lu: rollback %d, %zu objects, %d mismatched, %zu pad reads", frame, g_stress, actual.size(), mismatches,
	    g_inputCursor - g_inputAtFrame[from]);
}

// SFXT_WATCH=1: hardware write breakpoints on the first fighter's fields that
// desync after a rollback (memento +0x10f0.. = actor +0x1140..), on every thread;
// each new writing instruction is logged once.
constexpr size_t kWatched[] = {0x1140, 0x1148, 0x1150, 0x1160};
bool g_watch;
std::set<DWORD> g_writers;
// Lab tracing: every write to the watched addresses as {slot, next instruction, new value}.
bool g_tracing;
DWORD g_watchAddr[4];
struct TraceWrite { DWORD slot, eip, value, origin, world, originPtr; DWORD callers[4], en[4]; }; // origin/world: the y operands when the writer is actor+0x60 = world - origin
std::vector<TraceWrite> g_trace;
// SFXT_LAB_WATCH_RNG: the lab watches the two battle-global EmRandom seeds instead (slot 0 and 1), and records for
// each write on the sim thread its next instruction, the new value and the first three code addresses on the stack
// (callers[0..2]); a write from another thread is counted with its next instruction and thread (g_offThread). Only the
// threads alive when the battle's watch was set are watched (WatchAddresses sets each one's debug registers).
bool g_watchRng;
DWORD g_labThread;
volatile LONG g_offThreadWrites, g_offThreadTracing;
DWORD g_offThreadEip[64], g_offThreadId[64];


// Lab (SFXT_PROJLOG=1): every advance of a projectile's timer block, live and resim. The advance is the base actor's
// timer step (Steam sub_88CF90, Community 0x887DB0: eax = actor, step on the stack, ret 4; net/ActorTimers.hxx), which
// the projectile's update calls once per update. It holds no calls or addresses, so it is found by its bytes in the
// exe's code, and is logged with the actor's position (+0x60), elapsed (+0x70) and toggle (+0x88) before the step.
void* g_advOrig;
void* g_projVftable;
DWORD g_projFrame;
bool g_projMispredict;
int g_projLines;
void __cdecl AdvanceLog(const BYTE* actor, int step) {
	if (*reinterpret_cast<void* const*>(actor) != g_projVftable || g_projLines >= 30000) return;
	++g_projLines;
	// The action engine's Impl (Engine at the component +0x430, Impl at the Engine +4; net/ActorTimers.hxx): its memento
	// records +0x18..+0x60 only, so hash that part and the unrecorded +0x60..+0xC4 apart.
	DWORD recorded = 2166136261u, tail = 2166136261u;
	const BYTE* impl = nullptr;
	if (void* component[2] = {}; g_build->actionComponent) {
		reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(g_build->actionComponent))(component, const_cast<BYTE*>(actor));
		if (const BYTE* c = static_cast<const BYTE*>(component[0]))
			if (const BYTE* engine = *reinterpret_cast<const BYTE* const*>(c + 0x430)) impl = *reinterpret_cast<const BYTE* const*>(engine + 4);
	}
	for (size_t o = 0x18; impl && o < 0xC4; o += 4) (o < 0x60 ? recorded : tail) = ((o < 0x60 ? recorded : tail) ^ *reinterpret_cast<const DWORD*>(impl + o)) * 16777619u;
	// Hashes of the regions a projectile's update could read: the actor, its component, the engine, the state object
	// behind actor +0x110 and the Time state, to find the first one that differs before a diverging update.
	auto fnv = [](const BYTE* p, size_t n, size_t skip0 = 0, size_t skipN = 0) {
		DWORD h = 2166136261u;
		for (size_t o = 0; p && o + 4 <= n; o += 4) h = (h ^ (o >= skip0 && o < skip0 + skipN ? 0 : *reinterpret_cast<const DWORD*>(p + o))) * 16777619u;
		return h;
	};
	const BYTE* comp = nullptr;
	const BYTE* engineObj = nullptr;
	if (void* component[2] = {}; g_build->actionComponent) {
		reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(g_build->actionComponent))(component, const_cast<BYTE*>(actor));
		comp = static_cast<const BYTE*>(component[0]);
		if (comp) engineObj = *reinterpret_cast<const BYTE* const*>(comp + 0x430);
	}
	const BYTE* state = *reinterpret_cast<const BYTE* const*>(actor + 0x110);
	// The projectile's state object (actor +0x110 -> +8): Born, Alive, Suspend or Dead (Dead stops the engine step, Steam sub_B54210).
	const BYTE* stateHolder = *reinterpret_cast<const BYTE* const*>(actor + 0x110);
	const BYTE* stateObj = stateHolder ? *reinterpret_cast<const BYTE* const*>(stateHolder + 8) : nullptr;
	const char* stateName = stateObj ? ClassName(stateObj) : "none";
	if (const char* at = strstr(stateName, "?AV")) stateName = at + 3;
	char stateShort[16] = "";
	strncpy_s(stateShort, stateName, 12);
	char scales[200];
	sprintf_s(scales, "actor %08lx comp %08lx eng %08lx impl %08lx state %08lx time %08lx st %s", fnv(actor, 0x130), fnv(comp, 0x460), fnv(engineObj, 0x40), fnv(impl, 0xC4), fnv(state, 0x40),
	          fnv(g_timeState, 0x520), stateShort);
	Log("pu: f=%lu %c obj=%p step %d ela %lu/%lu exp %lu tog %lu x %g impl %p rec %08lx tail %08lx t30 %08lx sc %s", g_projFrame, g_projMispredict ? 'M' : g_resimulating ? 'R' : 'L', actor, step,
	    *reinterpret_cast<const DWORD*>(actor + 0x70), *reinterpret_cast<const DWORD*>(actor + 0x74), *reinterpret_cast<const DWORD*>(actor + 0x78),
	    *reinterpret_cast<const DWORD*>(actor + 0x88), *reinterpret_cast<const float*>(actor + 0x60), impl, recorded, tail, impl ? *reinterpret_cast<const DWORD*>(impl + 0x30) : 0, scales);
}
__declspec(naked) void AdvanceHook() {
	__asm {
		pushad
		mov ecx, [esp + 36] // the step: 32 bytes of registers, then the return address
		push ecx
		push eax
		call AdvanceLog
		add esp, 8
		popad
		jmp g_advOrig
	}
}

// Lab: the projectile's ActionComponent update (vtable slot 7, Steam sub_B54210 calls it with the step dt), logged with
// the timeline (Impl +0x30) before and after.
using CompUpdateFn = void*(__thiscall*)(void*, int);
CompUpdateFn g_compUpdate;
void* g_projCompVftable;
void* __fastcall CompUpdateHook(void* self, void*, int dt) {
	if (*reinterpret_cast<void**>(self) != g_projCompVftable || g_projLines >= 30000) return g_compUpdate(self, dt);
	auto timeline = [self]() -> DWORD {
		const BYTE* engine = *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(self) + 0x430);
		const BYTE* impl = engine ? *reinterpret_cast<const BYTE* const*>(engine + 4) : nullptr;
		return impl ? *reinterpret_cast<const DWORD*>(impl + 0x30) : 0;
	};
	const DWORD before = timeline();
	void* result = g_compUpdate(self, dt);
	++g_projLines;
	Log("cu: f=%lu %c comp=%p dt %d t30 %08lx>%08lx", g_projFrame, g_projMispredict ? 'M' : g_resimulating ? 'R' : 'L', self, dt, before, timeline());
	return result;
}

void InstallProjLog(System& system) {
	static bool done;
	if (done || !getenv("SFXT_PROJLOG")) return;
	system.ForEachObject([&](void* object) {
		if (done || !strstr(ClassName(object), "?AVActor@Detail@Projectile@Battle")) return;
		done = true;
		g_projVftable = *reinterpret_cast<void**>(object);
		static const BYTE kAdvance[] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08, 0x85, 0xF6, 0x7E, 0x6C, 0x01, 0x70, 0x70, 0x8B, 0x50, 0x70, 0x8B, 0x48, 0x74,
		                                0x57, 0xBF, 0x01, 0x00, 0x00, 0x00, 0x3B, 0xD1, 0x7C, 0x08, 0x89, 0x48, 0x70, 0x89, 0x78, 0x78, 0xEB, 0x0B, 0x85, 0xD2};
		const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
		const auto* section = IMAGE_FIRST_SECTION(nt);
		void* found = nullptr;
		for (WORD i = 0; i < nt->FileHeader.NumberOfSections && !found; ++i) {
			if (!(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
			const BYTE* begin = image + section[i].VirtualAddress;
			const size_t size = section[i].Misc.VirtualSize;
			for (size_t o = 0; o + sizeof(kAdvance) <= size; ++o) {
				if (begin[o] == kAdvance[0] && !memcmp(begin + o, kAdvance, sizeof(kAdvance))) { found = const_cast<BYTE*>(begin + o); break; }
			}
		}
		if (!found) { Log("lab: projectile timer step not found"); return; }
		g_advOrig = found;
		DetourTransactionBegin();
		DetourUpdateThread(GetCurrentThread());
		const LONG attached = DetourAttach(&g_advOrig, reinterpret_cast<void*>(&AdvanceHook));
		const LONG committed = DetourTransactionCommit();
		Log("lab: projectile timer step at %p hooked (attach %ld, commit %ld)", found, attached, committed);
		void* component[2] = {};
		reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(g_build->actionComponent))(component, object);
		if (component[0]) {
			g_projCompVftable = *static_cast<void**>(component[0]);
			g_compUpdate = reinterpret_cast<CompUpdateFn>(static_cast<void**>(g_projCompVftable)[7]);
			DetourTransactionBegin();
			DetourUpdateThread(GetCurrentThread());
			const LONG a2 = DetourAttach(reinterpret_cast<void**>(&g_compUpdate), reinterpret_cast<void*>(&CompUpdateHook));
			const LONG c2 = DetourTransactionCommit();
			Log("lab: projectile component update %p hooked (attach %ld, commit %ld)", reinterpret_cast<void*>(g_compUpdate), a2, c2);
		}
	});
}

LONG CALLBACK WatchHandler(EXCEPTION_POINTERS* e) {
	CONTEXT& c = *e->ContextRecord;
	if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(c.Dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
	DWORD hit = c.Dr6 & 0xF;
	c.Dr6 = 0;
	// Data breakpoints trap after the write: Eip is the next instruction.
	DWORD next = c.Eip - static_cast<DWORD>(Rebase(0x400000)) + 0x400000;
	if (g_watchRng) {
		if (GetCurrentThreadId() != g_labThread) {
			const LONG n = InterlockedIncrement(&g_offThreadWrites) - 1;
			if (g_tracing) InterlockedIncrement(&g_offThreadTracing);
			if (n < 64) g_offThreadEip[n] = next, g_offThreadId[n] = GetCurrentThreadId();
			return EXCEPTION_CONTINUE_EXECUTION;
		}
		if (!g_tracing || g_trace.size() >= 4096) return EXCEPTION_CONTINUE_EXECUTION;
		TraceWrite w{};
		w.slot = hit & 1 ? 0 : 1;
		w.eip = next;
		w.value = *reinterpret_cast<DWORD*>(g_watchAddr[w.slot]);
		static const std::pair<DWORD, DWORD> text = [] {
			auto* base = reinterpret_cast<BYTE*>(GetModuleHandleA(nullptr));
			auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
			auto* sec = IMAGE_FIRST_SECTION(nt);
			for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
				if (!memcmp(sec[i].Name, ".text", 6))
					return std::pair<DWORD, DWORD>{reinterpret_cast<DWORD>(base) + sec[i].VirtualAddress,
					                               reinterpret_cast<DWORD>(base) + sec[i].VirtualAddress + sec[i].Misc.VirtualSize};
			return std::pair<DWORD, DWORD>{};
		}();
		const DWORD textBegin = text.first, textEnd = text.second;
		const DWORD* stack = reinterpret_cast<const DWORD*>(c.Esp);
		for (int k = 0, n = 0; k < 48 && n < 3; ++k)
			if (stack[k] >= textBegin && stack[k] < textEnd) w.callers[n++] = stack[k] - static_cast<DWORD>(Rebase(0x400000)) + 0x400000;
		g_trace.push_back(w);
		return EXCEPTION_CONTINUE_EXECUTION;
	}
	if (g_tracing) {
		for (DWORD i = 0; i < 4; ++i)
			if (hit & (1 << i) && g_trace.size() < 4096 && !(i && g_watchAddr[i] == g_watchAddr[0]))
				g_trace.push_back({i, next, *reinterpret_cast<DWORD*>(g_watchAddr[i]), *reinterpret_cast<DWORD*>(c.Ebp - 0x4C),
				                   c.FloatSave.ControlWord & 0xFFFF, c.FloatSave.StatusWord & 0xFFFF});
				for (int k = 0; k < 4 && false; ++k) {
					BYTE** list = *reinterpret_cast<BYTE***>(g_watchAddr[0] - 0x94 + 0x78);
					BYTE** end = *reinterpret_cast<BYTE***>(g_watchAddr[0] - 0x94 + 0x7C);
					auto* actor = list && list + 2 * k < end ? list[2 * k] : nullptr;
					g_trace.back().callers[k] = actor ? *reinterpret_cast<DWORD*>(actor + 0xD14) : 0xDEAD;
					g_trace.back().en[k] = *reinterpret_cast<DWORD*>(c.Ebp - 0x24 + 4 * k);
				}
		return EXCEPTION_CONTINUE_EXECUTION;
	}
	if (g_writers.size() < 64 && g_writers.insert(next).second) {
		Log("watch: write to slot %lu, next instruction %08lx, thread %lu", hit, next, GetCurrentThreadId());
	}
	return EXCEPTION_CONTINUE_EXECUTION;
}

void WatchAddresses(const DWORD (&addresses)[4]) {
	CONTEXT c{};
	c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
	DWORD* dr[] = {&c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3};
	for (int i = 0; i < 4; ++i) {
		*dr[i] = g_watchAddr[i] = addresses[i];
		c.Dr7 |= (1 << (i * 2)) | (0xD << (16 + i * 4)); // local enable, write, 4 bytes
	}
	static const bool handled = AddVectoredExceptionHandler(1, WatchHandler) != nullptr; // once per process
	(void)handled;
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
	THREADENTRY32 te{sizeof(te)};
	for (BOOL ok = Thread32First(snapshot, &te); ok; ok = Thread32Next(snapshot, &te)) {
		if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
		// A thread cannot reliably set its own debug registers: do it from a helper.
		std::thread([&c, id = te.th32ThreadID] {
			HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_SET_CONTEXT, FALSE, id);
			if (!thread) return;
			SuspendThread(thread);
			SetThreadContext(thread, &c);
			ResumeThread(thread);
			CloseHandle(thread);
		}).join();
	}
	CloseHandle(snapshot);
}

void Watch(BYTE* actor) {
	DWORD addresses[4];
	for (int i = 0; i < 4; ++i) addresses[i] = reinterpret_cast<DWORD>(actor + kWatched[i]);
	WatchAddresses(addresses);
	Log("watching fighter %p +%zx..+%zx", actor, kWatched[0], kWatched[3]);
}

// SFXT_GGPO=N: drive the battle through a GGPO SyncTest session with an N-frame
// rollback window, in place of the hand-rolled stress loop. GGPO saves every
// frame (RecordAll + a gameplay checksum), rolls back N and resimulates (RestoreAll
// + replayed inputs), and flags any frame whose checksum does not reproduce. Same
// save/load/advance contract as a real netplay session, so this is its scaffold.
GGPOSession* g_ggpo;
GGPOPlayerHandle g_ggpoHandles[2];
int g_ggpoWindow;

// Netplay (p2p over direct UDP): a real two-peer GGPO session started from the menu.
bool g_netMode;
// The current battle is the room's match (not the attract demo or a local fight).
bool g_netBattle;
GGPOPlayerHandle g_netLocalHandle, g_netRemoteHandle;
int g_netDelay; // the local input delay set on the session
char g_remoteIp[32] = "127.0.0.1";
int g_localPort = 7001;
int g_remotePort = 7000;
const char* g_netStatus = "idle";
int g_lastPing;         // the last round trip GGPO measured to this room's peer, in ms (0: none yet)
int g_pings[16], g_pingCount; // round trips to this peer, one a second (Auto's median)
// Time sync, as Ember's (sf4e__PacingController.hxx, continuous mode): the rift, how many
// frames this side runs ahead of the peer, is smoothed every battle frame, and past a
// 0.75-frame dead zone the side ahead lengthens frames by up to 3 ms (FrameLimitHook) until
// it has given the excess back. GGPO's own timesync only speaks up 3 frames out of step,
// so one peer stayed ~2.5 frames ahead for a whole match: at 150 ms it took every rollback
// and the other peer none. Whole held frames (the first fix) showed as hitches.
// Only the side ahead slows (shortening a frame risks the limiter's own lag catch-up), so
// it repays the whole excess: twice Ember's per-side gain.
// On screen (F8, or SFXT_STATS=1 from the start): the last second in one line, to judge a connection by eye. Rendered
// fps with the slowest frame and the frames over 20 ms, rollbacks with the deepest and the frames they replayed, held
// frames, ping and delay. Fed by every simulated frame (NetSimUpdate: live or replayed) and every Present.
struct ScreenStats {
	bool shown = getenv("SFXT_STATS") != nullptr;
	LARGE_INTEGER last{}, since{};
	int frames = 0, late = 0, rollbacks = 0, resims = 0, deepest = 0, run = 0, heldAt = 0, delay = 0;
	double worstMs = 0;
	char line[160] = "stats: waiting for a second of play";
	void Simulated(bool replayed) {
		if (!replayed) { run = 0; return; }
		if (!run) ++rollbacks;
		deepest = (std::max)(deepest, ++run);
		++resims;
	}
	void Presented(int held, int ping) {
		LARGE_INTEGER now, hz;
		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&hz);
		if (last.QuadPart) {
			const double ms = (now.QuadPart - last.QuadPart) * 1000.0 / hz.QuadPart;
			++frames;
			worstMs = (std::max)(worstMs, ms);
			late += ms > 20;
		} else {
			since = now;
		}
		last = now;
		if (now.QuadPart - since.QuadPart < hz.QuadPart) return;
		const double seconds = (now.QuadPart - since.QuadPart) / static_cast<double>(hz.QuadPart);
		sprintf_s(line, "%.0f fps (slowest %.0f ms, %d late) | %d rollbacks (deepest %d, %d frames replayed) | %d held | ping %d ms, delay %d", frames / seconds, worstMs, late, rollbacks,
		          deepest, resims, held - heldAt, ping, delay);
		since = now;
		frames = late = rollbacks = resims = deepest = 0;
		worstMs = 0;
		heldAt = held;
	}
} g_screen;

sf4e::pacing::PacingController g_pacer;
double g_paceShiftMs;   // lengthen the next frame by this much (FrameLimitHook)
double g_paceAppliedMs; // what the hook really lengthened since the last battle frame
bool g_netStalled;      // the last battle frame was held for the peer
// An online battle's fighters step their second GGPO frame together (net/StartGate.hxx): this machine holds it until
// every remote fighter's first input is in and one one-way trip has passed since its own first frame.
net::StartGate g_startGate;
// The opponent is gone: why, for DrawOverlay to close the room (outside GGPO's callbacks).
const char* g_peerLost;
const char* g_peerLostShown; // the same, on the HUD for a while after (g_peerLostAt)
DWORD g_peerLostAt;
// GGPO syncs without a timeout, so a battle whose opponent never loads held forever.
DWORD g_syncWaitSince; // GetTickCount of the first hold for an unsynced peer (0: none)
constexpr DWORD kSyncTimeoutMs = 45000;
bool g_netStepped; // this session has stepped a battle frame
int g_netSession;  // sessions opened so far (state dumps are per session)
bool g_netStepping;     // inside NetplayFrame: the only place a rollback may resimulate
bool g_netSkipResim;    // the current rollback was refused (see GgpoLoad)
int g_netSkipFrames;    // replay frames GgpoLoad jumped over
bool g_netSkipSave;     // the frame being saved was jumped over: keep its old state
int g_netStalls, g_netRefused;
DWORD g_netHeldAt; // GetTickCount of the last held frame
// The HUD's rollback figure, as Ember's: the deepest rollback (replayed frames) of the last second.
// ponytail: one peak, not Ember's burst list: a shallower rollback inside that second shows only once the peak expires.
struct RollbackPeak {
	int burst, peak;
	DWORD peakAt;
	void Begin() { burst = 0; }
	void Replayed() {
		const DWORD now = GetTickCount();
		if (++burst >= peak || now - peakAt >= 1000) peak = burst, peakAt = now;
	}
	int Recent() const { return GetTickCount() - peakAt < 1000 ? peak : 0; }
} g_rollbackPeak;

// Portable Iroh bridge (sfxt-bridge.exe next to the sidecar): GGPO talks to the
// bridge on loopback, the bridge tunnels it over QUIC to the peer. Host copies the
// ticket it prints; Join pastes the host's ticket. No VPN, no port forwarding.
HINSTANCE g_selfModule;
HANDLE g_bridgeProc;
HANDLE g_bridgeJob; // kill-on-close job: the bridge exits with the game
bool g_useBridge = true;
constexpr int kBridgePort = 7000; // the loopback port GGPO and the bridge share
// host: the ticket to share; join: the pasted ticket or room code. A native `--local` ticket also lists the host's
// addresses (I5), so it is longer than a node id alone.
char g_ticket[512];
char g_code[16];    // host: the room's short code ("CODE XXXX-XXXX-XXXX"), once the bridge has stored it
std::atomic<bool> g_hasCode;
// Host: why the room has no short code yet (the bridge's CODE-ERROR, I5), "" once it has one. The room screen says it
// under the long ticket; the bridge keeps trying (short::host_code), and its CODE line clears it.
std::atomic<const char*> g_codeNote{""};

// The words for a bridge's "CODE-ERROR <reason>": a host's note under its ticket, or a joiner's status.
const char* CodeErrorText(const std::string& line, bool host) {
	const bool busy = line.find("short_busy") != std::string::npos;
	const bool unavailable = line.find("short_unavailable") != std::string::npos;
	if (host)
		return busy          ? "No room code yet: the code service is busy. Share this ticket; a code replaces it once the service takes one."
		       : unavailable ? "No room code yet: the code service cannot be reached. Share this ticket; a code replaces it once it answers."
		                     : "No room code: share this ticket.";
	// The joiner's words are native::NetFault's (NativeRoom.hxx), which SFxT's screens tell apart by name.
	using native::NetFault;
	return native::NetFaultWords(busy                                                ? NetFault::CodeBusy
	                             : unavailable                                       ? NetFault::CodeUnreachable
	                             : line.find("short_unknown") != std::string::npos ? NetFault::UnknownCode
	                                                                                 : NetFault::NotACode);
}
// The bridge's stdin: room lines to the peer, written by a thread of its own (HITCH), so a bridge that stops reading
// holds no frame. Swapped with atomic_load/atomic_exchange: PeerSend may run on another thread than SpawnBridge.
std::shared_ptr<AsyncWriter> g_bridgeIn;
constexpr size_t kBridgeInMax = 1u << 20;
std::mutex g_peerMutex;
// Room lines from the bridge, "PEER [<id>] " stripped, with who sent them: on a host the guest's id
// (1..3), on a guest 0 (the host). "!joined"/"!left" are the bridge's own: a guest came or went, or
// (from 0) the bridge itself ended. A peer's own lines never start with "!".
std::deque<std::pair<int, std::string>> g_peerLines;
std::atomic<int> g_bridgeGen; // the running bridge's: an ended one's reader queues nothing more
std::atomic<bool> g_bridgeConnected; // the reader thread and the game thread write it, the UI reads it
bool g_bridgeHost; // the running bridge hosts
bool g_bridgeNative; // the running bridge is the native form (it prints its ticket on its own, later)
// The running native bridge printed "LINK ": it took its command line. One that exits before that is too old for it.
std::atomic<bool> g_bridgeLinked;
// The last native host bridge's stderr said bind/address-in-use (10048 / AddrInUse) before it LINKed: a port clash, not
// an old bridge. PumpNativeHostRetry reads it to respawn past a port that a just-left bridge has not freed yet.
std::atomic<bool> g_bridgePortBusy;

// The native form (BUILD_PLAN I5): with Ember's xlive.dll the bridge serves xlive's local link on the port base and
// carries the game's own online flow; GGPO on it comes with SC2. The legacy form tunnels one GGPO pair on 7000.
// Outside the file's own namespace: the room overlay draws the native room by the same test (Sfxt.hxx).
} // namespace
bool NativeRoom() {
	return g_useBridge && NativeOnlineEnabled(getenv("SFXT_NATIVE_ONLINE"), EmberNetClient::Get().Version());
}
namespace {

// Splits what read(buffer, size) returns into lines until it returns 0 or less.
template <class Read> void ReadLines(Read read, void (*onLine)(std::string&)) {
	std::string pending;
	char buffer[512];
	for (int got; (got = read(buffer, static_cast<int>(sizeof buffer))) > 0;) {
		pending.append(buffer, got);
		for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
			std::string line = pending.substr(0, end);
			if (!line.empty() && line.back() == '\r') line.pop_back();
			onLine(line);
		}
	}
}

void QueuePeerLine(int from, std::string line) {
	std::lock_guard<std::mutex> lock(g_peerMutex);
	g_peerLines.emplace_back(from, std::move(line));
}

// The direct link: the host's one guest is 1.
void QueueDirectLine(std::string& line) {
	if (line.empty() || line[0] != '!') QueuePeerLine(g_bridgeHost ? 1 : 0, std::move(line));
}

void ReadPipeLines(HANDLE out, void (*onLine)(std::string&)) {
	ReadLines(
	    [out](char* buffer, int size) {
		    DWORD got = 0;
		    return ReadFile(out, buffer, size, &got, nullptr) ? static_cast<int>(got) : 0;
	    },
	    onLine);
	CloseHandle(out);
}

// The native bridge's stdout, line by line, in <data dir>\bridge.log too (SC2), when SFXT_BRIDGE_LOG is a number other
// than 0: the e2e harness sets it, and its verdict reads the I5 STATS line there in bridge scenarios. Harness-only, so a
// player's build writes nothing. Appended across bridges and runs; I5's format is not touched.
void AppendBridgeLog(const std::string& line) {
	static const bool on = [] {
		const char* value = getenv("SFXT_BRIDGE_LOG");
		return value && atoi(value) != 0;
	}();
	if (!on) return;
	static std::mutex lock;
	static FILE* file;
	std::lock_guard<std::mutex> guard(lock);
	if (!file) {
		const std::wstring path = instance::DataPath(L"bridge.log");
		if (path.empty() || !(file = _wfsopen(path.c_str(), L"a", _SH_DENYNO))) return;
	}
	fprintf(file, "%s\n", line.c_str());
	fflush(file);
}

// Reads the bridge's output until it exits: the peers' room lines and its status. proc (a copy of the bridge's handle,
// closed here) gives its exit code.
void ReadBridge(HANDLE out, int gen, HANDLE proc) {
	static thread_local int mine;
	static thread_local bool native;
	static thread_local bool saidWhy; // it printed CODE-ERROR or JOIN-ERROR: why it ends, if it ends before LINK
	static thread_local bool panicked; // its panic hook's PANIC line (stderr): reported with its dump
	static thread_local bool portBusy; // its stderr said bind/address-in-use (10048 / AddrInUse): a port clash, not an old bridge
	mine = gen;
	native = g_bridgeNative; // SpawnBridge set it before it started this reader
	saidWhy = panicked = portBusy = false;
	ReadPipeLines(out, [](std::string& line) {
		// Before the generation check: a bridge that was told to close prints its STATS line after that.
		if (native) AppendBridgeLog(line);
		// CR: the tail every report carries (not the RTT lines, one a second per member); a PANIC line sends its dump.
		if (line.rfind("RTT ", 0) != 0) reports::BridgeLine(line);
		if (line.rfind("PANIC ", 0) == 0) panicked = true; // logged below as any other line
		if (g_bridgeGen != mine) return;
		const auto id = [&](size_t at) { return atoi(line.c_str() + at); };
		if (line.rfind("PEER ", 0) == 0) {
			line.erase(0, 5);
			int from = 0;
			if (g_bridgeHost) { // "<id> <line>"
				from = atoi(line.c_str());
				const size_t space = line.find(' ');
				line.erase(0, space == std::string::npos ? line.size() : space + 1);
			}
			if (!line.empty() && line[0] != '!') QueuePeerLine(from, std::move(line));
		} else if (line.rfind("JOINED ", 0) == 0 || line.rfind("LEFT ", 0) == 0) {
			Log("bridge: %s", line.c_str());
			QueuePeerLine(id(line.find(' ') + 1), line[0] == 'J' ? "!joined" : "!left");
		} else if (line == "FULL") {
			g_netStatus = "the room is full";
			Log("bridge: the room is full");
		} else if (line.rfind("CODE ", 0) == 0) {
			strncpy_s(g_code, line.c_str() + 5, _TRUNCATE);
			g_hasCode = true;
			g_codeNote = "";
			Log("netplay: code %s", g_code);
		} else if (g_bridgeNative && g_bridgeHost && line.rfind("TICKET ", 0) == 0) {
			// ponytail: the room screen may read g_ticket while this writes it, once per room; a torn read
			// misdraws one frame.
			sscanf_s(line.c_str() + 7, "%511s", g_ticket, static_cast<unsigned>(sizeof(g_ticket)));
			Log("online: room ticket %s", g_ticket);
		} else if (g_bridgeNative && line.rfind("LINK ", 0) == 0) {
			g_bridgeLinked = true;
			Log("bridge: %s", line.c_str());
		} else if (g_bridgeNative && line.rfind("RTT ", 0) == 0) {
			// Once a second per member, not logged: the same round trip reaches BattleNet as the MEMBER rtt, and
			// bridge.log has the lines in e2e runs.
		} else if (g_bridgeNative && line.rfind("SEAT ", 0) == 0) {
			g_bridgeConnected = true; // in the room: the host (or this host's own bridge) gave xlive its seat
			Log("bridge: %s", line.c_str());
		} else if (!line.empty()) {
			if (!g_bridgeNative && line.find("connected") != std::string::npos) g_bridgeConnected = true; // native: SEAT only
			// The Rust bridge's stderr (merged into this pipe, RunBridge's si.hStdError) prints a bind failure as
			// `Error: Os { code: 10048, kind: AddrInUse, ... }` when its port is taken: a port clash, not an old bridge.
			// portBusy is our inference from that line, not saidWhy (which means the bridge printed its own CODE-ERROR reason).
			if (line.find("AddrInUse") != std::string::npos || line.find("10048") != std::string::npos) {
				portBusy = true;
				g_bridgePortBusy = true; // the retry loop reads it; same gen guard as the rest of this branch (g_bridgeGen == mine)
			}
			// I5: a guest's dials all went unanswered (a closed room, an offline host): said, so not reported, and not
			// an old bridge.
			if (!g_bridgeHost && line.rfind("JOIN-ERROR", 0) == 0) {
				saidWhy = true;
				g_netStatus = native::NetFaultWords(native::NetFault::HostUnreachable);
			}
			// Host: share the ticket meanwhile (the bridge tries again; a CODE line follows). Join: the bridge gives up.
			if (line.rfind("CODE-ERROR", 0) == 0) {
				saidWhy = true;
				if (g_bridgeHost) {
					g_codeNote = CodeErrorText(line, true); // its status stays "room open"; CODE clears the note
				} else {
					g_netStatus = CodeErrorText(line, false);
				}
			}
			Log("bridge: %s", line.c_str());
		}
	});
	// CR: how it ended. 0 when it was told to close (StopBridge), a non-zero code after its CODE-ERROR line or its panic
	// is already said; any other end is reported.
	if (proc) {
		DWORD code = 0;
		if (WaitForSingleObject(proc, 3000) == WAIT_OBJECT_0 && GetExitCodeProcess(proc, &code)) {
			if (code) Log("bridge: exited with %lu", code);
			reports::BridgeExited(code, g_bridgeGen != gen || saidWhy || panicked);
		}
		CloseHandle(proc);
	}
	if (g_bridgeGen != gen) return;
	if (g_bridgeNative && !g_bridgeLinked && !saidWhy) {
		if (portBusy) {
			g_netStatus = native::NetFaultWords(native::NetFault::BridgePortBusy);
			Log("online: the bridge could not bind its port (address in use)");
		} else if (g_bridgeHost) {
			g_netStatus = native::NetFaultWords(native::NetFault::OldBridge);
			Log("online: the bridge ended before its LINK line: too old for the native room");
		} else {
			// A guest prints LINK only once it reached its host: ending before it says nothing of the bridge's age.
			g_netStatus = native::NetFaultWords(native::NetFault::BridgeStopped);
			Log("online: the join's bridge ended before its LINK line without a reason (its lines above)");
		}
	}
	// A join whose bridge ended before a seat (an unknown code, a host that did not answer): there is no room, so no
	// lobby to walk to; else the guest's flow waits its full seat budget (LobbyFlow kSeatMs) and reports it.
	if (!g_bridgeHost && !g_bridgeConnected && NativeRoom()) {
		Log("lobby: the join's bridge ended before a seat: nothing to wait for");
		lobby::RoomLeft();
	}
	g_bridgeConnected = false;
	QueuePeerLine(0, "!left"); // the bridge ended: a guest's host is gone, a host's room with it
}

// The public rooms from the last `sfxt-bridge list`, "ROOM " stripped.
std::mutex g_roomListMutex;
std::vector<std::string> g_roomList;
std::atomic<bool> g_listing;

void ReadRoomList(HANDLE out) {
	static std::vector<std::string> found;
	found.clear();
	ReadPipeLines(out, [](std::string& line) {
		if (line.rfind("ROOM ", 0) == 0) found.push_back(line.substr(5));
		else if (line != "END") Log("rooms: %s", line.c_str());
	});
	std::lock_guard<std::mutex> lock(g_roomListMutex);
	g_roomList = found;
	g_listing = false;
}

// Direct IP (no bridge: SFXT_TRANSPORT=direct or the F9 checkbox off): room lines
// over TCP and GGPO over UDP, both on port 7000. The host's ticket is its LAN
// address; pasting an IPv4 address as the ticket joins directly. The host starts
// GGPO only once the joiner has connected, because GGPO needs the peer's address.
constexpr int kDirectPort = 7000;
SOCKET g_peerSocket = INVALID_SOCKET;
std::string g_unsent; // room lines written before the TCP link is up
std::atomic<bool> g_directAccepted;

// Not in DllMain: WSAStartup may load DLLs, which the loader lock forbids there.
void Winsock() {
	static WSADATA wsa;
	static int once = WSAStartup(MAKEWORD(2, 2), &wsa);
	(void)once;
}

void ReadSocket(SOCKET s) {
	{
		std::lock_guard<std::mutex> lock(g_peerMutex);
		g_peerSocket = s;
		send(s, g_unsent.data(), static_cast<int>(g_unsent.size()), 0);
		g_unsent.clear();
	}
	g_bridgeConnected = true;
	Log("direct: room link up with %s", g_remoteIp);
	if (g_bridgeHost) QueuePeerLine(1, "!joined");
	ReadLines([s](char* buffer, int size) { return recv(s, buffer, size, 0); }, QueueDirectLine);
	g_bridgeConnected = false;
	QueuePeerLine(g_bridgeHost ? 1 : 0, "!left");
	Log("direct: room link closed");
}

void ListenDirect() {
	SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(kDirectPort);
	if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr) || listen(listener, 1)) {
		Log("direct: cannot listen on TCP %d (error %d)", kDirectPort, WSAGetLastError());
		closesocket(listener);
		return;
	}
	sockaddr_in peer{};
	int size = sizeof peer;
	SOCKET s = accept(listener, reinterpret_cast<sockaddr*>(&peer), &size);
	closesocket(listener);
	if (s == INVALID_SOCKET) return;
	inet_ntop(AF_INET, &peer.sin_addr, g_remoteIp, sizeof g_remoteIp);
	g_directAccepted = true; // the overlay thread starts GGPO with this address
	ReadSocket(s);
}

// The host may open its room after the joiner pasted the address: retry for a minute.
void ConnectDirect() {
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(kDirectPort);
	inet_pton(AF_INET, g_remoteIp, &addr.sin_addr);
	for (int attempt = 0; attempt < 60; ++attempt, Sleep(1000)) {
		SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (!connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return ReadSocket(s);
		closesocket(s);
	}
	Log("direct: no room at %s:%d", g_remoteIp, kDirectPort);
}

// This PC's LAN address: the one a UDP socket "connected" outward would use (sends nothing).
void LocalAddress(char* out, size_t size) {
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(53);
	inet_pton(AF_INET, "8.8.8.8", &addr.sin_addr);
	int len = sizeof addr;
	if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) || getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len))
		strcpy_s(out, size, "127.0.0.1");
	else inet_ntop(AF_INET, &addr.sin_addr, out, size);
	closesocket(s);
}

// Starts sfxt-bridge.exe with `args`, hidden, in the kill-on-close job; its output
// (stdout and stderr) on `out`, its stdin on `in`. Returns the process, or null.
HANDLE RunBridge(const wchar_t* args, HANDLE& out, HANDLE& in) {
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(g_selfModule, exe, MAX_PATH);
	if (wchar_t* slash = wcsrchr(exe, L'\\')) slash[1] = 0;
	wcscat_s(exe, L"sfxt-bridge.exe");
	// The native form carries SFXT_BRIDGE_ARGS and an impairment config: no fixed-size buffer.
	std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + args;

	SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
	HANDLE readPipe = nullptr, writePipe = nullptr, inRead = nullptr, inWrite = nullptr;
	CreatePipe(&readPipe, &writePipe, &sa, 0);
	SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
	CreatePipe(&inRead, &inWrite, &sa, 0);
	SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
	STARTUPINFOW si{sizeof(si)};
	si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	si.hStdInput = inRead;
	si.hStdOutput = writePipe;
	si.hStdError = writePipe;
	PROCESS_INFORMATION pi{};
	const bool started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
	CloseHandle(writePipe);
	CloseHandle(inRead);
	if (!started) {
		CloseHandle(readPipe);
		CloseHandle(inWrite);
		return nullptr;
	}
	CloseHandle(pi.hThread);
	if (!g_bridgeJob) {
		g_bridgeJob = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
		limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(g_bridgeJob, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
	}
	AssignProcessToJobObject(g_bridgeJob, pi.hProcess);
	out = readPipe;
	in = inWrite;
	return pi.hProcess;
}

// Launch the bridge. The legacy form's host prints "TICKET <id>" first, read back here; the native form prints
// "LINK <L>" first and its ticket once the endpoint is up, which ReadBridge takes.
bool SpawnBridge(bool host) {
	const bool native = NativeRoom();
	const std::wstring args = native ? instance::Wide(instance::BridgeArgs(host, g_ticket))
	                          : host ? L"host " + std::to_wstring(kBridgePort)
	                                 : L"join \"" + instance::Wide(g_ticket) + L"\" " + std::to_wstring(kBridgePort);
	if (native) Log("online: bridge %s", instance::Utf8(args).c_str());
	HANDLE readPipe = nullptr, inWrite = nullptr;
	g_bridgeProc = RunBridge(args.c_str(), readPipe, inWrite);
	if (!g_bridgeProc) {
		g_netStatus = native::NetFaultWords(native::NetFault::NoBridge);
		return false;
	}
	std::shared_ptr<AsyncWriter> in = AsyncWriter::ForHandle(inWrite, kBridgeInMax);
	if (!in) CloseHandle(inWrite);
	if (const std::shared_ptr<AsyncWriter> old = std::atomic_exchange(&g_bridgeIn, std::move(in))) old->Close();
	g_bridgeConnected = g_hasCode = g_bridgeLinked = false;
	g_bridgePortBusy = false; // this bridge's reader sets it only if its stderr says AddrInUse
	g_codeNote = "";
	g_bridgeHost = host;
	g_bridgeNative = native;
	const int gen = ++g_bridgeGen;
	{
		std::lock_guard<std::mutex> lock(g_peerMutex);
		g_peerLines.clear();
	}
	if (host && !native) {
		char line[256];
		DWORD got = 0;
		if (ReadFile(readPipe, line, sizeof(line) - 1, &got, nullptr) && got) {
			line[got] = 0;
			if (char* t = strstr(line, "TICKET ")) {
				sscanf_s(t + 7, "%127s", g_ticket, static_cast<unsigned>(sizeof(g_ticket)));
			}
		}
	}
	HANDLE proc = nullptr; // the reader's own copy: StopBridge closes g_bridgeProc's
	DuplicateHandle(GetCurrentProcess(), g_bridgeProc, GetCurrentProcess(), &proc, 0, FALSE, DUPLICATE_SAME_ACCESS);
	std::thread(ReadBridge, readPipe, gen, proc).detach();
	return true;
}

// Closing its stdin ends the bridge, which first takes a public room off the list; it
// gets two seconds for that.
void StopBridge() {
	if (!g_bridgeProc) return;
	// Closed once the lines queued before it are written: a !private said just before still reaches the bridge.
	if (const std::shared_ptr<AsyncWriter> in = std::atomic_exchange(&g_bridgeIn, std::shared_ptr<AsyncWriter>())) in->Close();
	std::thread([proc = g_bridgeProc] {
		if (WaitForSingleObject(proc, 2000) != WAIT_OBJECT_0) TerminateProcess(proc, 0);
		CloseHandle(proc);
	}).detach();
	g_bridgeProc = nullptr;
	g_hasCode = false;
	g_codeNote = "";
	++g_bridgeGen; // its reader's last lines are for no room
}

// Native host-create, event-driven off the detached ReadBridge thread's signals, so it never blocks the render thread.
//
// The primary fix for an unusable default base is now the startup probe (the off-lock thread in DllMain, which picks a
// bindable B before xlive and the first SpawnBridge): this retry is the second line of defence, for a transient clash
// from a just-left bridge.
//
// A host whose bridge binds the port base B (17000): a create right after a leave can lose the bind because StopBridge
// returns before the OS frees the old bridge's socket. SpawnBridge returns as soon as CreateProcessW succeeds (it does
// not wait for the native bridge's LINK line), so the AddrInUse is discovered later, on the detached ReadBridge thread,
// which sets g_bridgeLinked (success) or g_bridgePortBusy (the port clash). We watch those two flags across render-thread
// frames (PumpNativeHostRetry, below) instead of spin-waiting for them inside the create call: a slow or failed LINK
// otherwise stalls Present for seconds. Only the native host hits this race; join and legacy never take this path.
//
// All bridge-process mutation here (SpawnBridge, StopBridge, g_bridgeGen) stays on the render thread -- the create
// (StartNativeRoom <- Do, under RoomLink g_lock) and the pump (PumpEmberNet) both run from the overlay's Present pass --
// so g_bridgeProc needs no cross-thread serialisation on this path; the only writer from another thread is ReadBridge,
// which touches the atomics (g_bridgeLinked/g_bridgePortBusy/g_bridgeGen), never g_bridgeProc.
struct NativeHostRetry {
	bool active = false;   // a host-create is waiting for its bridge to LINK or to clash
	int attempt = 0;       // 0..2: how many respawns are left before we give up
	DWORD deadline = 0;    // GetTickCount() by which this spawn must LINK, else we let ReadBridge report it
	DWORD backoffAt = 0;   // when non-zero, the tick at which the next respawn may start (OS port-release backoff)
} g_nativeHostRetry;
// How long one spawn gets to LINK before we stop waiting on a clash: past the bridge's own wait for a busy link port
// (link.rs BIND_WAIT, 3 s, B165), so a port still busy after it is respawned here rather than taken as open.
constexpr DWORD kNativeHostLinkMs = 4500;
constexpr DWORD kNativeHostBackoffMs = 250; // let the OS free the port base between respawns

// Begin (or restart) the host-create for the current frame's spawn: SpawnBridge already ran. Arms the wait window.
void ArmNativeHostWait() {
	g_nativeHostRetry.deadline = GetTickCount() + kNativeHostLinkMs;
	g_nativeHostRetry.backoffAt = 0;
}

// Called once the host's room is up (LINK seen, or the spawn held without a port clash): the same success the blocking
// loop used to return true for. StartNativeRoom passed this as a closure so it can arm the lobby walk (FLOW).
std::function<void()> g_nativeHostOnOpen;

void FinishNativeHostOpen() {
	g_nativeHostRetry.active = false;
	std::function<void()> onOpen;
	g_nativeHostOnOpen.swap(onOpen);
	if (onOpen) onOpen();
}

// One render-thread turn of the host-create retry. No-op unless a create is in flight. Mirrors the old loop's three
// exits: LINK -> open; deadline passed with no clash -> open (let ReadBridge report whatever it is); clash -> respawn up
// to three times, then the truthful BridgePortBusy status.
void PumpNativeHostRetry() {
	if (!g_nativeHostRetry.active) return;
	if (g_bridgeLinked) { FinishNativeHostOpen(); return; } // up: the common path
	const DWORD now = GetTickCount();
	if (g_nativeHostRetry.backoffAt) { // between respawns: wait out the OS port-release backoff, then respawn
		if (now - g_nativeHostRetry.backoffAt < kNativeHostBackoffMs) return; // unsigned diff: correct across a tick wrap
		if (!SpawnBridge(true)) { g_nativeHostRetry.active = false; g_nativeHostOnOpen = nullptr; return; } // SpawnBridge set the status
		ArmNativeHostWait();
		return;
	}
	if (!g_bridgePortBusy) {
		// LINK not seen yet. Keep waiting until the deadline, then treat it as open and let ReadBridge report whatever it is.
		if (static_cast<long>(now - g_nativeHostRetry.deadline) < 0) return;
		FinishNativeHostOpen();
		return;
	}
	// Port clash: tear the failed bridge down and respawn, bounded.
	if (g_nativeHostRetry.attempt + 1 >= 3) {
		g_netStatus = native::NetFaultWords(native::NetFault::BridgePortBusy);
		Log("online: bridge port still busy after 3 tries");
		g_nativeHostRetry.active = false;
		g_nativeHostOnOpen = nullptr;
		return;
	}
	Log("online: bridge port busy, retry %d of 3 after releasing", g_nativeHostRetry.attempt + 1);
	++g_nativeHostRetry.attempt;
	StopBridge();                          // tear the failed one down before the next bind
	g_nativeHostRetry.backoffAt = GetTickCount(); // the next PumpNativeHostRetry respawns after the backoff
}

struct GgpoCounts { int saves, loads, resims; } g_ggpoCounts;

// GGPO on the game's online battle (BUILD_PLAN SC2). With Ember's xlive loaded, the I9 override (OnlineBattle.cxx;
// always on, no switch) switches every online battle's own input exchange off, and the battle runs on a GGPO session of
// its fighting machines: planned over the room's lines (I8, BattleNet), laid out on the I4 ports (SessionLayout) and
// opened by NetSession. Save, load, advance, the sim, the sums and the pacer are the legacy pair's, generalised to N
// machines; the legacy forced room's pair (g_netLocalHandle/g_netRemoteHandle on 7000/7001) is not used then.
// Rollback only (PIVOT_SF4_STYLE.md): a battle whose session cannot open (no seat, an invalid plan, a fighting member
// without rollback, no layout, GGPO refused), or that another member cancelled, never runs on the game's own netcode or
// on local input: it is cancelled (CancelOnlineBattle: `bcancel` to every member, the HUD's notice, a log line) and the
// game ends it as a no contest, back to the lobby (online::EndBattleNoContest).
net::BattleNet g_battleNet; // kept across battles: a faster peer's bslots may come before this machine's battle starts
struct OnlineNet {
	bool active = false; // an online battle's netplay, from its first update until its System is gone
	int number = 0;      // the battle's I10 counter
	int selfSeat = -1, portBase = 0;
	bool failed = false; // no GGPO for it any more: cancelled (below), or a fighter was lost (local now)
	bool cancelled = false; // its session cannot open (CancelOnlineBattle): it ends as a no contest, on zero input
	bool endWritten = false; // EndBattleNoContest has run for it (once)
	NetSession session;
	net::WorstRiftTracker rift;
	int spectatorFrame = 0;     // a spectator's frames played (GGPO saves no state there)
	GgpoCounts countsAtStart{}; // the battle's share of the counters, for its summary
	int stallsAtStart = 0, refusedAtStart = 0, deepest = 0;
	// The battle-update gap log (OnlineNetUpdate): the last update's tick and the lines logged, per battle (Reset).
	struct UpdateGap {
		static constexpr int kMaxLogged = 16;
		DWORD updatedAt = 0; // 0: no update yet
		int logged = 0;
	} updateGap;
	int bridgePingMs = -1; // the worst median round trip the bridge measured to a fighter at the session's open (-1 none)

	bool Open() const { return active && session.IsOpen(); }
	// Stopped at the battle's result (net::BattleTeardown, Finished or Closed): the battle is simulated no more, the outro
	// runs locally, and the session keeps GGPO's frames going on zero input until every other member has passed the result
	// too, then closes. The teardown is reset with the battle (BattleNet's Begin and End), so this needs no reset of its own.
	bool Finished() const { return g_battleNet.Teardown().Finished(); }
	void Reset() {
		session.Close();
		active = failed = cancelled = endWritten = false;
		number = spectatorFrame = stallsAtStart = refusedAtStart = deepest = 0;
		bridgePingMs = -1;
		selfSeat = -1;
		portBase = 0;
		rift.Reset();
		countsAtStart = {};
		updateGap = {};
	}
} g_online;

} // namespace

bool SoundNetplayOpen() { return g_online.Open() || (g_netMode && g_ggpo && g_netBattle); }

namespace {
int g_onlineEnded; // the newest online battle whose netplay ended: it does not begin again (a room left mid-battle)
// The newest cancelled battle's notice for the HUD (net::CancelNotice), shown for a while after g_cancelAt.
const char* g_cancelShown;
DWORD g_cancelAt;

// The checksum of the newest saved frame (the F9 menu).
int g_netLastFrame;
unsigned g_netLastChecksum;

// Desync check, live. Every kSumEvery-th frame's gameplay state is kept as last saved (a resim
// saves it again). Once no rollback can reach it (kFinalLag frames on; GGPO predicts at most 8)
// its checksum is final: logged and sent to the peer as "sum <battle> <frame> <checksum>", and
// each side compares the other's with its own. At a battle's first mismatch both sides log that
// frame's state and the inputs before it, and send a desync report with the log, so the two
// reports diff byte by byte: same inputs and different state is the sim, different inputs GGPO.
constexpr int kSumEvery = 10, kFinalLag = 12;
struct Checkpoint {
	int frame = -1;
	unsigned sum = 0;
	bool final = false;
	std::vector<System::ObjectState> states;
	DWORD simRng = 0; // the sim stream the sum hashed (WithSimRng): a mismatch with equal states is the stream's
};
std::array<Checkpoint, 8> g_checkpoints;
// The inputs each frame simulated with, as last simulated (a resim overwrites a predicted one).
std::array<std::pair<int, Pads>, 128> g_framePads;
int g_netBattleNo;  // the room's next match (NetSetBattle): the session opened for it takes it
int g_sessionMatch; // the running session's match: its sums, and the match a lost opponent ends
std::map<std::pair<int, int>, unsigned> g_peerSums; // {battle, frame}: theirs, until ours is final
int g_desyncFrame = -1; // this battle's first frame whose checksums differ, -1: none
DWORD g_desyncAt;

void RecordFramePads(int frame, const Pads& pads) { g_framePads[frame % g_framePads.size()] = {frame, pads}; }

// `battle`: the number both peers give the battle. An online battle's is its sum key's (the GGPO host's battle counter,
// the same on every member); this process's own count (g_sessionMatch) also counts battles of rooms played before
// (beta 4: the guest called the host's battle 2 its battle 3, and the two Bugsink reports did not pair).
void Desync(const Checkpoint& mine, unsigned theirs, int battle = g_sessionMatch) {
	if (g_desyncFrame >= 0) return;
	g_desyncFrame = mine.frame;
	g_desyncAt = GetTickCount();
	Log("DESYNC: battle %d frame %d: mine %08x, theirs %08x (sim stream %08lx; %d rollbacks, %d refused, delay %d)", battle, mine.frame,
	    mine.sum, theirs, mine.simRng, g_ggpoCounts.loads, g_netRefused, g_netDelay);
	// The report carries the same lines (CR): each peer's event has its side of the frame, for scripts/desync-diff.ps1.
	char line[160];
	sprintf_s(line, "DESYNC: battle %d frame %d: mine %08x, theirs %08x, sim stream %08lx\n", battle, mine.frame, mine.sum, theirs,
	          mine.simRng);
	std::string block = line;
	for (int f = mine.frame - 90; f < mine.frame; ++f)
		if (const auto& [at, pads] = g_framePads[(f < 0 ? 0 : f) % g_framePads.size()]; f >= 0 && at == f) {
			Log("desync: inputs frame %d: %08lx %08lx", f, pads[0], pads[1]);
			sprintf_s(line, "desync: inputs frame %d: %08lx %08lx\n", f, pads[0], pads[1]);
			block += line;
		}
	// One line per object, in the order the System walks them: "desync: state <class> <hex>".
	size_t logged = 0;
	std::string hex;
	for (const auto& s : mine.states) {
		hex.clear();
		static const char digits[] = "0123456789abcdef";
		for (BYTE b : s.bytes) hex += digits[b >> 4], hex += digits[b & 15];
		if ((logged += hex.size()) > (6u << 20)) { Log("desync: state cut at 6 MB"); break; }
		Log("desync: state %s %s", ClassName(s.object), hex.c_str());
		block.append("desync: state ").append(ClassName(s.object)).append(" ").append(hex).append("\n");
	}
	reports::Desync(battle, mine.frame, std::move(block));   // up to 6 MB: moved, not copied
}

// The online battle's sums (I8): final ones go to every other member as `sum <hostSeat>.<n> <frame> <checksum>`, and
// the first mismatch with any of them is reported once (DesyncSums), with this side's state for that frame if it is
// still kept.
void FinalizeOnlineChecksums(int now) {
	if (now < 0) return;
	for (const std::string& line : g_battleNet.FinalSums(static_cast<uint32_t>(now))) {
		Log("net: final %s (%d rollbacks)", line.c_str(), g_ggpoCounts.loads);
		EmberNetClient::Get().SendLine(-1, line.c_str());
	}
	const std::optional<net::SumMismatch> m = g_battleNet.Sums().TakeMismatch();
	if (!m) return;
	Log("net: desync with seat %d at battle %s frame %u", m->seat, net::FormatSumKey(m->key).c_str(), m->frame);
	for (const Checkpoint& c : g_checkpoints)
		if (c.frame == static_cast<int>(m->frame)) return Desync(c, m->theirs, static_cast<int>(m->key.battle));
	Checkpoint gone; // its state is no longer kept: the line and the report still go out
	gone.frame = static_cast<int>(m->frame);
	gone.sum = m->mine;
	gone.final = true;
	Desync(gone, m->theirs, static_cast<int>(m->key.battle));
}

// Each final checksum, once: log it, send it, compare it with the peer's if that has come.
void FinalizeChecksums(int now) {
	if (g_online.Open()) return FinalizeOnlineChecksums(now);
	for (Checkpoint& c : g_checkpoints) {
		if (c.frame < 0 || c.final || c.frame > now - kFinalLag) continue;
		c.final = true;
		Log("net: final frame %d checksum %08x (%d rollbacks)", c.frame, c.sum, g_ggpoCounts.loads);
		char line[64];
		sprintf_s(line, "sum %d %d %08x", g_sessionMatch, c.frame, c.sum);
		RoomSendOpponent(line);
		if (auto it = g_peerSums.find({g_sessionMatch, c.frame}); it != g_peerSums.end()) {
			if (it->second != c.sum) Desync(c, it->second);
			g_peerSums.erase(it);
		}
	}
}

void ResetChecksums() {
	for (Checkpoint& c : g_checkpoints) c = {};
	g_framePads = {};
	g_desyncFrame = -1;
	for (auto it = g_peerSums.begin(); it != g_peerSums.end();) it = it->first.first < g_sessionMatch ? g_peerSums.erase(it) : std::next(it);
}

// Netplay stats, one log line per 15 s window as Ember's, so a "teleporty" report can be tied to
// rollback depth, held frames or slow frames (a battle frame whose rollback runs past 16.7 ms
// is a hitch).
struct NetWindow {
	DWORD start;
	int loads, resims, stalls, maxDepth, pingMin, pingMax;
	double maxFrameMs;
	bool pinged; // a ping came this window (0 ms is one: a LAN's measured round trip)
	void Ping(int ms) {
		pingMin = pinged ? (std::min)(pingMin, ms) : ms;
		pingMax = pinged ? (std::max)(pingMax, ms) : ms;
		pinged = true;
	}
	void Frame(double ms) {
		maxFrameMs = (std::max)(maxFrameMs, ms);
		if (GetTickCount() - start < 15000) return;
		if (start)
			Log("net: 15 s: ping %d..%d ms, delay %d, %d rollbacks (deepest %d), %d frames replayed, %d held, slowest frame %.1f ms, rift %.2f",
			    pingMin, pingMax, g_netDelay, g_ggpoCounts.loads - loads, maxDepth, g_ggpoCounts.resims - resims, g_netStalls - stalls,
			    maxFrameMs, g_pacer.riftFramesEma);
		*this = {GetTickCount(), g_ggpoCounts.loads, g_ggpoCounts.resims, g_netStalls};
	}
} g_netWindow;
bool g_netFought; // this battle's first FIGHT has come: GGPO steps every frame from here
DWORD g_netRound;  // round count this match (shown in the F9 menu)

// The battle-global RNG seed is also drawn by code that runs per rendered frame
// (HUD), so between two sim frames it advances differently on each peer. The sim
// gets its own stream: swapped into the global for each sim update, saved and
// restored with the GGPO frame, and the outside stream is put back after. Only the
// EmRandom singleton's seed: EmEffect's is drawn by another thread too (System.cxx).
DWORD g_simRng;
std::array<DWORD, 128> g_simRngRing;

// The round runs (FIGHT has started): Director@Match +0x9C bit 16, set from the first
// frame its round clock (+0x94) counts. Mapped from raw dumps against its memento.
bool RoundRunning(System& system) {
	bool running = false;
	system.ForEachObject([&](void* object) {
		if (strstr(ClassName(object), "Director@Match")) running = *reinterpret_cast<DWORD*>(static_cast<BYTE*>(object) + 0x9C) & 0x10000;
	});
	return running;
}

// The battle flow's current scene (Flow::Main::Fight, Finish, ...): the state of the scene machine at System+0x24,
// at +0x20 of it. Null without a machine or a state.
void* FlowScene(void* systemPtr) {
	auto* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(systemPtr) + 0x24);
	return machine ? *reinterpret_cast<void**>(machine + 0x20) : nullptr;
}

// The battle flow is in its Fight scene. After a KO it moves on to Finish, RoundResultDemo,
// OutroDemo, ...: their timers (KO freeze, slow motion) are in no memento, so a
// rollback there cannot reproduce them. Inputs are ignored outside Fight, which makes
// the frames there exact without a rollback.
bool InFight(void* systemPtr) {
	void* s = FlowScene(systemPtr);
	return s && strstr(ClassName(s), "?AVFight@Main@Flow@Battle");
}
std::array<bool, 128> g_inFightRing; // InFight at the start of each GGPO frame

// A KO switches the scene machine from Fight to Finish within the frame, and Finish
// times the KO freeze from then on. A rollback to before the KO switches it back the
// way the machine does (exit the current scene, request "Fight", enter it), so the
// replay reaches the KO in Fight again. The scenes live for the whole battle.
std::array<BYTE, 0x1C> g_fightRequest; // machine +0x74 (requested scene name) while in Fight
// The machine's switch request (+0x38 pending, +0x74 name) at the start of each frame: a
// KO requests Finish a frame before the switch, and a rollback must take that back too.
std::array<std::array<BYTE, 0x1C + 4>, 128> g_requestRing;
void ReturnToFight(void* systemPtr) {
	BYTE* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(systemPtr) + 0x24);
	static const char kFight[] = "Fight";
	if (!machine || InFight(systemPtr) || std::search(g_fightRequest.begin(), g_fightRequest.end(), kFight, kFight + sizeof kFight) == g_fightRequest.end()) return;
	const uintptr_t exitScene = Rebase(g_build->sceneExit);
	__asm {
		push esi
		mov esi, machine
		call exitScene
		pop esi
	}
	std::copy(g_fightRequest.begin(), g_fightRequest.end(), machine + 0x74);
	*reinterpret_cast<DWORD*>(machine + 0x38) = 0; // no switch pending
	reinterpret_cast<void(__thiscall*)(BYTE*)>(Rebase(g_build->sceneEnter))(machine);
	static int logged;
	if (logged++ < 16) Log("rollback across a KO: scene back to Fight (%s)", InFight(systemPtr) ? "ok" : "failed");
}

constexpr unsigned short kSimFpuControl = 0x027F; // x87: 53-bit precision, round to nearest, all masked
constexpr unsigned kSimMxcsr = 0x1F80;            // SSE: round to nearest, all masked, no FTZ/DAZ

void CheckSoundQueues(const char* phase); // the lab's sound queue check, below

int NetSimUpdate(void* systemPtr) {
	g_screen.Simulated(g_resimulating);
	System system(systemPtr);
	// Outside a running round (intro, KO, win pose) the stream is held at one seed, so
	// every round starts from the same value on both peers. Decided from the sim's own
	// state, which a rollback restores, never from a speculative frame.
	// ponytail: every round starts from the same seed; add the round number from
	// Director@Match if rounds must differ.
	if (!RoundRunning(system)) g_simRng = 0x5F3759DF;
	if (!InFight(systemPtr)) g_ggpoPads = {};
	const auto outside = system.PeekGlobalRng();
	system.PokeGlobalRng(g_simRng);
	// The sim does part of its math on x87 (e.g. the fighters' origin, a sum times 1/n),
	// so its precision must be the same on every run and every machine. D3D9 leaves
	// 24-bit, and the sound code switches to 53-bit mid-frame, but only on live frames
	// (a resim plays no sound): same inputs, 1 ULP apart, then a desync. So the sim
	// always runs at the sound code's 53-bit.
	unsigned short outsideCw, simCw = kSimFpuControl;
	__asm fnstcw outsideCw;
	__asm fldcw simCw;
	const unsigned outsideCsr = _mm_getcsr();
	_mm_setcsr(kSimMxcsr);
	int result;
	g_soundFrame = g_netFought ? g_simFrame : ++g_introSoundFrames;
	{
		const SoundFrame sounds(g_sounds); // a simulated frame: its sounds are stubs, synced by the frame driver
		g_sounds.BeginFrame();             // its stubs that reached their end end (and run their voice chain) here
		CheckSoundQueues(g_resimulating ? "the stubs' frame start (resim)" : "the stubs' frame start");
		result = GameUpdate(systemPtr);
		CheckSoundQueues(g_resimulating ? "a resimulated frame" : "a simulated frame");
	}
	_mm_setcsr(outsideCsr);
	__asm fldcw outsideCw;
	g_simRng = system.PeekGlobalRng();
	system.PokeGlobalRng(outside);
	return result;
}

// GGPO's own work, timed for the hitch lines: its poll (the rollbacks it runs inside count as their load, resim and
// save) and its frame step.
void GgpoIdle(GGPOSession* session) {
	const hitch::Timer timer(net::FramePart::GgpoIdle);
	ggpo_idle(session, 0);
}
void GgpoAdvanceFrame(GGPOSession* session) {
	const hitch::Timer timer(net::FramePart::GgpoInput);
	ggpo_advance_frame(session);
}

bool __cdecl GgpoBegin(const char*) { return true; }
// SyncTest only calls log_game_state when a rollback's checksum did not match,
// just before it asserts, so reaching here means a real desync.
bool __cdecl GgpoLogState(char*, unsigned char*, int) {
	Log("ggpo: CHECKSUM MISMATCH (rollback did not reproduce the frame)");
	reports::Problem("desync", "a rollback did not reproduce the frame");
	return true;
}
void __cdecl GgpoFree(void* buffer) { free(buffer); }
// GGPO exits the process on a failed assertion (its ASSERT calls exit(1)), which no crash
// report sees; as Ember does, record it first: the line, the log on disk and the report with a dump here (CR).
void __cdecl GgpoAssert(const char* message) { reports::GgpoAssertion(message); }

// The matches played in the battle's time state as the frame being saved (or, on a spectator, played) has them: the
// online battle's result is decided at the first final frame that counts the match (net::BattleTeardown). The team
// counters are restored with a rollback (ForEachExtra), so a frame saved again after one records its own count. A
// spectator saves no state: its time state is looked up here once.
void RecordResult(int frame) {
	if (!g_online.Open()) return;
	if (!g_timeState) {
		System system(g_system);
		ForEachExtra(system, [](BYTE*, size_t, ExtraKind = ExtraKind::Plain) {});
	}
	TeamResults results;
	if (g_timeState && ReadTeamResults(g_timeState, results))
		g_battleNet.Teardown().Record(static_cast<uint32_t>(frame), static_cast<uint32_t>(results.matchesPlayed[0]));
}

// A gameplay checksum with the sim's random number stream folded in (FNV-1a over its seed), on a build whose
// voices are part of the sim (VoicesInSim: Community). Elsewhere (Steam, the F9 test match path) the voice draws
// still differ per machine, so hashing them would report desyncs.
unsigned WithSimRng(unsigned sum) {
	if (!VoicesInSim()) return sum;
	for (int shift = 0; shift < 32; shift += 8) sum = (sum ^ ((g_simRng >> shift) & 0xFF)) * 16777619u;
	return sum;
}

// A final-able checkpoint of this frame: its gameplay states, their sum with the sim stream, the N-way check's record
// (the last one saved is kept until final: a resimulation saves it again) and the F9 menu's. GgpoSave's on a player,
// SpectatorCheckpoint's on a spectator: both sums go to every member, so both hash the same things.
unsigned TakeCheckpoint(System& system, int frame) {
	Checkpoint& c = g_checkpoints[frame / kSumEvery % g_checkpoints.size()];
	c = {frame, 0, false, system.GameplayStates(), g_simRng};
	c.sum = WithSimRng(System::Checksum(c.states));
	if (g_online.Open()) g_battleNet.Sums().Record(static_cast<uint32_t>(frame), c.sum);
	g_netLastChecksum = c.sum;
	return c.sum;
}

// ponytail: the memento rings append on every record, so a resim's re-saves use slots too.
// HasId (System.cxx) checks only the Time director's ring, 50 slots; others can be shorter
// (the Replay director's is made with 20 or 50, S 0x8229E0 / C 0x81D7E0, so its counters
// are also in the extras). Rollbacks deeper than ~6 frames every frame can evict the target
// frame (logged as "rollback ... refused (ring reset)"); grow the rings if so.

bool __cdecl GgpoSave(unsigned char** buffer, int* len, int* checksum, int frame) {
	const hitch::Timer timer(net::FramePart::Save);
	auto handleOnly = [&] {
		int* handle = static_cast<int*>(malloc(sizeof(int)));
		*handle = frame;
		*buffer = reinterpret_cast<unsigned char*>(handle);
		*len = sizeof(int);
		return true;
	};
	// Past the online battle's result the session still advances GGPO's frames on zero input (OnlineNetUpdate), and a
	// late input still replays them: nothing of the battle is saved or simulated for them (the outro runs locally).
	if (g_online.Finished()) {
		*checksum = 0;
		return handleOnly();
	}
	++g_ggpoCounts.saves;
	g_simFrame = frame;
	System system(g_system);
	if (!g_netSkipSave) {
		system.RecordAll(static_cast<DWORD>(frame));
		RecordExtra(system, static_cast<DWORD>(frame));
		RecordResult(frame);
		if (g_padInput) std::copy(g_padInput + kPadStateBegin, g_padInput + kPadStateEnd, g_padRing[frame % g_padRing.size()].begin());
		system.SnapshotRng(static_cast<DWORD>(frame));
		g_inFightRing[frame % g_inFightRing.size()] = InFight(g_system);
		g_stubRing[frame % g_stubRing.size()] = g_sounds.State();
		{ // lab diagnostic: scene transitions
			const BYTE* m = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(g_system) + 0x24);
			void* cur = m ? *reinterpret_cast<void* const*>(m + 0x20) : nullptr;
			static void* last;
			if (cur != last) Log("scene: frame %d -> %s (%p, pending %lu, request %.16s)%s", frame, cur ? ClassName(cur) : "-", cur, m ? *reinterpret_cast<const DWORD*>(m + 0x38) : 0, m ? reinterpret_cast<const char*>(m + 0x74 + 4) : "", g_resimulating ? " resim" : "");
			last = cur;
		}
		if (const BYTE* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(g_system) + 0x24)) {
			auto& request = g_requestRing[frame % g_requestRing.size()];
			std::copy_n(machine + 0x38, 4, request.begin());
			std::copy_n(machine + 0x74, g_fightRequest.size(), request.begin() + 4);
			if (g_inFightRing[frame % g_inFightRing.size()] && !*reinterpret_cast<const DWORD*>(machine + 0x38))
				std::copy_n(machine + 0x74, g_fightRequest.size(), g_fightRequest.begin());
		}
		// The sim stream is hashed with the gameplay states (below): a draw one machine makes and the
		// other does not (the first-attack voice was one, before its stubs ended on their own) shows as
		// a desync on the frame of the draw instead of a later, unexplained one.
		g_simRngRing[frame % g_simRngRing.size()] = g_simRng;
		if (g_hud) {
			std::copy_n(HudCache(), 4, g_hudRing[frame % g_hudRing.size()].begin());
			g_hudSaved.set(frame % g_hudRing.size());
		}
	}
	// Outside Fight a rollback is skipped or jumped over (see GgpoLoad), so a frame saved
	// during a skipped replay holds a later state: no checksum to compare there.
	// Two peers only log it, every 10th frame: building it on every save (rollbacks included)
	// could push a deep rollback past the frame. A sync test compares every frame.
	const bool sumIt = !g_netMode || frame % kSumEvery == 0;
	const bool hashed = sumIt && !g_netSkipSave && g_inFightRing[frame % g_inFightRing.size()];
	unsigned sum = 0;
	if (hashed && g_netMode) { // kept until final (FinalizeChecksums)
		sum = TakeCheckpoint(system, frame);
	} else if (hashed) {
		sum = WithSimRng(system.GameplayChecksum());
	}
	*checksum = static_cast<int>(sum);
	if (g_netMode) {
		g_netLastFrame = frame;
		if (sumIt) g_netLastChecksum = sum;
		// SFXT_STATE_DUMP=1: the hashed state of every 10th frame to <data dir>\state-<session>-N.txt,
		// one "class hexbytes" line per object, to diff two peers' logs byte by byte.
		static const bool dump = getenv("SFXT_STATE_DUMP") != nullptr;
		if (dump && frame % 10 == 0) {
			wchar_t name[64];
			swprintf_s(name, L"state-%d-%d.txt", g_netSession, frame);
			WriteStateDump(name, system.SaveStates());
		}
	}
	return handleOnly();
}

// Lab only (SFXT_LAB), read-only: the sound command queues the game pushed to (every deque 0x548CC0 saw, noted by its
// entry stub) are checked after each phase of a restore and around each simulated frame; the first phase after which
// one holds a bad map slot is logged once per queue (net/SoundQueueMap.hxx). Community only (the push's bytes checked).
constexpr uintptr_t kSoundQueuePush = 0x548CC0;
uintptr_t g_soundQueuePush;
const BYTE* g_soundQueues[64];
LONG g_soundQueueCount;
bool g_soundQueueCheck;

void __cdecl NoteSoundQueue(const BYTE* deque) {
	const LONG n = g_soundQueueCount;
	for (LONG i = 0; i < n; ++i)
		if (g_soundQueues[i] == deque) return;
	if (n < static_cast<LONG>(std::size(g_soundQueues))) g_soundQueues[InterlockedIncrement(&g_soundQueueCount) - 1] = deque;
}

__declspec(naked) void SoundQueuePushStub() {
	__asm {
		pushad
		pushfd
		push esi // the deque
		call NoteSoundQueue
		add esp, 4
		popfd
		popad
		jmp dword ptr [g_soundQueuePush]
	}
}

bool LabReadable(const void* at, size_t n) {
	MEMORY_BASIC_INFORMATION info;
	if (!at || VirtualQuery(at, &info, sizeof info) != sizeof info || info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD) ||
	    !(info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
		return false;
	return static_cast<const BYTE*>(at) + n <= static_cast<const BYTE*>(info.BaseAddress) + info.RegionSize;
}

void CheckSoundQueues(const char* phase) {
	if (!g_soundQueueCheck) return;
	static std::set<const BYTE*> told;
	const LONG n = (std::min)(g_soundQueueCount, static_cast<LONG>(std::size(g_soundQueues)));
	for (LONG i = 0; i < n; ++i) {
		const BYTE* deque = g_soundQueues[i];
		if (!deque || told.count(deque) || !LabReadable(deque, 0x14)) continue;
		const auto* map = *reinterpret_cast<const uint32_t* const*>(deque + net::kDequeMap);
		const uint32_t size = *reinterpret_cast<const uint32_t*>(deque + net::kDequeMapSize);
		const uint32_t category = LabReadable(deque - 0xC, 4) ? *reinterpret_cast<const uint32_t*>(deque - 0xC) : 0; // player +4
		long bad = -1;
		uint32_t value = 0;
		if (size > net::kMaxDequeMap) bad = -2;
		else if (map && size && !LabReadable(map, 4 * size)) bad = -3;
		else if (map && (bad = net::BadMapSlot(map, size)) >= 0) value = map[bad];
		if (bad == -1) continue;
		told.insert(deque);
		Log("lab: sound queue %p (player %p, category word %08x) bad after %s (sim frame %d): map %p size %u, %s %ld = %08x, offset %u count %u",
		    deque, deque - 0x10, category, phase, g_simFrame, map, size, bad >= 0 ? "slot" : bad == -2 ? "size bad" : "map unreadable", bad, value,
		    *reinterpret_cast<const uint32_t*>(deque + net::kDequeOffset), *reinterpret_cast<const uint32_t*>(deque + net::kDequeCount));
	}
}

void AttachSoundQueueCheck() {
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!getenv("SFXT_LAB") || !online || !online->guests) return; // the lab on the Community build
	static const BYTE kEntry[] = {0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x10};
	if (memcmp(reinterpret_cast<const void*>(Rebase(kSoundQueuePush)), kEntry, sizeof kEntry)) {
		Log("lab: sound queue check off (0x548CC0 holds other bytes)");
		return;
	}
	g_soundQueuePush = Rebase(kSoundQueuePush);
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundQueuePush), reinterpret_cast<PVOID>(SoundQueuePushStub));
	g_soundQueueCheck = true;
	Log("lab: sound queue check on (each restore phase and simulated frame)");
}

void RestoreFrame(DWORD frame) {
	CheckSoundQueues("the frame before a restore");
	if (g_inFightRing[frame % g_inFightRing.size()]) {
		ReturnToFight(g_system);
		CheckSoundQueues("ReturnToFight");
		const auto& request = g_requestRing[frame % g_requestRing.size()];
		BYTE* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(g_system) + 0x24);
		std::copy_n(request.begin(), 4, machine + 0x38);
		std::copy(request.begin() + 4, request.end(), machine + 0x74);
	}
	System system(g_system);
	system.RestoreAll(frame);
	CheckSoundQueues("RestoreAll (the mementos)");
	RestoreExtra(system, frame);
	CheckSoundQueues("RestoreExtra");
	if (g_padInput) std::copy(g_padRing[frame % g_padRing.size()].begin(), g_padRing[frame % g_padRing.size()].end(), g_padInput + kPadStateBegin);
	system.RestoreRng(frame);
	g_simRng = g_simRngRing[frame % g_simRngRing.size()];
	g_sounds.Restore(g_stubRing[frame % g_stubRing.size()]);
	CheckSoundQueues("the sound stubs' restore");
	if (g_hud) {
		std::copy_n(g_hudSaved[frame % g_hudRing.size()] ? g_hudRing[frame % g_hudRing.size()].begin() : g_hudBase.begin(), 4, HudCache());
		g_hudDirty = true;
	}
}

// Frames outside Fight run on zero pads (NetSimUpdate), so a rollback into one can
// start at the first Fight frame after it, as the live run reached it. Replaying the
// scene itself would not match: its timers are in no memento.
DWORD FirstFightFrame(DWORD frame, DWORD last) {
	while (frame < last && !g_inFightRing[frame % g_inFightRing.size()]) ++frame;
	return frame;
}

bool __cdecl GgpoLoad(unsigned char* buffer, int /*len*/) {
	const hitch::Timer timer(net::FramePart::Load);
	if (g_online.Finished()) return true; // past the result: see GgpoSave
	++g_ggpoCounts.loads;
	g_rollbackPeak.Begin();
	DWORD frame = static_cast<DWORD>(*reinterpret_cast<int*>(buffer));
	g_simFrame = static_cast<int>(frame);
	// Netplay rollback only while a battle frame steps. From the menu/intro idle (Present)
	// g_system may be freed, and a round reset wipes the rings, so frames from before it
	// cannot be restored: keep the current state and let GGPO's replay pass without simming.
	// ponytail: assumes inputs mispredicted across a round end did not change it; the
	// checksum log shows if they did.
	// Outside Fight (from the target frame to now) inputs are ignored, so the frames
	// already simulated are exact: nothing to redo.
	const bool settled = g_netStepping && !g_inFightRing[frame % g_inFightRing.size()] && !InFight(g_system);
	g_netSkipResim = g_netMode && (!g_netStepping || !System(g_system).HasId(frame) || settled);
	if (g_netSkipResim) {
		if (!settled && g_netRefused++ < 16) Log("net: rollback to frame %lu refused (%s)", frame, g_netStepping ? "ring reset" : "not in a battle frame");
		return true;
	}
	const DWORD start = FirstFightFrame(frame, static_cast<DWORD>(g_netLastFrame));
	g_netSkipFrames = static_cast<int>(start - frame);
	RestoreFrame(start);
	return true;
}

// Every slot's pad for the frame GGPO runs now: an online battle's N machines unpacked per its plan (D3, each slot from
// the synchronised input, local ones included), else the legacy pair's (or the sync test's) two 4-byte inputs.
GGPOErrorCode SynchronizedPads(Pads& pads) {
	const hitch::Timer timer(net::FramePart::GgpoInput);
	pads = {};
	if (g_online.Open()) {
		net::SlotPads slots{};
		const GGPOErrorCode r = g_online.session.SynchronizeInput(slots);
		if (GGPO_SUCCEEDED(r)) std::copy(slots.begin(), slots.end(), pads.begin());
		return r;
	}
	DWORD two[2] = {0, 0};
	int disconnect = 0;
	const GGPOErrorCode r = ggpo_synchronize_input(g_ggpo, two, sizeof(two), &disconnect);
	if (GGPO_SUCCEEDED(r)) pads = {two[0], two[1], 0, 0};
	return r;
}

// Sim one frame with the inputs GGPO hands back (a replayed frame during rollback).
bool __cdecl GgpoAdvance(int /*flags*/) {
	if (g_online.Finished()) { // past the result: see GgpoSave
		// The replayed frame's input is still read, as GGPO expects of every advance: a rollback resets its input queues'
		// requested frame, and without a request the next confirmation discards inputs past the frame the session asks
		// for next (GGPO asserts "requested_frame >= _inputs[_tail].frame"). Nothing is simulated with it.
		Pads pads{};
		SynchronizedPads(pads);
		GgpoAdvanceFrame(g_ggpo);
		return true;
	}
	++g_ggpoCounts.resims;
	g_rollbackPeak.Replayed();
	g_netWindow.maxDepth = (std::max)(g_netWindow.maxDepth, g_rollbackPeak.burst);
	Pads pads{};
	SynchronizedPads(pads);
	g_online.deepest = (std::max)(g_online.deepest, g_rollbackPeak.burst);
	g_netSkipSave = g_netSkipFrames > 0;
	if (g_netSkipSave) --g_netSkipFrames;
	else if (!g_netSkipResim) {
		RecordFramePads(g_simFrame, pads); // a skipped or refused replay keeps what the frame ran with
		g_ggpoPads = pads;
		g_ggpoInject = g_resimulating = true;
		NetSimUpdate(g_system);
		g_ggpoInject = g_resimulating = false;
	}
	GgpoAdvanceFrame(g_ggpo);
	g_netSkipSave = false;
	return true;
}

bool __cdecl GgpoEvent(GGPOEvent* e) {
	if (!e) return true;
	if (g_online.Open()) g_online.session.OnEvent(*e, GetTickCount64());
	// Whether GGPO still hears each member: the teardown waits for a lagging member it hears (BattleTeardown::PollClose).
	if (g_online.Open()) {
		if (e->code == GGPO_EVENTCODE_CONNECTION_INTERRUPTED)
			g_battleNet.Teardown().OnPeerQuiet(g_online.session.SeatOf(e->u.connection_interrupted.player), GetTickCount());
		else if (e->code == GGPO_EVENTCODE_CONNECTION_RESUMED)
			g_battleNet.Teardown().OnPeerHeard(g_online.session.SeatOf(e->u.connection_resumed.player));
	}
	// Past the online battle's result the session only serves the members still on it (zero input, no simulation): a member it loses then
	// (one that closed, or went silent, after the result) is not a peer lost mid-battle.
	if (g_online.Finished()) {
		Log("net: after the result, ggpo event %d", static_cast<int>(e->code));
		if (e->code == GGPO_EVENTCODE_DISCONNECTED_FROM_PEER) {
			const NetSession::Lost lost = g_online.session.OnDisconnected(e->u.disconnected.player);
			g_battleNet.Teardown().OnPeerGone(lost.seat);
			Log("net: seat %d left after the result", lost.seat);
		}
		return true;
	}
	Log("ggpo: event %d", static_cast<int>(e->code));
	switch (e->code) {
		case GGPO_EVENTCODE_SYNCHRONIZING_WITH_PEER: g_netStatus = "synchronizing..."; break;
		case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER: g_netStatus = "synchronized"; break;
		case GGPO_EVENTCODE_RUNNING: g_netStatus = "connected - play!"; break;
		case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER:
			if (g_online.Open()) {
				// Which member: a spectator the host served is let go and the battle goes on; a fighter (or the host this
				// spectator watched) ends it for this machine, as the legacy pair's opponent did (U12: also in 2v2).
				const NetSession::Lost lost = g_online.session.OnDisconnected(e->u.disconnected.player);
				Log("net: seat %d lost (%s)", lost.seat, lost.spectator ? "a spectator" : lost.fighter ? "a fighter" : "unknown handle");
				g_battleNet.Teardown().OnPeerGone(lost.seat); // a spectator let go is not waited for at the result
				if (!lost.fighter) break;
				g_netStatus = "peer disconnected";
				g_netMode = false;
				// Also before the first stepped frame: a fighter lost in the intro (the session idles there) ends the
				// netplay as one lost after FIGHT does, so the battle does not run on GGPO's zeroed inputs.
				if (g_netBattle)
					g_peerLost = g_online.session.Spectating() ? "the match you watch was cut off" : "an opponent disconnected";
				break;
			}
			g_netStatus = "peer disconnected";
			g_netMode = false;
			EndNetplaySounds(); // the legacy battle runs locally from its next update
			// Only a battle's session: a lobby one is not idled through loading screens, and is replaced anyway.
			if (g_netStepped && g_netBattle) g_peerLost = "your opponent disconnected";
			break;
		case GGPO_EVENTCODE_TIMESYNC:
			// Only logged: NetplayFrame paces on the rift, which sees a gap this event ignores.
			Log("net: timesync, %d frames ahead at frame %d", e->u.timesync.frames_ahead, g_netLastFrame);
			break;
		case GGPO_EVENTCODE_CONNECTION_INTERRUPTED: g_netStatus = "connection interrupted"; break;
		case GGPO_EVENTCODE_CONNECTION_RESUMED: g_netStatus = "connection resumed"; break;
		default: break;
	}
	return true;
}

// The sidecar's GGPO callbacks, for every session it opens (the synctest, the legacy pair, the online battle).
GGPOSessionCallbacks SidecarCallbacks() {
	GGPOSessionCallbacks cb{};
	cb.begin_game = GgpoBegin;
	cb.save_game_state = GgpoSave;
	cb.load_game_state = GgpoLoad;
	cb.free_buffer = GgpoFree;
	cb.advance_frame = GgpoAdvance;
	cb.on_event = GgpoEvent;
	cb.log_game_state = GgpoLogState;
	return cb;
}

// The netplay's state for a new peer session (the legacy pair's or an online battle's), whose battle is `match`. Not
// the synctest's: it runs without any of this.
void ResetForSession(int match) {
	g_netStepped = false;
	g_pacer.InitDefaults();
	g_pacer.continuous = true;
	g_pacer.riftGain = 2.0 / 120.0;
	g_paceShiftMs = g_paceAppliedMs = 0;
	g_netStalled = false;
	g_startGate.Reset();
	g_syncWaitSince = 0;
	++g_netSession;
	g_sessionMatch = match;
	ResetChecksums();
	g_netWindow = {};
	ggpo_set_assert_handler(GgpoAssert);
}

void StartGgpo() {
	GGPOSessionCallbacks cb = SidecarCallbacks();
	GGPOErrorCode r = ggpo_start_synctest(&g_ggpo, &cb, const_cast<char*>("sfxt"), 2, sizeof(DWORD), g_ggpoWindow);
	int added = 0;
	for (int i = 0; i < 2; ++i) {
		GGPOPlayer p{};
		p.size = sizeof(p);
		p.player_num = i + 1;
		p.type = GGPO_PLAYERTYPE_LOCAL;
		added += GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &p, &g_ggpoHandles[i]));
	}
	Log("ggpo synctest started: %d-frame window, start %d, %d/2 players added", g_ggpoWindow, static_cast<int>(r), added);
}

// One live battle frame under GGPO: submit this frame's real inputs, let GGPO
// roll back and replay if it needs to, then sim the current frame.
int GgpoFrameStep(void* systemPtr) {
	GgpoIdle(g_ggpo);
	static int logged;
	auto trace = [&](const char* call, GGPOErrorCode r) {
		if (!GGPO_SUCCEEDED(r) && logged++ < 8) Log("ggpo: %s failed, code %d", call, static_cast<int>(r));
		return GGPO_SUCCEEDED(r);
	};
	for (int i = 0; i < 2; ++i) {
		DWORD in = g_livePads[i];
		if (!trace("add_local_input", ggpo_add_local_input(g_ggpo, g_ggpoHandles[i], &in, sizeof(in)))) return GameUpdate(systemPtr);
	}
	DWORD pads[2] = {0, 0};
	int disconnect = 0;
	if (!trace("synchronize_input", ggpo_synchronize_input(g_ggpo, pads, sizeof(pads), &disconnect))) return GameUpdate(systemPtr);
	g_ggpoPads = {pads[0], pads[1], 0, 0};
	g_ggpoInject = true;
	// The live frame is simulated as its replays are (GgpoAdvance's NetSimUpdate): the sim's random numbers, the FPU
	// state and the sound tick, or each replay of it would differ from it and assert.
	int result = NetSimUpdate(systemPtr);
	g_ggpoInject = false;
	GgpoAdvanceFrame(g_ggpo);
	static DWORD n;
	if (++n % 120 == 0) Log("ggpo: frame %lu, %d saves, %d rollbacks, %d resim frames", n, g_ggpoCounts.saves, g_ggpoCounts.loads, g_ggpoCounts.resims);
	return result;
}

// The sync test's frame: its live update and its replays are netplay frames for the sounds (stubs, then synced), or a
// replay would cut every sound the live update started. The scope covers the whole step, not only NetSimUpdate's
// (which the live update and its replays nest in): both fallbacks call GameUpdate directly.
int GgpoFrame(void* systemPtr) {
	int result;
	{
		const SoundFrame sounds(g_sounds);
		result = GgpoFrameStep(systemPtr);
	}
	SyncSounds();
	return result;
}

// One live battle frame of a real two-peer match: submit this peer's own pad,
// let GGPO predict/rollback the remote, and sim the current frame.
// A frame GGPO cannot run yet (peer not synced, prediction window full, or we run
// ahead) is not simulated at all: the battle holds that frame (the caller ignores the
// result), since simming it on local inputs alone would desync the peers.
// SFXT_BOT=1 (unattended tests): this peer's pad comes from a bot that mashes and
// plays motion inputs (specials, supers, throws, charge), so a two-peer test rolls
// back through hits, meter and KOs. Bits as SF4: 1/2/4/8 directions, 0x10/0x20/0x400
// punches, 0x40/0x80/0x800 kicks; 0x100/0x200 are mashed too. Seeded per process.
// Lab: the macro each bot slot started last, and when (BotPads call count).
int g_botMacro[2], g_botMacroAt[2], g_botCalls[2];

DWORD BotPads(int slot = 0) {
	static std::minstd_rand rngs[2] = {std::minstd_rand(GetCurrentProcessId() ^ GetTickCount()), std::minstd_rand(GetTickCount() * 31)};
	static std::deque<DWORD> queues[2];
	std::minstd_rand& rng = rngs[slot];
	std::deque<DWORD>& queue = queues[slot];
	if (queue.empty()) {
		const DWORD f = rng() % 2 ? 0x8 : 0x4, b = f ^ 0xC, d = 0x2;
		const DWORD p = std::array<DWORD, 3>{0x10, 0x20, 0x400}[rng() % 3], k = std::array<DWORD, 3>{0x40, 0x80, 0x800}[rng() % 3];
		std::vector<DWORD> steps;
		static const bool supers = getenv("SFXT_BOT_SUPERS") != nullptr; // lab: half the macros are supers
		static const bool fireballs = getenv("SFXT_ROOM_FIREBALLS") != nullptr; // e2e: a fireball war, a fireball in 3 of 4 macros
		g_botMacro[slot] = fireballs && rng() % 4 ? 0 : supers && rng() % 2 ? 3 : rng() % 8;
		g_botMacroAt[slot] = g_botCalls[slot];
		switch (g_botMacro[slot]) {
		case 0: steps = {d, d | f, f | p}; break;                             // fireball
		case 1: steps = {f, d, d | f | p}; break;                             // dragon punch
		case 2: steps = {d, d | b, b | k}; break;                             // hurricane kick
		case 3: steps = {d, d | f, f, d, d | f, f | 0x10 | 0x20 | 0x400}; break; // super
		case 4: steps.assign(25, b), steps.push_back(f | p); break;           // charge
		case 5: steps = {0x10 | 0x40}; break;                                 // throw
		default: steps.assign(1 + rng() % 8, (rng() % 9 ? std::array<DWORD, 4>{0, d, f, b}[rng() % 4] : 0x1) | (0x10u << rng() % 8)); // mash
		}
		for (DWORD step : steps) queue.insert(queue.end(), 2, step);
		queue.insert(queue.end(), rng() % 6, 0);
	}
	const DWORD pad = queue.front();
	queue.pop_front();
	++g_botCalls[slot];
	return pad;
}

// This machine's slot pads for its next GGPO input in an online battle: the bot's (SFXT_BOT), else the pads readPads
// reads now for its own slots (the slots it owns in the plan, its type-0 players); zero outside a running round.
net::SlotPads OnlineLocalPads(bool live, bool bot) {
	net::SlotPads pads{};
	if (!live) return pads;
	// SFXT_BOT_IDLE (e2e): the bot stands still in the battles listed, so its fighter loses them.
	static const char* const idle = getenv("SFXT_BOT_IDLE");
	if (bot && net::BotIdles(idle, g_online.number)) return pads;
	const uint32_t mask = g_online.session.Layout().localMask;
	if (!bot && g_padInput) g_readPads(g_padInput); // as LivePad: this update's own read comes later
	const DWORD* read = g_padInput ? reinterpret_cast<const DWORD*>(g_padInput + kPadButtons) : g_livePads.data();
	for (int slot = 0, bots = 0; slot < net::kMaxSlots; ++slot)
		if (mask & (1u << slot)) pads[slot] = bot ? BotPads(bots++ % 2) : read[slot];
	return pads;
}

// A spectator's checkpoint: what GgpoSave does on a player for the frame count it just reached.
void SpectatorCheckpoint(void* systemPtr) {
	const int frame = ++g_online.spectatorFrame;
	g_simFrame = g_netLastFrame = frame;
	RecordResult(frame);
	if (frame % kSumEvery || !InFight(systemPtr)) return;
	System system(systemPtr);
	TakeCheckpoint(system, frame);
}

// Once per battle frame, as Ember's StepPacing: books what the limiter applied, samples the
// rift (a held frame's pair is stale: the controller drops it and the next 45), and asks for
// the next frame's shift.
// An online battle paces on the worst rift over its remote fighters (WorstRift.hxx): the peer this machine runs
// furthest ahead of. A fighter lost changes that set, and the pacer starts over. A spectator is not paced: it plays
// what the host confirmed, as it comes.
void Pace() {
	g_pacer.OnShiftApplied(g_paceAppliedMs);
	g_paceAppliedMs = 0;
	if (g_online.Open()) {
		const net::WorstRiftTracker::Step step = g_online.session.Spectating()
		                                             ? net::WorstRiftTracker::Step{}
		                                             : g_online.rift.Update(g_online.session.LiveRemoteHandles(), g_online.session.RiftSamples());
		if (step.resetPacer) g_pacer.Reset();
		if (g_netStalled) g_pacer.OnPredictionStall();
		else if (step.worst) g_pacer.OnRiftSample(step.worst->localFramesBehind, step.worst->remoteFramesBehind);
	} else if (g_netStalled) g_pacer.OnPredictionStall();
	else if (GGPONetworkStats stats{}; GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)))
		g_pacer.OnRiftSample(stats.timesync.local_frames_behind, stats.timesync.remote_frames_behind);
	if (g_pacer.outstandingMs < 0) g_pacer.outstandingMs = 0; // the side behind waits for the other
	g_paceShiftMs = g_pacer.NextShiftMs();
}

void StopAtResult(const net::BattleTeardown::Stop& stop); // with the online battle's session, below

int NetplayFrame(void* systemPtr) {
	g_netStepping = true;
	GgpoIdle(g_ggpo);
	// The online battle's result is final at this frame (on every member at the same one): GGPO steps no more, this frame
	// and the rest of the outro run locally (OnlineNetUpdate).
	if (g_online.Open() && g_netStepped)
		if (const std::optional<net::BattleTeardown::Stop> stop = g_battleNet.Teardown().Step(static_cast<uint32_t>(g_simFrame), GetTickCount())) {
			FinalizeChecksums(g_simFrame); // the sums up to the result, the same set on every member
			StopAtResult(*stop);
			g_netStepping = false;
			return GameUpdate(systemPtr);
		}
	Pace();
	auto stall = [](GGPOErrorCode r) {
		g_netHeldAt = GetTickCount();
		g_netStalled = true;
		if (r == GGPO_ERRORCODE_NOT_SYNCHRONIZED && !g_netStepped) {
			if (!g_syncWaitSince) g_syncWaitSince = GetTickCount();
			else if (GetTickCount() - g_syncWaitSince > kSyncTimeoutMs) g_peerLost = "your opponent did not load the match";
		}
		if (g_netStalls++ % 300 == 0) Log("net: holding frame, ggpo code %d (%d holds)", static_cast<int>(r), g_netStalls);
		SyncSounds(); // a rollback may have run
		g_netStepping = false;
		return 0;
	};
	g_netStalled = false;
	// The start gate (a fighter of an online battle, before its second frame): a held frame, not a stall. The pacer drops
	// its samples as after a stall (nothing advances meanwhile, so they are stale); the hold is not counted as held, and the
	// HUD says it waits only past half a second (a member still loading).
	if (g_online.Open()) {
		// Half a second at 60 fps: past it the HUD says the battle waits (a member still loading).
		constexpr int kGateQuietFrames = 30;
		const bool waiting = g_startGate.Stepped() && !g_startGate.Open();
		// Without a round trip from GGPO yet (a FIGHT right at the synchronisation), the bridge's (DelayChoice's worst
		// median) stands in.
		if (g_online.session.StartGateHolds(g_startGate, net::GateNowMs(), g_online.bridgePingMs)) {
			g_netStalled = true;
			if (g_startGate.Held() > kGateQuietFrames) g_netHeldAt = GetTickCount();
			SyncSounds();
			g_netStepping = false;
			return 0;
		}
		if (waiting && g_startGate.Open())
			Log("net: start gate open after %u ms, %d frames held (one way %u ms, %s)", g_startGate.OpenedAfterMs(), g_startGate.Held(),
			    g_startGate.OneWayMsAtOpen(), g_startGate.Opened() == net::StartGate::Why::Aligned ? "every first input in" : "timed out");
	}
	static const bool bot = getenv("SFXT_BOT") != nullptr;
	// Outside a running round the game ignores the pads; sending none keeps the remote's
	// predictions right there, so no rollback reaches back into a KO or an intro, whose
	// animation-driven flow a resim does not reproduce.
	System sim(systemPtr);
	const bool live = RoundRunning(sim) && InFight(systemPtr);
	GGPOErrorCode r = GGPO_OK;
	{
		const hitch::Timer timer(net::FramePart::GgpoInput);
		if (g_online.Open()) {
			// This machine's slots (at most two, D3), packed by the session; a spectator sends nothing.
			if (!g_online.session.Spectating() && !GGPO_SUCCEEDED(r = g_online.session.AddLocalInput(OnlineLocalPads(live, bot)))) return stall(r);
		} else {
			DWORD local = bot ? BotPads() : LivePad(); // this peer's controller
			if (!live) local = 0;
			if (!GGPO_SUCCEEDED(r = ggpo_add_local_input(g_ggpo, g_netLocalHandle, &local, sizeof(local)))) return stall(r);
		}
	}
	// Every slot, this machine's own included, from the synchronised input: a local pad bit above 16 never reaches the
	// simulation on one machine only (PadPack.hxx).
	Pads pads{};
	if (!GGPO_SUCCEEDED(r = SynchronizedPads(pads))) return stall(r);
	FinalizeChecksums(g_simFrame);
	RecordFramePads(g_simFrame, pads);
	g_ggpoPads = pads;
	g_ggpoInject = true;
	int result = NetSimUpdate(systemPtr);
	g_ggpoInject = false;
	GgpoAdvanceFrame(g_ggpo);
	// A spectator's frames are final as played (it never rolls back), and GGPO saves no state there: its sums are
	// taken here, at the frame GGPO's players save the same state under (the frame count after this one).
	if (g_online.Open() && g_online.session.Spectating()) SpectatorCheckpoint(systemPtr);
	if (!g_teamStartTaken && (g_teamStartTaken = TeamTotals(g_teamStart))) // the match's start, for its winner
		Log("match: rounds won at the start P1 %lld, P2 %lld", g_teamStart[0], g_teamStart[1]);
	HudResync();
	SyncSounds();
	g_netStepping = false;
	g_netStepped = true;
	g_startGate.OnStepped(net::GateNowMs());
	return result;
}

// ---- GGPO on the online battle (SC2) ----

// The online netplay's state is touched from the battle update and from Present (the overlay pumps the room's lines
// between battles); they may not share a thread, so one lock covers both.
std::recursive_mutex g_onlineLock;

// The room's members and the I8 lines, every update and every rendered frame: lines are read as they come, so a
// faster member's bslots waits in the plan for this machine's battle (SlotMap keeps it).
void PumpEmberNet() {
	EmberNetClient& ember = EmberNetClient::Get();
	if (!ember.Present()) return;
	std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
	// A host-create started on this (render) thread waits for its bridge to LINK here, not in a blocking loop.
	PumpNativeHostRetry();
	// The member list changes on joins and leaves only: four times a second is enough for the plan and the pings.
	constexpr DWORD kMembersEveryMs = 250;
	static DWORD membersAt;
	if (const DWORD now = GetTickCount(); !membersAt || now - membersAt >= kMembersEveryMs) {
		membersAt = now ? now : 1;
		EmberNetMember list[net::kMaxSeats + 2]{};
		const int n = (std::min)(ember.Members(list, static_cast<int>(std::size(list))), static_cast<int>(std::size(list)));
		std::vector<net::NetMember> members;
		for (int i = 0; i < n; ++i) members.push_back({list[i].seat, list[i].gen, list[i].up != 0, list[i].rttMs});
		if (EmberNetMember self{}; ember.Self(self)) g_battleNet.SetSelf(self.seat);
		for (int seat : g_battleNet.OnMembers(now, members)) Log("net: member %d left or came back: what it sent is forgotten", seat);
	}
	int from = -1;
	std::string line;
	// A bounded batch per call: the lines wait in xlive's inbox otherwise.
	for (int i = 0; i < 64 && ember.PollLine(from, line); ++i) {
		lobby::OnLine(from, line); // FLOW's "lobby open" shares the channel
		g_battleNet.OnLine(from, line);
	}
}

// The newest round trip to the online battle's slowest other fighter (BattleNet), for the HUD and `net: 15 s`.
std::optional<int> OnlineFighterRttMs() {
	std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
	return g_battleNet.WorstFighterRttMs();
}

// The battle's figures for its summary line (OnlineBattle.cxx logs it when the match is counted).
void ReportOnlineTotals() {
	if (!g_online.active) return;
	online::GgpoTotals t;
	t.rollbacks = g_ggpoCounts.loads - g_online.countsAtStart.loads;
	t.replayed = g_ggpoCounts.resims - g_online.countsAtStart.resims;
	t.deepest = g_online.deepest;
	t.held = g_netStalls - g_online.stallsAtStart;
	t.refused = g_netRefused - g_online.refusedAtStart;
	t.finals = g_battleNet.Sums().Finals();
	const std::optional<uint32_t> desync = g_battleNet.Sums().DesyncFrame();
	t.desync = desync ? static_cast<int>(*desync) : -1;
	online::ReportGgpo(g_online.number, t);
}

// The online session closes, the battle stays (a fighter was lost, or the room was left): the rest of it is local.
void DropOnlineSession() {
	if (!g_online.session.IsOpen()) return;
	ReportOnlineTotals();
	if (g_ggpo == g_online.session.Session()) g_ggpo = nullptr;
	g_online.session.Close();
	g_online.failed = true;
	g_netMode = false;
	EndNetplaySounds();
}

// The battle's result is final here, at the same frame on every member (net::BattleTeardown): no frame of the battle is
// simulated under GGPO any more, the outro runs locally, and the other members hear `bdone`. The session stays open, on zero input (OnlineNetUpdate), for
// those still before this frame or stepping their outro on GGPO (an older build) until CloseAfterResult.
// The game saves the online result and replay (SaveDataControllerImplWin32 vf6, from the mode's handler) as soon as its
// match counter moves: 12 frames before that frame is final here. Its save thread then serialises the battle's records
// while a rollback across the final KO replays them on this thread, and now and then the write fails (its result 7, two
// frames after it starts), which brings up the game's SaveError screen and tears the battle down (TEARDOWN3). The
// request waits until the result is final (StopAtResult: nothing is replayed from then on) or the battle's session ends.
using SaveRequestFn = int(__fastcall*)(DWORD* impl, void* edx, char flag);
SaveRequestFn g_saveRequest;
struct {
	DWORD* impl = nullptr;
	char flag = 0;
} g_heldSave;
int __fastcall SaveRequestHook(DWORD* impl, void* edx, char flag) {
	if (!g_online.active || g_online.Finished()) {
		Log("save: the game saves (frame %d)", g_simFrame);
		return g_saveRequest(impl, edx, flag);
	}
	Log("save: the game's save waits for the final result (frame %d)", g_simFrame);
	g_heldSave = {impl, flag};
	return 0;
}
void StartHeldSave() {
	if (!g_heldSave.impl) return;
	Log("save: the held save starts (frame %d)", g_simFrame);
	g_saveRequest(std::exchange(g_heldSave.impl, nullptr), nullptr, g_heldSave.flag);
}

// Battle::ItemActor (Cody's knife, Vega's claw and mask) is built on malloc'd memory and its constructor sets a few
// fields, while its memento (IMementoable vf3) copies bytes 12..316 whatever they hold: until the item spawns, every
// machine sums its own heap leftovers (2V2: a room's fourth battle desynced at frame 0 on four machines, the knife the
// only object apart). The memory starts zeroed; the constructor keeps what it sets.
using ItemActorCtorFn = void*(__stdcall*)(void* item);
ItemActorCtorFn g_itemActorCtor;
void* __stdcall ItemActorCtorHook(void* item) {
	memset(item, 0, 0x1C0); // the constructor's last field is at 0x1BC; the smallest item object is 0x1D0
	return g_itemActorCtor(item);
}

void StopAtResult(const net::BattleTeardown::Stop& stop) {
	ReportOnlineTotals();
	g_netMode = g_netStalled = false;
	g_netStatus = "match over";
	EndNetplaySounds();
	guests::LogBoneCost();
	const std::string line = net::FormatLine(g_battleNet.Teardown().DoneLine());
	EmberNetClient::Get().SendLine(-1, line.c_str());
	Log("net: online battle %d: result final at frame %u, GGPO stops at frame %u: %s (the outro runs locally)", g_online.number, stop.decided,
	    stop.frame, line.c_str());
	StartHeldSave();
}

// Why the session closed after the result, for its log line.
const char* CloseAfterResultText(net::BattleTeardown::CloseWhy why) {
	switch (why) { // no default: a new CloseWhy needs its own text (-Wswitch)
	case net::BattleTeardown::CloseWhy::AllDone: return "every member passed it";
	case net::BattleTeardown::CloseWhy::Grace: return "the members waited for were silent for the grace";
	case net::BattleTeardown::CloseWhy::Limit: return "the longest wait is over";
	}
	return "?";
}

// After the stop, every other member has passed the result too (or the grace is over): the session closes, quietly.
void CloseAfterResult(net::BattleTeardown::CloseWhy why) {
	Log("net: online battle %d: GGPO session closed after the result (%s; members %s)", g_online.number, CloseAfterResultText(why),
	    g_battleNet.Teardown().MembersText().c_str());
	if (g_ggpo == g_online.session.Session()) g_ggpo = nullptr;
	g_online.session.Close();
}

// Closes whichever GGPO session runs: the online battle's is NetSession's to close.
void CloseGgpo() {
	if (g_online.session.IsOpen() && g_ggpo == g_online.session.Session()) return DropOnlineSession();
	if (g_ggpo) ggpo_close_session(g_ggpo);
	g_ggpo = nullptr;
}

// The battle cannot run on GGPO: found here (bySeat is this machine's seat, or -1 with no seat) or said by another
// member's bcancel. It is not played: no session, no fallback to the game's own netcode, no local input; the other
// members hear bcancel (if this machine found it), the game ends it as a no contest at the next battle update
// (OnlineNetUpdate) and goes back to the lobby. Once per battle (the first reason stays).
void CancelOnlineBattle(net::CancelReason why, int bySeat) {
	if (g_online.cancelled) return;
	g_online.cancelled = g_online.failed = true;
	const bool mine = bySeat == g_online.selfSeat;
	if (mine)
		if (const std::string line = g_battleNet.Cancel(why); !line.empty()) EmberNetClient::Get().SendLine(-1, line.c_str());
	if (g_online.session.IsOpen()) {
		// Another member cancelled after this one's session opened (its plan timed out differently): nothing ran on it.
		ReportOnlineTotals();
		if (g_ggpo == g_online.session.Session()) g_ggpo = nullptr;
		g_online.session.Close();
	}
	g_netMode = g_netStalled = false;
	g_netStatus = "match cancelled";
	EndNetplaySounds(); // its frames before this one were stubbed
	char by[48];
	if (mine) sprintf_s(by, "%s", "found here");
	else sprintf_s(by, "seat %d cancelled it", bySeat);
	Log("net: online battle %d cancelled (%s): the battle ends for every member, back to the lobby (%s, %s; never on the "
	    "game's own netcode)",
	    g_online.number, net::CancelNotice(why), net::CancelToken(why), by);
	g_cancelShown = net::CancelNotice(why);
	g_cancelAt = GetTickCount();
	// ROOM-BATTLE: the room's match fails with the reason (no fallback), and the room stays as it was.
	roomlink::BattleCancelled(g_online.number, net::CancelNotice(why));
}

// The first update of a battle the override runs: say bslots (I8) and start its plan.
void BeginOnlineNet(const online::RollbackBattle& b) {
	g_online.Reset();
	g_online.active = true;
	g_online.number = b.number;
	EmberNetMember self{};
	if (!EmberNetClient::Get().Self(self)) {
		CancelOnlineBattle(net::CancelReason::NoSeat, -1);
		return;
	}
	g_online.selfSeat = self.seat;
	g_online.portBase = EmberNetClient::Get().PortBase();
	PumpEmberNet();
	const std::string line = g_battleNet.Begin(GetTickCount(), self.seat, static_cast<uint32_t>(b.number), b.localMask, b.humans);
	EmberNetClient::Get().SendLine(-1, line.c_str());
	Log("net: online battle %d: %s (seat %d, humans 0x%x, slots %u%s)", b.number, line.c_str(), self.seat, b.humans, b.slots,
	    b.spectator ? ", watching" : "");
}

// The battle's System is gone (or the next battle began): say bend, close its session.
void EndOnlineNet(const char* why) {
	if (!g_online.active) return;
	StartHeldSave();
	ReportOnlineTotals();
	if (g_online.Finished() && g_online.session.IsOpen())
		Log("net: online battle %d: GGPO session closed with the battle, before every member passed the result (members %s)", g_online.number,
		    g_battleNet.Teardown().MembersText().c_str());
	else if (g_battleNet.Teardown().State() == net::BattleTeardown::Phase::Stepping && g_battleNet.Teardown().AnyPeerDone())
		Log("net: online battle %d: the battle ended before this member reached the result another had passed (frame %d, members %s)",
		    g_online.number, g_simFrame, g_battleNet.Teardown().MembersText().c_str());
	if (const std::string line = g_battleNet.End(); !line.empty()) {
		EmberNetClient::Get().SendLine(-1, line.c_str());
		Log("net: online battle %d: %s (%s)", g_online.number, line.c_str(), why);
	}
	if (g_online.session.IsOpen() && g_ggpo == g_online.session.Session()) g_ggpo = nullptr;
	g_onlineEnded = (std::max)(g_onlineEnded, g_online.number);
	g_online.Reset();
	g_netMode = g_netBattle = false;
	EndNetplaySounds();
}

// The GGPO session for a ready plan (I8 order, I4 ports, PL's delay), as OpenSession does for the legacy pair. Nothing
// when it opened, else why the battle is cancelled.
std::optional<net::CancelReason> OpenOnlineSession(const net::BattlePlan& plan) {
	const net::SessionLayout layout = net::LayoutSession(plan, g_online.selfSeat, g_online.portBase);
	if (layout.role == net::SessionRole::None) {
		Log("net: online battle %d: no GGPO session (%s)", g_online.number, layout.error.c_str());
		return net::CancelReason::NoLayout;
	}
	const char* delayEnv = getenv("SFXT_DELAY");
	const std::optional<int> delayOverride = net::ParseDelayOverride(delayEnv);
	const net::DelayChoice d = net::ChooseDelay({delayOverride, RoomInputDelay(), g_battleNet.FighterPings()});
	ResetForSession(g_online.number);
	g_online.rift.Reset();
	GGPOSessionCallbacks cb = SidecarCallbacks();
	NetSession::Options options;
	options.delay = g_screen.delay = d.frames;
	options.disconnectTimeoutMs = net::kDisconnectTimeoutMs; // loading screens may not Present (no idle)
	std::string why;
	if (g_online.session.Open(layout, cb, options, &why) != GGPO_OK) {
		Log("net: online battle %d: the GGPO session did not open (%s)", g_online.number, why.c_str());
		return net::CancelReason::SessionFailed;
	}
	g_ggpo = g_online.session.Session();
	// The members GGPO talks to directly: the teardown waits for each while GGPO hears it. Not on a spectator: GGPO's
	// spectator backend never says its host went quiet (no disconnect timeout or notify start there), so a linked host
	// would hold the wait to kMaxWaitMs; unlinked, it has the grace from the stop. Nothing is lost: a spectator plays the
	// host's confirmed frames, so the host's bdone always comes before the spectator's own stop.
	if (!g_online.session.Spectating())
		for (int seat : g_online.session.LinkedSeats()) g_battleNet.Teardown().Link(seat);
	g_netMode = g_extra = true; // a rollback must restore the fighters' tail too
	g_netDelay = layout.role == net::SessionRole::Player ? d.frames : 0;
	g_online.countsAtStart = g_ggpoCounts;
	g_online.stallsAtStart = g_netStalls;
	g_online.refusedAtStart = g_netRefused;
	g_online.bridgePingMs = d.worstMedianMs.value_or(-1);
	g_netStatus = "synchronizing...";
	static constexpr const char* kDelaySources[] = {"SFXT_DELAY", "room", "auto", "no ping"};
	std::vector<int> machines;
	std::string order;
	for (const net::PlanMachine& m : plan.machines) {
		machines.push_back(m.seat);
		order += (order.empty() ? "" : ",") + std::to_string(m.seat);
	}
	std::sort(machines.begin(), machines.end());
	// The worst ping is the median round trip to the slowest other fighter through the real path (the bridge's probes,
	// DELAY), taken over the samples since the battle began unless none came within BattleNet::kFreshRttWaitMs.
	Log("netplay: online battle %d: %s, seat %d, GGPO players %s (host %d), %zu spectators, GGPO port %d, delay %d (%s, worst ping %d ms, %s)",
	    g_online.number, layout.role == net::SessionRole::Player ? "fighting" : "watching", g_online.selfSeat, order.c_str(), plan.ggpoHostSeat,
	    plan.spectators.size(), layout.localPort, g_netDelay, kDelaySources[static_cast<int>(d.source)], d.worstMedianMs.value_or(-1),
	    g_battleNet.FighterRttsSinceBegin() ? "measured since the battle began" : "measured before the battle: none since");
	EmberNetMember list[net::kMaxSeats + 2]{};
	const int members = EmberNetClient::Get().Members(list, static_cast<int>(std::size(list)));
	online::LogGgpoStart(g_online.number, members, machines, plan.spectators, g_netDelay);
	// ROOM-BATTLE: the room's match is this battle when its fighters are the plan's (RoomLink, room/RoomBattle.hxx).
	// The game's sides of the slots (2V2-FIX): from the matchup the battle was built from (1 or 2 slots a side).
	std::vector<room::PlannedMachine> planned;
	uint32_t slots = 0;
	for (const net::PlanMachine& m : plan.machines) {
		planned.push_back({m.seat, m.mask});
		slots |= m.mask;
	}
	const std::optional<std::array<uint32_t, 4>> matchup = lobby::BattleMatchup();
	const int side0Slots = room::Side0Slots(slots, matchup ? &*matchup : nullptr);
	const std::string matchupText = matchup ? lobby::DescribeMatchup(*matchup) : std::string("none");
	Log("netplay: online battle %d: slots 0x%x, the game's side 0 is the first %d (0 unknown; the lobby's matchup %s)", g_online.number,
	    slots, side0Slots, matchupText.c_str());
	roomlink::BattlePlanned(g_online.number, planned, side0Slots);
	return std::nullopt;
}

// Each update: is a battle the override runs on this System, and is it a new one? True when its netplay just began.
bool OnlineBattleStep(void* systemPtr) {
	std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
	online::RollbackBattle b;
	const bool found = online::RollbackBattleOf(systemPtr, b);
	if (g_online.active) {
		if (found && b.number != g_online.number) EndOnlineNet("the next battle began");
		else if (!found && !online::RollbackBattleAlive(g_online.number)) EndOnlineNet("its System is gone");
	}
	if (!found || g_online.active || b.number <= g_onlineEnded) return false;
	BeginOnlineNet(b);
	return true;
}

// One update of an online battle under the override: the plan, then the session, the intro and the GGPO frames as the
// legacy pair runs them.
int OnlineNetUpdate(void* systemPtr, System& system) {
	std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
	// A battle update that comes long after the last one (the game thread was held elsewhere): GGPO was not idled meanwhile,
	// so the other members heard nothing from this one. Logged with the teardown's state, for the e2e logs.
	{
		OnlineNet::UpdateGap& gap = g_online.updateGap;
		const DWORD now = GetTickCount();
		if (gap.updatedAt && now - gap.updatedAt > 1000 && gap.logged < OnlineNet::UpdateGap::kMaxLogged) {
			++gap.logged;
			Log("net: online battle %d: no battle update for %lu ms (frame %d, %s; members %s)", g_online.number, now - gap.updatedAt, g_simFrame,
			    g_online.Finished() ? "past the result" : "before the result", g_battleNet.Teardown().MembersText().c_str());
		}
		gap.updatedAt = now ? now : 1;
	}
	PumpEmberNet();
	if (!g_online.failed && !g_online.Finished() && !g_online.session.IsOpen() && g_online.selfSeat >= 0) {
		const net::BattlePlan& plan = g_battleNet.Poll(GetTickCount());
		// A ready plan comes once the battle's round trips are in (or the wait is over); an invalid one fails now.
		if (g_battleNet.TakeDecided(GetTickCount())) {
			for (const std::string& line : plan.LogLines()) Log("%s", line.c_str());
			std::optional<net::CancelReason> why = net::PlanCancelReason(plan);
			if (!why) why = OpenOnlineSession(plan);
			if (why) CancelOnlineBattle(*why, g_online.selfSeat);
		}
	}
	// Another member found that the battle cannot run on GGPO (its bcancel): it is not played here either.
	if (!g_online.cancelled)
		if (const std::optional<net::BattleNet::Cancellation> c = g_battleNet.Cancelled()) CancelOnlineBattle(c->why, c->seat);
	// A cancelled battle: no player input reaches it (every slot on zero pads, as the intro before the plan), and on its
	// first update here the game is told to end it as a no contest, which takes everyone back to the lobby.
	if (g_online.cancelled) {
		if (!g_online.endWritten) {
			g_online.endWritten = true;
			if (!online::EndBattleNoContest(systemPtr))
				Log("net: online battle %d: the game could not be told to end it; it stays on zero input until its System is gone", g_online.number);
		}
		g_ggpoPads = {};
		g_ggpoInject = true;
		const int result = g_update(systemPtr);
		g_ggpoInject = false;
		return result;
	}
	// Past the result (StopAtResult): the outro is this machine's, and the session stays open until the other members
	// have passed the result too. A fighter keeps adding zero input and advancing GGPO's frames, without simulating
	// anything (GgpoSave, GgpoLoad and GgpoAdvance do nothing of the battle then): an older peer, which has no teardown,
	// steps its outro on GGPO and would otherwise run into the prediction limit a few frames past the result and hold
	// until GGPO's disconnect timeout. A GGPO host keeps serving its spectators the same way. Zero pads are what an older
	// sidecar adds outside a running round (OnlineLocalPads); no input there counts. A frame GGPO refuses (the
	// prediction limit, a peer gone) is skipped: no hold, no stall counted, nothing on the HUD. A spectator adds no
	// input: it only idles.
	if (g_online.Finished()) {
		if (g_online.session.IsOpen()) {
			GgpoIdle(g_online.session.Session());
			if (Pads pads{}; !g_online.session.Spectating() && GGPO_SUCCEEDED(g_online.session.AddLocalInput(net::SlotPads{})) &&
			                 GGPO_SUCCEEDED(SynchronizedPads(pads)))
				GgpoAdvanceFrame(g_online.session.Session());
			if (const std::optional<net::BattleTeardown::CloseWhy> why = g_battleNet.Teardown().PollClose(GetTickCount())) CloseAfterResult(*why);
		}
		return GameUpdate(systemPtr);
	}
	if (g_online.session.IsOpen())
		if (const std::optional<NetSession::Lost> lost = g_online.session.HostSilence(GetTickCount())) {
			Log("net: seat %d (the GGPO host) sent no frame for %u ms", lost->seat, g_online.session.HostSilenceMs());
			if (!g_peerLost) g_peerLost = "the match you watch was cut off";
		}
	// The GGPO host lets a spectator go that is slow to synchronize or whose backlog keeps growing (SpectatorPolicy); the fighters never wait on a watcher.
	if (g_online.session.IsOpen())
		for (const int seat : g_online.session.DropSlowSpectators(GetTickCount64())) Log("net: seat %d (a spectator) is too slow, let go", seat);
	ReportOnlineTotals();
	// No netplay for it (no seat, no plan, no session, or a fighter lost): the rest of the battle is this machine's.
	if (g_online.failed || !g_netBattle) return GameUpdate(systemPtr);
	// Until the first FIGHT, local on zero pads as the legacy pair: every member reaches FIGHT on the same frame, and
	// the session synchronises meanwhile.
	if (!g_netFought && !(g_netFought = g_introLock == 0 && RoundRunning(system))) {
		if (g_online.session.IsOpen()) GgpoIdle(g_ggpo);
		g_ggpoPads = {};
		g_ggpoInject = true;
		const int result = NetSimUpdate(systemPtr);
		g_ggpoInject = false;
		SyncSounds();
		return result;
	}
	if (!g_online.session.IsOpen()) {
		// FIGHT has come, the plan has not: hold the frame for it (it decides within SlotMap's 5 s).
		g_netHeldAt = GetTickCount();
		g_netStalled = true;
		if (g_netStalls++ % 300 == 0) Log("net: holding frame for the battle plan (%d holds)", g_netStalls);
		return 0;
	}
	const auto start = std::chrono::steady_clock::now();
	int result = NetplayFrame(systemPtr);
	// A spectator far behind the host plays a second frame this update until it has caught up.
	for (int extra = net::SpectatorFramesThisUpdate(g_online.session.Spectating() ? g_online.session.SpectatorBacklog() : 0) - 1;
	     extra > 0 && g_online.Open() && !g_online.Finished() && !g_netStalled; --extra)
		result = NetplayFrame(systemPtr);
	g_netWindow.Frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	return result;
}

extern bool g_roomOpen;

// The exe's .data section, to find globals that a restore leaves as the later frame had them.
std::pair<BYTE*, size_t> ExeData() {
	auto* base = reinterpret_cast<BYTE*>(GetModuleHandleA(nullptr));
	auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
	auto* sec = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
		if (!memcmp(sec[i].Name, ".data", 6)) return {base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize};
	return {};
}

// Lab: the fighter components that have no memento, by their getters (stdcall
// getter(shared_ptr* out, actor)): Location, Visual, GroundTouch, Sight, Gadget,
// Secondary, SecondaryForce.
std::vector<std::pair<const char*, BYTE*>> LabComponents(const System& system) {
	static const uintptr_t kSteam[] = {0x5074C0, 0x4A0560, 0x47ECD0, 0x47ED90, 0x47E790, 0x47EC10, 0x47EE50};
	static const uintptr_t kCommunity[] = {0x481350, 0x4D50C0, 0x47F090, 0x47F150, 0x47ECD0, 0x47EFD0, 0x47F210};
	static const char* kNames[] = {"Location", "Visual", "GroundTouch", "Sight", "Gadget", "Secondary", "SecondaryForce"};
	const uintptr_t* getters = strcmp(g_build->name, "Steam") ? kCommunity : kSteam;
	std::vector<std::pair<const char*, BYTE*>> out;
	for (const auto& st : system.SaveStates()) {
		if (*static_cast<uintptr_t*>(st.object) != Rebase(g_build->charaActorVftable)) continue;
		for (int i = 0; i < 7; ++i) {
			void* ptr[2] = {};
			reinterpret_cast<void*(__stdcall*)(void**, void*)>(Rebase(getters[i]))(ptr, st.object); // ponytail: leaks one ref, lab only
			if (ptr[0]) out.push_back({kNames[i], static_cast<BYTE*>(ptr[0])});
		}
	}
	return out;
}

// Lab: each projectile's and fighter's actor timer block (net/ActorTimers.hxx), the regions ForEachExtra saves for
// them, to compare a replay with the live run (the gameplay checksum does not hash them).
using LabTimers = std::vector<std::pair<void*, std::vector<BYTE>>>;
LabTimers LabActorTimers(System& system) {
	LabTimers out;
	system.ForEachObject([&](void* object) {
		const char* name = ClassName(object);
		if (!strstr(name, "?AVActor@Detail@Projectile@Battle") && !strstr(name, "?AVActor@Detail@Chara@Battle")) return;
		const BYTE* p = static_cast<BYTE*>(object);
		out.push_back({object, {p + net::kActorTimersBegin, p + net::kActorTimersEnd}});
	});
	return out;
}

std::string LabTimerDiff(const LabTimers& live, const LabTimers& replayed) {
	std::string out;
	for (size_t i = 0; i < live.size() && i < replayed.size(); ++i) {
		if (live[i].first != replayed[i].first || live[i].second == replayed[i].second) continue;
		out += std::string(" ") + ClassName(live[i].first);
		for (size_t o = 0; o + 4 <= live[i].second.size(); o += 4)
			if (memcmp(&live[i].second[o], &replayed[i].second[o], 4)) {
				char word[48];
				sprintf_s(word, " +%zx %08lx/%08lx", net::kActorTimersBegin + o, *reinterpret_cast<const DWORD*>(&live[i].second[o]),
				          *reinterpret_cast<const DWORD*>(&replayed[i].second[o]));
				out += word;
			}
	}
	return out;
}

using LabInputs = std::array<std::array<DWORD, 2>, 128>;      // the lab's pads by frame
using LabStates = std::array<std::vector<System::ObjectState>, 64>; // its live state after each frame's update

// SFXT_LAB_KO=<n>,<m> (lab only): m frames after each KO, replay from n frames before it with one slot's input
// predicted (its last value held) over the n frames up to the KO, which mode 1 never corrects (BATTLE_INPUT §5: a
// rollback is requested only in mode 2), and log every hashed byte each of p0/p1 changes against the faithful replay
// (truth). Truth runs last, so the battle goes on as it was. The replays record no mementos, so the rings the regular
// checks restore from stay the live ones. Two more variants, the global seeds moved after the KO and the sim at D3D9's
// 24-bit x87 precision, ran on the test PC (ko2, ko4) and changed nothing, so they were removed.
void LabKoProbe(const System& system, void* systemPtr, int frame, int depth, bool fightBefore, const LabInputs& inputs,
                const LabStates& live) {
	static int koAt = -1;
	if (frame == 0) koAt = -1; // a new battle
	static const auto koProbe = [] {
		std::pair<int, int> p{0, 0};
		if (const char* v = getenv("SFXT_LAB_KO")) {
			p = {8, 10};
			sscanf_s(v, "%d,%d", &p.first, &p.second);
		}
		return p;
	}();
	if (koProbe.first <= 0) return;
	if (fightBefore && !InFight(systemPtr)) koAt = frame; // the KO switches the scene from Fight to Finish
	if (koAt < 0 || frame != koAt + koProbe.second || koAt - koProbe.first <= depth) return;
	const int from = koAt - koProbe.first + 1, to = frame;
	auto replay = [&](int predicted) {
		RestoreFrame(static_cast<DWORD>(from));
		for (int f = from; f <= to; ++f) {
			auto pads = inputs[f % inputs.size()];
			if (predicted >= 0 && f <= koAt) pads[predicted] = inputs[(from - 1) % inputs.size()][predicted];
			g_ggpoPads = {pads[0], pads[1], 0, 0};
			g_ggpoInject = g_resimulating = true;
			NetSimUpdate(systemPtr);
			g_ggpoInject = g_resimulating = false;
		}
		return system.GameplayStates();
	};
	auto diff = [&](const char* what, const std::vector<System::ObjectState>& a, const std::vector<System::ObjectState>& b) {
		int objects = 0, outside = 0; // outside: objects that differ in bytes the native sums hash
		for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
			const auto& x = a[i].bytes;
			const auto& y = b[i].bytes;
			std::string runs;
			int bytes = 0, shown = 0;
			size_t cb = 0, ce = 0;
			const bool command = FighterComponentRange(a[i].object, kFighterCommandComponent, cb, ce);
			bool hashed = false;
			for (size_t o = 0; o < x.size() && o < y.size(); ++o) {
				if (x[o] == y[o]) continue;
				size_t e = o;
				for (size_t k = o + 1; k < x.size() && k < y.size() && k < e + 8; ++k)
					if (x[k] != y[k]) e = k;
				for (size_t k = o; k <= e; ++k)
					if (x[k] != y[k]) {
						++bytes;
						if (!command || k < cb || k >= ce) hashed = true;
					}
				if (shown++ < 24) {
					char run[48];
					sprintf_s(run, " +%zx..%zx", o, e);
					runs += run;
				}
				o = e;
			}
			if (!bytes && x.size() == y.size()) continue;
			++objects;
			outside += hashed || x.size() != y.size();
			Log("lab: ko %s: %s #%zu size %zu, %d bytes in %d runs:%s", what, ClassName(a[i].object), i, x.size(), bytes, shown, runs.c_str());
		}
		if (a.size() != b.size()) Log("lab: ko %s: object count %zu vs %zu", what, a.size(), b.size());
		Log("lab: ko %s: %d objects differ from the truth, %d outside the fighters' Command::Component (native sums)", what, objects,
		    outside);
	};
	Log("lab: ko at frame %d: replays %d..%d", koAt, from, to);
	const auto p0 = replay(0), p1 = replay(1);
	const auto truth = replay(-1);
	diff("truth vs live", live[frame % live.size()], truth);
	diff("p0", truth, p0);
	diff("p1", truth, p1);
	for (size_t i = 0; i < truth.size(); ++i) { // where each fighter's component mementos sit in its bytes
		std::string ranges;
		for (int k = 0; k < kFighterComponents; ++k) {
			size_t b = 0, e = 0;
			char r[40];
			if (FighterComponentRange(truth[i].object, k, b, e)) sprintf_s(r, " %d:+%zx..%zx", k, b, e);
			else sprintf_s(r, " %d:-", k);
			ranges += r;
		}
		if (ranges.find('+') != std::string::npos) Log("lab: ko fighter #%zu components%s", i, ranges.c_str());
	}
	koAt = -1;
}

int LabFrameStep(void* systemPtr, int depth) {
	System system(systemPtr);
	if (static int calls; ++calls % 300 == 0) { // where a stalled lab is
		auto* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(systemPtr) + 0x24);
		void* state = machine ? *reinterpret_cast<void**>(machine + 0x20) : nullptr;
		DWORD finish = ~0u;
		for (const auto& [object, time] : g_actionComponents)
			if (*static_cast<uintptr_t*>(object) == Rebase(g_build->timeDirectorVftable) && time) finish = *reinterpret_cast<DWORD*>(time + kFinishReason);
		Log("lab: status call %d, scene %s, pending %lu, running %d, fought %d, finish reason %lx, g_frame %d", calls, state ? ClassName(state) : "-",
		    machine ? *reinterpret_cast<DWORD*>(machine + 0x38) : 0, RoundRunning(system), g_netFought, finish, g_frame);
	}
	if (!g_netFought && !(g_netFought = g_introLock == 0 && RoundRunning(system))) {
		g_ggpoPads = {};
		g_ggpoInject = true;
		int result = NetSimUpdate(systemPtr);
		g_ggpoInject = false;
		return result;
	}
	static int frame, checks, failed;
	static LabInputs inputs;
	static LabStates live; // state after each frame's update
	static std::array<unsigned, 64> liveSums;
	// The sim stream after each live frame: the two-PC sums hash it (WithSimRng), the gameplay checksum below does not,
	// so a replay whose stream differs from the live run's is checked on its own. Captured at the same point as the
	// replay's (right after NetSimUpdate); both start from the stream GgpoSave kept for the frame (before its update).
	static std::array<DWORD, 64> liveRngs;
	static int rngFailed;
	// Info only: EmEffect's seed (not in the sim stream, drawn by another thread too), as the live run and the replay
	// leave it.
	static std::array<DWORD, 64> liveEffect;
	static int effectDiffers;
	const DWORD* effectSeed = reinterpret_cast<const DWORD*>(Rebase(g_build->globalRngSeeds[1]));
	if (g_frame == 0) frame = 0; // a new battle
	g_frame = 1;
	auto save = [](int f) {
		unsigned char* buffer;
		int len, sum;
		GgpoSave(&buffer, &len, &sum, f);
		GgpoFree(buffer);
	};
	// SFXT_LAB_RECORD=1: an offline battle records no replay, so each running round's recording is started here as the
	// Replay director does on "Ready" in an online one (C 0x81E150: zero its counters, ReplayIO vf6 {0 record, slot
	// mask, round}), before the frame is saved. The Finish frame stops it as online. The rollbacks then exercise the
	// recorder (its state, streams and the counters) as a two-machine battle does.
	static const bool labRecord = getenv("SFXT_LAB_RECORD") != nullptr;
	if (BYTE* io = labRecord && InFight(systemPtr) && RoundRunning(system) ? ReplayIo() : nullptr) {
		if (!*reinterpret_cast<DWORD*>(io + kReplaySlots + kReplayState)) {
			static DWORD round;
			const DWORD command[3] = {0, 0xF, round++ % kReplayRounds};
			reinterpret_cast<void(__thiscall*)(BYTE*, const DWORD*)>((*reinterpret_cast<void***>(io))[6])(io, command);
			system.ForEachObject([&](void* object) {
				if (IsReplayDirector(object)) memset(static_cast<BYTE*>(object) + kReplayCounters, 0, kReplayCountersSize);
			});
			Log("lab: recording round %lu from frame %d:%s", command[2], frame, ReplayRecorderState(system).c_str());
		}
	}
	save(frame);
	static BYTE* clock; // what Time::Director's vf9 advances its timers in: (director+0x4C)->vf[13]
	if (!clock) {
		for (const auto& st : system.SaveStates()) {
			if (*static_cast<uintptr_t*>(st.object) != Rebase(g_build->timeDirectorVftable)) continue;
			void* owner = *reinterpret_cast<void**>(static_cast<BYTE*>(st.object) + 0x4C);
			Log("lab: time director %p, +4c %p +50 %p, owner class %s", st.object, owner, *reinterpret_cast<void**>(static_cast<BYTE*>(st.object) + 0x50), ClassName(owner));
			void* out[2] = {};
			reinterpret_cast<void(__thiscall*)(void*, void**)>((*static_cast<void***>(owner))[13])(owner, out); // ponytail: leaks one ref, lab only
			clock = static_cast<BYTE*>(out[0]);
			Log("lab: clock %p %p (system %p)", out[0], out[1], systemPtr);
		}
	}
	// .data and the clock, at the start of the next check's restored frame
	static std::vector<BYTE> data;
	const auto [dataPtr, dataSize] = ExeData();
	constexpr size_t kSystemSize = 0x200;
	auto memory = [&, dataPtr = dataPtr, dataSize = dataSize] {
		std::vector<BYTE> m(dataPtr, dataPtr + dataSize);
		m.insert(m.end(), clock, clock + kSystemSize);
		return m;
	};
	constexpr size_t kComponentSize = 0x200;
	static std::vector<std::pair<const char*, BYTE*>> components;
	static std::vector<std::vector<BYTE>> componentData;
	if (frame == 0 || components.empty()) {
		components = LabComponents(system);
		DWORD addresses[4] = {};
		int n = 0;
		system.ForEachObject([&](void* o) {
			if (!n && strstr(ClassName(o), "Director@Time@Battle")) {
				void* owner = *reinterpret_cast<void**>(static_cast<BYTE*>(o) + 0x4C);
				void* out[2] = {};
				reinterpret_cast<void(__thiscall*)(void*, void**)>((*static_cast<void***>(owner))[13])(owner, out);
				addresses[n++] = reinterpret_cast<DWORD>(out[0]) + 0x198; // state +0x14..+0x17
			}
		});
		addresses[1] = addresses[2] = addresses[3] = addresses[0];
		if ((g_watchRng = getenv("SFXT_LAB_WATCH_RNG") != nullptr)) {
			g_labThread = GetCurrentThreadId();
			addresses[0] = static_cast<DWORD>(Rebase(g_build->globalRngSeeds[0]));
			addresses[1] = addresses[2] = addresses[3] = static_cast<DWORD>(Rebase(g_build->globalRngSeeds[1]));
		}
		WatchAddresses(addresses);
		Log("lab: tracing writes to fighters +watch: %08lx %08lx %08lx %08lx", addresses[0], addresses[1], addresses[2], addresses[3]);
	}
	static std::array<std::vector<TraceWrite>, 64> liveTrace;
	// The stage origin the fighters' positions are relative to: Field actor vf[19].
	static void* field;
	if (frame == 0) {
		field = nullptr;
		system.ForEachObject([&](void* o) { if (!field && strstr(ClassName(o), "Actor@Detail@Field@Battle")) field = o; });
	}
	auto origin = [&] {
		std::array<float, 4> v{};
		if (field) memcpy(v.data(), reinterpret_cast<float*(__thiscall*)(void*)>((*static_cast<void***>(field))[19])(field), 16);
		return v;
	};
	static std::array<std::array<float, 4>, 64> liveOrigin;
	// The origin's inputs (Coordinator writer, Community 0x8B3D50): list order, and per actor +0xD10 +0xD14 +0x1BCC +0x1BF4.
	auto originInputs = [&] {
		std::string out;
		system.ForEachObject([&](void* o) {
			if (!strstr(ClassName(o), "Coordinator@Detail@Chara@Battle")) return;
			auto* c = static_cast<BYTE*>(o);
			char buf[96];
			sprintf_s(buf, " coord94=%08lx a4=%08lx f6c=%08lx f70=%08lx list:", *reinterpret_cast<DWORD*>(c + 0x94), *reinterpret_cast<DWORD*>(c + 0xA4),
			          *reinterpret_cast<DWORD*>(c + 0x6C), *reinterpret_cast<DWORD*>(c + 0x70));
			out += buf;
			for (auto** a = *reinterpret_cast<BYTE***>(c + 0x78); a && a < *reinterpret_cast<BYTE***>(c + 0x7C); a += 2) {
				sprintf_s(buf, " [%p %08lx %08lx %lx %lx]", *a, *reinterpret_cast<DWORD*>(*a + 0xD10), *reinterpret_cast<DWORD*>(*a + 0xD14),
				          *reinterpret_cast<DWORD*>(*a + 0x1BCC), *reinterpret_cast<DWORD*>(*a + 0x1BF4));
				out += buf;
			}
		});
		return out;
	};
	static std::array<std::string, 64> liveInputs;
	static std::array<std::vector<System::ObjectState>, 64> liveRaw; // unfiltered, to see the pose block
	if ((frame + depth - 1) % 10 == 0) {
		data = memory();
		componentData.clear();
		for (const auto& c : components) componentData.emplace_back(c.second, c.second + kComponentSize);
	}
	const bool running = RoundRunning(system);
	const bool fightBefore = InFight(systemPtr);
	inputs[frame % inputs.size()] = {running ? BotPads(0) : 0, running ? BotPads(1) : 0};
	g_ggpoPads = {inputs[frame % inputs.size()][0], inputs[frame % inputs.size()][1], 0, 0};
	g_ggpoInject = true;
	g_trace.clear();
	g_tracing = true;
	g_projFrame = static_cast<DWORD>(frame);
	int result = NetSimUpdate(systemPtr);
	InstallProjLog(system);
	g_tracing = false;
	liveTrace[frame % live.size()] = g_trace;
	liveOrigin[frame % live.size()] = origin();
	liveInputs[frame % live.size()] = originInputs();
	liveRaw[frame % live.size()] = system.SaveStates();
	g_ggpoInject = false;
	live[frame % live.size()] = system.GameplayStates();
	liveSums[frame % live.size()] = system.GameplayChecksum();
	liveRngs[frame % live.size()] = g_simRng;
	liveEffect[frame % live.size()] = *effectSeed;
	LabKoProbe(system, systemPtr, frame, depth, fightBefore, inputs, live);
	auto scene = [&] {
		auto* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(systemPtr) + 0x24);
		void* state = machine ? *reinterpret_cast<void**>(machine + 0x20) : nullptr;
		return state ? ClassName(state) : "-";
	};
	static std::array<const char*, 64> liveScene;
	liveScene[frame % live.size()] = scene();
	const char* then = liveScene[(frame - depth + 1 + live.size()) % live.size()];
	const bool settled = then && !strstr(then, "?AVFight@Main@Flow") && !InFight(systemPtr); // as GgpoLoad skips
	// as GgpoLoad starts; a Fight that began within this very frame has no saved start to check
	const int start = static_cast<int>(FirstFightFrame(static_cast<DWORD>(frame - depth + 1), static_cast<DWORD>(frame)));
	static const int every = getenv("SFXT_LAB_EVERY") ? atoi(getenv("SFXT_LAB_EVERY")) : 10; // frames between checks
	if (frame > depth && frame % every == 0 && !settled && g_inFightRing[start % g_inFightRing.size()]) {
		const unsigned liveSum = system.GameplayChecksum();
		auto expected = system.SaveStates();
		const std::string liveRecorder = ReplayRecorderState(system);
		const auto liveTimers = LabActorTimers(system);
		RestoreFrame(static_cast<DWORD>(start));
		// SFXT_LAB_MISPREDICT=1: as GGPO does, the frames first run on a prediction (P2's last input held), then are
		// rolled back again and run on the real inputs; the result must still be the live run's. With SFXT_BOT's
		// specials this rolls back across projectiles the way a two-machine match does.
		static const bool mispredict = getenv("SFXT_LAB_MISPREDICT") != nullptr;
		if (mispredict) {
			const DWORD held = inputs[(start - 1 + inputs.size()) % inputs.size()][1];
			int differ = 0;
			for (int f = start; f <= frame; ++f) {
				if (f != start) save(f);
				differ += inputs[f % inputs.size()][1] != held;
				g_ggpoPads = {inputs[f % inputs.size()][0], held, 0, 0};
				g_ggpoInject = g_resimulating = true;
				g_projFrame = static_cast<DWORD>(f);
				g_projMispredict = true;
				NetSimUpdate(systemPtr);
				g_projMispredict = false;
				g_ggpoInject = g_resimulating = false;
			}
			static int mispredicted;
			if (differ && ++mispredicted % 100 == 0) Log("lab: %d checks ran on a misprediction first", mispredicted);
			RestoreFrame(static_cast<DWORD>(start));
		}
		if (getenv("SFXT_LAB_CLOCK") && data.size() == dataSize + kSystemSize) // experiment: the clock's tail past its memento window
			memcpy(clock + 0x1F4, &data[dataSize + 0x1F4], kSystemSize - 0x1F4);
		if (const char* only = getenv("SFXT_LAB_RESTORE")) // experiment: put these components back as the restored frame had them
			for (size_t i = 0; i < components.size() && i < componentData.size(); ++i)
				if (strstr(only, components[i].first)) memcpy(components[i].second, componentData[i].data(), kComponentSize);
		std::string componentDiff; // dwords of each component the restore left different
		for (size_t i = 0; i < components.size() && i < componentData.size(); ++i) {
			std::string offs;
			for (size_t o = 0; o < kComponentSize; o += 4)
				if (memcmp(components[i].second + o, &componentData[i][o], 4)) offs += " +" + std::to_string(o);
			if (!offs.empty()) componentDiff += std::string("\n    ") + components[i].first + "#" + std::to_string(i / 7) + offs;
		}
		static std::set<size_t> benign; // .data bytes a restore also left different in checks that passed
		std::vector<size_t> dataDiff; // .data bytes the restore left different
		if (const auto now = memory(); now.size() == data.size())
			for (size_t o = 0; o < now.size(); ++o)
				if (now[o] != data[o]) dataDiff.push_back(o);
		int first = -1; // the first resim frame whose state differs from the live one
		int rngFirst = -1; // the first whose sim stream differs
		int effectFirst = -1; // info: the first whose EmEffect seed differs
		for (int f = start; f <= frame; ++f) {
			if (f != start) save(f);
			g_ggpoPads = {inputs[f % inputs.size()][0], inputs[f % inputs.size()][1], 0, 0};
			g_ggpoInject = g_resimulating = true;
			g_trace.clear();
			g_tracing = true;
			g_projFrame = static_cast<DWORD>(f);
			NetSimUpdate(systemPtr);
			g_tracing = false;
			g_ggpoInject = g_resimulating = false;
			if (effectFirst < 0 && *effectSeed != liveEffect[f % live.size()]) effectFirst = f;
			if (rngFirst < 0 && g_simRng != liveRngs[f % live.size()]) {
				rngFirst = f;
				Log("lab: frame %d: the sim stream after the replay differs (%d of %d checks), first at %d (restored %d): live %08lx, "
				    "replayed %08lx", frame, ++rngFailed, checks + 1, f, start, liveRngs[f % live.size()], g_simRng);
				if (g_watchRng && rngFailed <= 40) {
					auto line = [](const std::vector<TraceWrite>& t) {
						std::string out;
						char w[64];
						for (size_t k = 0; k < t.size() && k < 48; ++k)
							sprintf_s(w, " %lu:%06lx=%08lx<%06lx,%06lx,%06lx", t[k].slot, t[k].eip, t[k].value, t[k].callers[0], t[k].callers[1], t[k].callers[2]), out += w;
						return out + (t.size() > 48 ? " ..." : "");
					};
					const auto& lt = liveTrace[f % live.size()];
					Log("  rng writes live (%zu):%s", lt.size(), line(lt).c_str());
					Log("  rng writes replayed (%zu):%s", g_trace.size(), line(g_trace).c_str());
					Log("  rng writes from other threads (those alive at the battle's start): %ld (%ld while tracing)", g_offThreadWrites,
					    g_offThreadTracing);
				}
			}
			if (first < 0) {
				const bool same = system.GameplayChecksum() == liveSums[f % live.size()];
				if (!same) {
					first = f;
					Log("lab: scene at restore %s, at %d %s, running %d", liveScene[(frame - depth + 1) % live.size()], f, liveScene[f % live.size()], RoundRunning(system));
					Log("lab: first differing resim frame %d (restored %d), inputs %08lx %08lx, bot macros %d@-%d %d@-%d", f, start,
					    inputs[f % inputs.size()][0], inputs[f % inputs.size()][1], g_botMacro[0], g_botCalls[0] - g_botMacroAt[0], g_botMacro[1],
					    g_botCalls[1] - g_botMacroAt[1]);
					const bool all = g_checkAll;
					g_checkAll = true; // the states are already filtered to what the checksum hashes
					Compare(live[f % live.size()], system.GameplayStates());
					g_checkAll = all;
					const auto rva = static_cast<size_t>(dataPtr - reinterpret_cast<BYTE*>(GetModuleHandleA(nullptr)));
					std::string runs;
					for (size_t i = 0, n = 0; i < dataDiff.size() && n < 32; ++i) {
						if (benign.count(dataDiff[i])) continue;
						size_t e = i;
						while (e + 1 < dataDiff.size() && dataDiff[e + 1] < dataDiff[e] + 8) ++e;
						char run[96];
						const size_t o = dataDiff[i];
						sprintf_s(run, " %s+%zx:%zu(%02x)", o < dataSize ? "" : "clock", o < dataSize ? rva + o : o - dataSize, dataDiff[e] - o + 1, data[o]);
						runs += run;
						++n;
						i = e;
					}
					{
						const auto now = system.GameplayStates();
						const auto& was = live[f % live.size()];
						for (size_t i = 0; i < now.size() && i < was.size(); ++i) {
							if (now[i].bytes.size() < 0x20 || !strstr(ClassName(now[i].object), "Actor@Detail@Chara")) continue;
							auto fl = [](const std::vector<BYTE>& b, size_t o) { float v; memcpy(&v, &b[o], 4); return v; };
							Log("  chara %p pos live %.9g %.9g %.9g resim %.9g %.9g %.9g", now[i].object, fl(was[i].bytes, 0xC), fl(was[i].bytes, 0x10),
							    fl(was[i].bytes, 0x14), fl(now[i].bytes, 0xC), fl(now[i].bytes, 0x10), fl(now[i].bytes, 0x14));
						}
					}
					{
						const auto& lt = liveTrace[f % live.size()];
						std::string a, b;
						char w[160];
						for (size_t k = 0; k < lt.size() && k < 40; ++k) sprintf_s(w, " %06lx=%08lx", lt[k].eip, lt[k].value), a += w;
						for (size_t k = 0; k < g_trace.size() && k < 40; ++k) sprintf_s(w, " %06lx=%08lx", g_trace[k].eip, g_trace[k].value), b += w;
						const auto lo = liveOrigin[f % live.size()], ro = origin();
						Log("  origin live %.9g %.9g %.9g resim %.9g %.9g %.9g", lo[0], lo[1], lo[2], ro[0], ro[1], ro[2]);
						if (!lt.empty()) {
							const uintptr_t at = lt[0].originPtr;
							void* best = nullptr;
							system.ForEachObject([&](void* o) {
								if (reinterpret_cast<uintptr_t>(o) <= at && (!best || o > best)) best = o;
							});
							Log("  origin at %08lx = %s +%zx", at, best ? ClassName(best) : "?", best ? at - reinterpret_cast<uintptr_t>(best) : 0);
						}
						{
							const auto now = system.SaveStates();
							const auto& was = liveRaw[f % live.size()];
							for (size_t i = 0; i < now.size() && i < was.size(); ++i) {
								if (now[i].bytes.size() != was[i].bytes.size() || now[i].bytes.size() < 0x1A2C) continue;
								int n = 0, firstAt = -1;
								for (size_t o = 0x12C; o < 0x1A2C; ++o)
									if (now[i].bytes[o] != was[i].bytes[o]) firstAt = firstAt < 0 ? static_cast<int>(o) : firstAt, ++n;
								Log("  pose %s %p: %d bytes differ (first +%x)", ClassName(now[i].object), now[i].object, n, firstAt);
							}
						}
						{
							// The checksum blanks the camera and the Vfx containers (render state), but a projectile's off-screen death test
							// reads the camera: does a resim leave them different from the live run's?
							const auto now = system.SaveStates();
							const auto& was = liveRaw[f % live.size()];
							for (size_t i = 0; i < now.size() && i < was.size(); ++i) {
								const char* name = ClassName(now[i].object);
								if (!strstr(name, "Director@View") && !strstr(name, "Container@Impl@Vfx") && !strstr(name, "Camera")) continue;
								if (now[i].bytes.size() != was[i].bytes.size()) { Log("  render %s: size %zu -> %zu", name, was[i].bytes.size(), now[i].bytes.size()); continue; }
								int n = 0;
								char at[400] = "";
								for (size_t o = 0; o < now[i].bytes.size(); ++o)
									if (now[i].bytes[o] != was[i].bytes[o] && ++n <= 24) sprintf_s(at + strlen(at), sizeof(at) - strlen(at), " +%zx:%02x>%02x", o, was[i].bytes[o], now[i].bytes[o]);
								Log("  render %s (%zu bytes): %d differ%s", name, now[i].bytes.size(), n, at);
							}
						}
						Log("  origin inputs live :%s", liveInputs[f % live.size()].c_str());
						Log("  origin inputs resim:%s", originInputs().c_str());
						Log("  +0x10 writes live (%zu):%s", lt.size(), a.c_str());
						Log("  +0x10 writes resim (%zu):%s", g_trace.size(), b.c_str());
					}
					Log("lab: .data left by the restore, not seen in passing checks (%zu known):%s", benign.size(), runs.empty() ? " none" : runs.c_str());
				}
			}
		}
		++checks;
		if (effectFirst >= 0) ++effectDiffers;
		// Every projectile's and fighter's actor timers after the replay must be the live run's (net/ActorTimers.hxx).
		static int timerDiffs;
		if (const std::string diff = LabTimerDiff(liveTimers, LabActorTimers(system)); !diff.empty())
			Log("lab: frame %d: actor timers after the replay differ (%d):%s", frame, ++timerDiffs, diff.c_str());
		// The recorder after the replay must be where the live run left it (each slot's state, round and frames).
		static int recorderDiffs;
		if (const std::string resimRecorder = ReplayRecorderState(system); resimRecorder != liveRecorder)
			Log("lab: frame %d: the recorder after the replay differs (%d): live%s, replayed%s", frame, ++recorderDiffs, liveRecorder.c_str(),
			    resimRecorder.c_str());
		if (first >= 0 || checks % 50 == 0) Log("lab: components a restore left different (%s):%s", first >= 0 ? "failing" : "passing", componentDiff.empty() ? " none" : componentDiff.c_str());
		if (first >= 0 || checks % 50 == 0 || !InFight(systemPtr)) Log("lab: replay recorder at frame %d:%s", frame, ReplayRecorderState(system).c_str());
		if (first < 0) benign.insert(dataDiff.begin(), dataDiff.end());
		if (checks == 300) {
			std::string sys;
			for (size_t b : benign)
				if (b >= dataSize) sys += " +" + std::to_string(b - dataSize);
			Log("lab: clock bytes a restore always leaves different:%s", sys.c_str());
		}
		if (system.GameplayChecksum() != liveSum) {
			Log("lab: frame %d resim of %d frames differs (%d of %d checks)", frame, depth, ++failed, checks);
		} else if (checks % 100 == 0) {
			Log("lab: frame %d, %d checks, %d differ, %d sim streams differ (info: %d EmEffect seeds differ)", frame, checks, failed, rngFailed,
			    effectDiffers);
			if (g_watchRng) {
				std::string off;
				char w[32];
				for (LONG k = 0; k < g_offThreadWrites && k < 64; ++k) sprintf_s(w, " %06lx@%lu", g_offThreadEip[k], g_offThreadId[k]), off += w;
				Log("lab: rng writes from other threads (those alive at the battle's start): %ld (%ld while tracing):%s", g_offThreadWrites,
				    g_offThreadTracing, off.c_str());
			}
		}
	}
	++frame;
	return result;
}

// The lab rolls back and replays like GGPO, from its first FIGHT on: the sounds are stubbed and synced as in netplay.
int LabFrame(void* systemPtr, int depth) {
	const int result = LabFrameStep(systemPtr, depth);
	SyncSounds();
	return result;
}

void OpenSession(bool host); // with StartNetplay below
void __cdecl PurecallLogger();
bool g_netHost;


// The first place the exe's code matches the pattern (-1: any byte), and how many places do: a patch wants exactly one.
BYTE* FindCode(const short* pattern, size_t n, int& matches) {
	const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
	const auto* section = IMAGE_FIRST_SECTION(nt);
	BYTE* found = nullptr;
	matches = 0;
	for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
		if (!(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
		const BYTE* begin = image + section[i].VirtualAddress;
		const size_t size = section[i].Misc.VirtualSize;
		for (size_t o = 0; o + n <= size; ++o) {
			size_t k = 0;
			while (k < n && (pattern[k] < 0 || begin[o + k] == pattern[k])) ++k;
			if (k == n && !matches++) found = const_cast<BYTE*>(begin + o);
		}
	}
	return found;
}

// A projectile dies when it leaves the stage bounds, which SuspendState's update (Steam 0x886F90) first narrows to the camera
// (the view struct's x at +0xA0, +/- twice a screen constant). The camera is not rolled back reproducibly (a resim leaves its
// floats a few ULP off the live run's: GameplayStates blanks Director@View for that), so a projectile at its bound died one
// frame sooner or later in a resim, and the peers' projectiles stood a frame apart (frame 880, ROLLBACK_STABILITY.md 4c).
// With the clamp skipped the bounds are the stage's alone, the same on every peer. `test eax, eax; jz skip` after the view
// struct is fetched becomes `jmp skip`. Found by its bytes (the absolute addresses are wildcards), once per process.
// SFXT_PROJ_CAMERA=1 keeps the game's own test (lab A/B).
void PatchProjectileCamera() {
	static bool done;
	if (done || getenv("SFXT_PROJ_CAMERA")) return;
	done = true;
	static const short kPattern[] = {0x85, 0xC0, 0x74, 0x42, 0xF3, 0x0F, 0x10, 0x90, 0xA0, 0x00, 0x00, 0x00, 0xA1, -1, -1, -1, -1, 0xF3, 0x0F, 0x10, 0x00, 0xF3, 0x0F, 0x59, 0x05,
	                                 -1, -1, -1, -1, 0xF3, 0x0F, 0x10, 0x5C, 0x24, 0x14, 0x0F, 0x28, 0xCA, 0xF3, 0x0F, 0x5C, 0xC8, 0x0F, 0x2F, 0xD9, 0x77, 0x06};
	int matches = 0;
	BYTE* found = FindCode(kPattern, std::size(kPattern), matches);
	if (matches != 1) {
		Log("projectile camera test: %d matches, left as the game has it", matches);
		return;
	}
	DWORD old;
	VirtualProtect(found + 2, 1, PAGE_EXECUTE_READWRITE, &old);
	found[2] = 0xEB;
	VirtualProtect(found + 2, 1, old, &old);
	FlushInstructionCache(GetCurrentProcess(), found + 2, 1);
	Log("projectile camera test: skipped (patched at %p)", found + 2);
}

// The stage's and the fighters' Eva effects (sparks, dust, auras, the crowd) are ticked by the sim: every update sets each
// effect's transform and steps its emitters (Steam sub_767930, the Eva effect manager's update, from Vfx's and DecorFx's
// particle components), and nothing of that is in a memento. A rollback's resim updates ticked them again, so with
// rollbacks on most frames (150 ms and up) the effects ran several times too fast: hit sparks vanished, the background
// raced (the depth-7 lab shows it at 15x). A resim now skips the tick; the frames it replays were ticked live already,
// and the next live frame moves the effect on. SFXT_EFFECT_RESIM=1 keeps the game's own behaviour (A/B).
void(__stdcall* g_effectTick)(void* effect, void* transform);
void __stdcall EffectTickHook(void* effect, void* transform) {
	if (!g_resimulating) g_effectTick(effect, transform);
}
void PatchEffectTick() {
	static bool done;
	if (done || getenv("SFXT_EFFECT_RESIM")) return;
	done = true;
	static const short kPattern[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x6A, 0xFF, 0x68, -1, -1, -1, -1, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x50, 0x81, 0xEC, 0x58, 0x01, 0x00, 0x00,
	                                 0x53, 0x56, 0x57, 0xA1, -1, -1, -1, -1, 0x33, 0xC4, 0x50, 0x8D, 0x84, 0x24, 0x68, 0x01, 0x00, 0x00, 0x64, 0xA3};
	int matches = 0;
	BYTE* found = FindCode(kPattern, std::size(kPattern), matches);
	if (matches != 1) {
		Log("effect tick: %d matches, resims tick the effects as the game does", matches);
		return;
	}
	g_effectTick = reinterpret_cast<decltype(g_effectTick)>(found);
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	const LONG attached = DetourAttach(reinterpret_cast<void**>(&g_effectTick), reinterpret_cast<void*>(&EffectTickHook));
	const LONG committed = DetourTransactionCommit();
	Log("effect tick: resims skip it (hooked at %p, attach %ld, commit %ld)", found, attached, committed);
}

// The stage's decor (Battle::Decor: the crowd, the scenery's motions and material scrolls, their reactions to the
// fighters; Battle::DecorFx: its effects) is updated by the sim with every other actor, and has no memento: a resim
// updated it again for every frame it replayed, so under constant rollbacks the background ran several times too
// fast (the depth-7 lab: ~5x). Every actor's components are updated through one shared XG::SFTK::Actor::vf1(dt); a
// resim now skips it for the decor actors only. They never enter the gameplay state (not in any memento or checksum),
// so sync is unchanged, which the lab's checks verify. SFXT_DECOR_RESIM=1 keeps the game's behaviour (A/B).
int(__fastcall* g_actorUpdate)(void* actor, void*, float dt);
int __fastcall ActorUpdateHook(void* actor, void* edx, float dt) {
	if (g_resimulating) {
		static std::unordered_map<void*, bool> decor; // by vftable: the sim thread's only
		void* vftable = *static_cast<void**>(actor);
		auto it = decor.find(vftable);
		if (it == decor.end()) it = decor.emplace(vftable, strstr(ClassName(actor), "Decor") && strstr(ClassName(actor), "@Battle@SFTK")).first;
		if (it->second) return 0;
	}
	return g_actorUpdate(actor, edx, dt);
}
void PatchDecorResim() {
	static bool done;
	if (done || getenv("SFXT_DECOR_RESIM")) return;
	done = true;
	static const short kPattern[] = {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57, 0x8B, 0xD9, 0x8B, 0x7B, 0x3C, 0x2B, 0x7B, 0x38, 0x33, 0xF6, 0xC1, 0xFF, 0x03, 0x85, 0xFF, 0x74, 0x1D, 0x8B, 0x43, 0x38,
	                                 0x8B, 0x0C, 0xF0, 0x8B, 0x11, 0xF3, 0x0F, 0x10, 0x45, 0x08, 0x8B, 0x42, 0x0C, 0x51, 0xF3, 0x0F, 0x11, 0x04, 0x24, 0xFF, 0xD0, 0x46, 0x3B, 0xF7, 0x72, 0xE3};
	int matches = 0;
	BYTE* found = FindCode(kPattern, std::size(kPattern), matches);
	if (matches != 1) {
		Log("decor resim: %d matches, resims update the decor as the game does", matches);
		return;
	}
	g_actorUpdate = reinterpret_cast<decltype(g_actorUpdate)>(found);
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	const LONG attached = DetourAttach(reinterpret_cast<void**>(&g_actorUpdate), reinterpret_cast<void*>(&ActorUpdateHook));
	const LONG committed = DetourTransactionCommit();
	Log("decor resim: skipped (actor update hooked at %p, attach %ld, commit %ld)", found, attached, committed);
}

int Update(void* systemPtr) {
	if (!g_gameThread)
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_gameThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
	InterlockedIncrement(&g_updates);
	static const bool lab = getenv("SFXT_LAB") != nullptr;
	const bool onlineNew = OnlineBattleStep(systemPtr); // SC2: an online battle under the override began its netplay
	g_hudStepped = g_stress || g_watch || g_ggpoWindow || g_netMode || g_ggpo || lab || g_online.active;
	if (!g_hudStepped) {
		if (g_hud) { // the stepped battle's cockpit goes with it; its next battle may be one the sidecar does not step
			g_hud = nullptr;
			g_hudSaved.reset();
		}
		return GameUpdate(systemPtr);
	}
	System system(systemPtr);
	const bool forced = TakeForcedBattle();
	// A rematch runs on the same System: a new online battle starts over as a new System does.
	if (systemPtr != g_system || forced || onlineNew) {
		g_system = systemPtr;
		g_frame = 0;
		g_inputs.clear();
		g_extraState.clear();
		g_actionComponents.clear();
		g_fighterOrder.clear();
		g_voiceComponents.clear();
		guests::BattleReset();
		g_timeState = nullptr;
		g_teamStartTaken = false;
		g_hud = nullptr;
		g_hudSaved.reset();
		ResetSounds();
		g_padInput = nullptr; // a new battle has a new input object
		g_introLock = kIntroFrames;
		g_prevRingValid = 0;
		g_inputCursor = 0;
		g_inputAtFrame.assign(1, 0);
		g_stats = {};
		g_netRound = 0;
		g_netFought = false;
		g_netBattle = forced || onlineNew;
		if (g_netBattle) LogBattleLoadouts(systemPtr);
		if (g_netBattle) PatchProjectileCamera();
		// Both peers enter the room's match with the overlay closed and the menu pads live,
		// whatever F10 state each player left it in.
		// Also after the old session timed out: a peer that loads first has already left it.
		if (forced && g_ggpo) OpenSession(g_netHost); // g_netBattleNo: the room's match (NetSetBattle)
		if (forced && g_roomOpen) {
			HoldMenuPads(g_roomOpen = false);
			Log("room: overlay closed for the match");
		}
		// Set here, after the CRT's own startup has written it.
		*reinterpret_cast<void**>(Rebase(g_build->purecallHandler)) = EncodePointer(reinterpret_cast<void*>(PurecallLogger));
		Log("battle System %p%s", systemPtr, forced ? " (room match)" : onlineNew ? " (online battle, GGPO)" : "");
		if (g_watch) {
			BYTE* fighter = nullptr;
			system.ForEachObject([&](void* object) {
				if (!fighter && reinterpret_cast<uintptr_t>(*static_cast<void**>(object)) == Rebase(g_build->charaActorVftable)) {
					fighter = static_cast<BYTE*>(object);
				}
			});
			if (fighter) Watch(fighter);
		}
	}
	// Re-arm the intro lock when the rings wipe (a round is restarting), and count it down.
	DWORD ringValid = system.RingValidCount();
	if (ringValid + 4 < g_prevRingValid) {
		g_introLock = kIntroFrames;
		++g_netRound;
	}
	g_prevRingValid = ringValid;
	if (g_introLock > 0) --g_introLock;

	if (g_online.active) return OnlineNetUpdate(systemPtr, system);
	if (g_netMode && g_ggpo && g_netBattle) {
		// Until the first FIGHT the round flow waits on the fighters' intro animation,
		// whose pose a resim does not reproduce, so a rollback there can shift FIGHT by a
		// frame on one peer. Inputs do nothing before FIGHT, so both peers sim it locally
		// on zero pads, and both reach FIGHT on the same frame. Every later round end and
		// intro runs under GGPO (see NetplayFrame: no pads outside a running round).
		if (!g_netFought && !(g_netFought = g_introLock == 0 && RoundRunning(system))) {
			g_ggpoPads = {};
			g_ggpoInject = true;
			const int result = NetSimUpdate(systemPtr);
			g_ggpoInject = false;
			SyncSounds();
			return result;
		}
		const auto start = std::chrono::steady_clock::now();
		int result = NetplayFrame(systemPtr);
		g_netWindow.Frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
		return result;
	}
	// SFXT_LAB=N (one machine, a forced all-human Versus with SFXT_BOT): the netplay sim
	// path with the bot on both pads; every 10th frame, roll back N frames and resim them,
	// and log when the gameplay checksum differs from the live result.
	if (lab && g_netBattle) return LabFrame(systemPtr, atoi(getenv("SFXT_LAB")));
	if (g_ggpoWindow) {
		// SyncTest asserts on any non-reproducing frame, and the intro/round-start
		// transients legitimately are, so only run it once past the intro.
		if (g_introLock > 0) return GameUpdate(systemPtr);
		if (!g_ggpo) StartGgpo();
		return GgpoFrame(systemPtr);
	}
	if (!g_stress) return GameUpdate(systemPtr);
	system.RecordAll(++g_frame); // harmless: recording never rewinds the flow
	system.SnapshotRng(g_frame);
	RecordExtra(system, g_frame);
	g_inputAtFrame.resize(g_frame + 1);
	g_inputAtFrame[g_frame] = g_inputCursor;
	int result = GameUpdate(systemPtr);
	if (!g_introLock && g_frame > static_cast<DWORD>(g_stress) && g_frame % g_stress == 0) StressCheck(system, g_frame);
	return result;
}

// The battle flow scene's class (FlowScene's RTTI name), null without one.
const char* SceneName(void* systemPtr) {
	void* s = FlowScene(systemPtr);
	return s ? ClassName(s) : nullptr;
}

int __fastcall UpdateHook(void* systemPtr, void* /*edx*/) {
	hitch::UpdateBegin(systemPtr); // logs the frame before this one when it was slow
	InterlockedExchange(&g_inUpdate, 1);
	online::BeforeUpdate(systemPtr);
	const int result = Update(systemPtr);
	online::AfterUpdate(systemPtr);
	InterlockedExchange(&g_inUpdate, 0);
	hitch::UpdateEnd(g_online.active ? g_online.number : 0, g_netMode ? g_simFrame : -1,
	                 hitch::On() ? SceneName(systemPtr) : nullptr); // the RTTI walk only when a line can use it
	return result;
}

// Overlay: Direct3DCreate9 -> IDirect3D9::CreateDevice -> the device's Present
// (draws the stats with ImGui just before the frame is shown) and Reset.
using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                  IDirect3DDevice9**);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
Create9Fn g_create9;
CreateDeviceFn g_createDevice;
PresentFn g_present;
ResetFn g_reset;
IDirect3DDevice9* g_overlayDevice;
IDirect3DDevice9* g_device; // the game's newest device, a reference held (FrameEndHook draws on it when Present passes us by)
void* g_presentEntry;       // d3d9's Present as found, before the detour: its first bytes say who hooks it now
unsigned g_presents;        // the device's Present calls through PresentHook

// Netplay menu (F9 toggles it). A room is a direct GGPO match for rollback
// testing; the transport (direct UDP now, the sf4-net Iroh bridge later) only
// changes where the remote endpoint comes from. (ImGui_ImplWin32_WndProcHandler
// is declared at global scope by imgui_impl_win32.h.)
HWND g_gameWindow;
WNDPROC g_origWndProc;
bool g_menuOpen;
// The room screen (F10): RoomOverlay over the game.
bool g_roomOpen;

void OpenRoom() {
	if (g_roomOpen) return;
	HoldMenuPads(g_roomOpen = true);
	Log("room: overlay open");
}

LRESULT CALLBACK WndProcHook(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
	if (msg == WM_KEYDOWN && w == VK_F9) g_menuOpen = !g_menuOpen;
	if (msg == WM_KEYDOWN && w == VK_F8 && !(l & 0x40000000)) g_screen.shown = !g_screen.shown;
	// The game's menus see no buttons while the room is open.
	// F10 is a system key (WM_SYSKEYDOWN, the menu-bar key): swallow it so Windows
	// does not enter menu mode.
	if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && w == VK_F10) {
		if (msg == WM_SYSKEYDOWN && !(l & 0x40000000)) {
			g_roomOpen = !g_roomOpen;
			HoldMenuPads(g_roomOpen || MatchResultPending());
			Log("room: overlay %s (F10), %u presents so far", g_roomOpen ? "open" : "closed", g_presents);
		}
		return 0;
	}
	// Feed ImGui only while the menu or the room is open, so normal play keeps every input.
	const bool open = g_menuOpen || g_roomOpen;
	if (open && ::ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) return 1;
	// B164: key-ups reach the game even while open. Its keyboard is fed by these messages: an Enter that opened the room
	// would otherwise stay held in the game after the overlay closed, and HoldMenuPads then holds the menus until every
	// pad is released (a dead keyboard). A key-up only releases; ImGui has had it above.
	if (open && (msg == WM_KEYDOWN || msg == WM_CHAR || (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST))) return 0;
	return CallWindowProcW(g_origWndProc, hwnd, msg, w, l);
}

void StartNetplay(bool host); // defined with the GGPO session below

// Room test controls until the room screen (RoomOverlay) lands: the same actions.
void DrawRoomDebug() {
	ImGui::Separator();
	ImGui::TextUnformatted("Room (phase 1)");
	ui::RoomView view = RoomViewNow();
	std::vector<ui::Action> actions;
	static char ticket[128], point[8] = "RYU", partner[8] = "KEN", stage[8] = "UWZ";
	if (view.ticket.empty() && !view.isHost) {
		if (ImGui::Button("Host room")) actions.push_back({ui::Action::Kind::CopyTicket});
		ImGui::InputText("join ticket", ticket, sizeof ticket);
		if (ImGui::Button("Join room")) {
			ui::Action join{ui::Action::Kind::PasteTicket};
			join.text = ticket;
			actions.push_back(join);
		}
	} else {
		if (view.isHost) {
			ImGui::Text("ticket %s", view.ticket.c_str());
			if (ImGui::Button("Copy ticket")) ImGui::SetClipboardText(view.ticket.c_str());
		}
		ImGui::InputText("point", point, sizeof point);
		ImGui::InputText("partner", partner, sizeof partner);
		if (ImGui::Button("Set team")) {
			ui::Action pick{ui::Action::Kind::SetPick};
			pick.pick.team[0].chara = point;
			pick.pick.team[1].chara = partner;
			actions.push_back(pick);
		}
		if (view.isHost) {
			ImGui::InputText("stage", stage, sizeof stage);
			if (ImGui::Button("Set stage")) {
				ui::Action set{ui::Action::Kind::SetStage};
				set.text = stage;
				actions.push_back(set);
			}
		}
		for (int i = 0; i < 2; ++i) {
			const ui::Seat& seat = view.seats[i];
			ImGui::Text("P%d %s%s: %s+%s %s %s", i + 1, seat.occupied ? seat.name.c_str() : "(empty)", seat.local ? " (you)" : "",
			            seat.pick.team[0].chara.c_str(), seat.pick.team[1].chara.c_str(), seat.ready ? "READY" : "", seat.mismatch.c_str());
			if (seat.local) {
				ui::Action ready{ui::Action::Kind::Ready};
				ready.ready = !seat.ready;
				if (ImGui::Button(seat.ready ? "Not ready" : "Ready")) actions.push_back(ready);
			}
		}
		ImGui::Text("stage %s", view.stage.c_str());
	}
	ImGui::TextWrapped("%s", view.status.c_str());
	RoomHandle(actions);
}

// B165: the F9 window's own Host and Join start a bridge beside the room's (a seated player drops out of the room, a
// new host can lose the port race to this PC's guest bridge) and skip the room's build check, so they are a developer's
// test only: I11 SFXT_NET_WINDOW=1 turns them on. Without it the window shows the match's figures alone.
bool NetWindowTests() {
	static const bool on = [] {
		const char* v = getenv("SFXT_NET_WINDOW");
		return v && !strcmp(v, "1");
	}();
	return on;
}

// The test match's own controls (NetWindowTests).
// The F9 test match takes the bridge over: a room this machine was in ends here, said as this machine leaving (its
// room otherwise read the bridge's end as "the host left").
void StartTestMatch(bool host) {
	roomlink::LeftHere("the F9 window started its own test match");
	StartNetplay(host);
}

void DrawNetplayTests() {
	ImGui::Checkbox("Portable (Iroh, no port forwarding)", &g_useBridge);
	ImGui::Separator();
	if (g_useBridge) {
		if (ImGui::Button("Host (P1)", {140, 0})) StartTestMatch(true);
		ImGui::SameLine();
		if (ImGui::Button("Join (P2)", {140, 0})) StartTestMatch(false);
		ImGui::TextUnformatted("Host: share this ticket. Join: paste it, then Join.");
		ImGui::InputText("ticket", g_ticket, sizeof(g_ticket));
	} else {
		ImGui::InputText("remote IP", g_remoteIp, sizeof(g_remoteIp));
		ImGui::InputInt("local port", &g_localPort);
		ImGui::InputInt("remote port", &g_remotePort);
		if (ImGui::Button("Host (P1)", {140, 0})) StartTestMatch(true);
		ImGui::SameLine();
		if (ImGui::Button("Join (P2)", {140, 0})) StartTestMatch(false);
	}
}

void DrawNetplayMenu() {
	ImGui::SetNextWindowPos({40, 40}, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize({320, 0}, ImGuiCond_FirstUseEver);
	ImGui::Begin("SFxT Netplay (F9)", &g_menuOpen, ImGuiWindowFlags_NoCollapse);
	ImGui::TextUnformatted("GGPO rollback test match");
	if (NetWindowTests()) DrawNetplayTests();
	else
		ImGui::TextWrapped("Play online in a room (F10): it checks that both games match. This window's test match is for "
		                   "development (SFXT_NET_WINDOW=1).");
	ImGui::Spacing();
	ImGui::Text("status: %s", g_netStatus);
	if (g_netMode) {
		ImGui::Text("round %lu, confirmed frame %d", g_netRound, g_netLastFrame);
		ImGui::Text("checksum %08x  (must match your peer's)", g_netLastChecksum);
		if (g_desyncFrame >= 0) ImGui::TextColored({1, 0.35f, 0.35f, 1}, "desync at frame %d (see sfxt.log)", g_desyncFrame);
		ImGui::Text("rollbacks %d, resim frames %d", g_ggpoCounts.loads, g_ggpoCounts.resims);
		ImGui::Text("held frames %d, refused rollbacks %d", g_netStalls, g_netRefused);
	}
	if (NetWindowTests()) {
		ImGui::TextDisabled("Both pick the same VS match, then play.");
		DrawRoomDebug();
	}
	ImGui::End();
}

// Start a direct-UDP GGPO match. Host is P1, join is P2 (both peers must agree),
// so the local pad always drives the right side. The remote endpoint is the other
// peer's IP:port now; the Iroh bridge will later make it 127.0.0.1:<bridge>.
// The native room: only the bridge. xlive links to it on its own, the game's online flow runs the lobby and the match,
// and no legacy GGPO pair is opened on 7000 (SC2 puts GGPO on the native battle). A joiner's ticket is in g_ticket.
void StartNativeRoom(bool host) {
	// Serialise the host-create's retry state with the render thread's PumpNativeHostRetry: StartNativeRoom runs on the
	// render thread (overlay Host/Join -> Do) but also on the boot thread (StartBootRoom, SFXT_ROOM), so the two may
	// touch g_nativeHostRetry/g_nativeHostOnOpen at once. g_onlineLock is recursive and is not held across this call.
	std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
	StopBridge();
	g_nativeHostRetry = {}; // a previous host-create's wait, if any, is abandoned with its bridge
	g_nativeHostOnOpen = nullptr;
	if (host) strcpy_s(g_ticket, ""); // the bridge prints it once its endpoint is up (ReadBridge)
	// Room to lobby (FLOW): armed where every native room starts (the overlay's Host and Join, SFXT_ROOM at boot), and
	// only once its bridge runs; a direct room or a failed spawn has no lobby to walk to. For the host the walk waits on
	// the bridge's LINK (PumpNativeHostRetry, event-driven off ReadBridge) so Present never blocks on the create.
	if (!host) {
		if (SpawnBridge(host)) { g_netStatus = "joining the room"; lobby::RoomStarted(host); }
		return;
	}
	if (!SpawnBridge(true)) return; // NoBridge etc.: SpawnBridge set the status; do not retry
	g_netStatus = "room open";
	g_nativeHostRetry.active = true;
	g_nativeHostRetry.attempt = 0;
	ArmNativeHostWait();
	g_nativeHostOnOpen = [] { lobby::RoomStarted(true); };
}

// SFXT_ROOM (I11): the room this instance opens or joins at boot, so an e2e instance is in the room before the game's
// online item is picked (D10). From a thread, not DllMain: it starts a process.
void StartBootRoom() {
	const instance::RoomSpec room = instance::BootRoom();
	switch (room.kind) {
	case instance::RoomKind::None:
	case instance::RoomKind::Invalid: return; // BootRoom logged an invalid one
	case instance::RoomKind::Hub: {
		Log("online: SFXT_ROOM=hub: the hub runs outside the game, no bridge spawned");
		// Room to lobby (FLOW) in the hub too: the hub seats each member where SFXT_SEAT asks (I1), and seat 0 is the
		// room host (kRoomHostSeat). Without a requested seat the role is unknown, so the walk is left to the player.
		char seat[8] = {};
		if (!GetEnvironmentVariableA("SFXT_SEAT", seat, sizeof seat) || !*seat) {
			Log("online: SFXT_ROOM=hub without SFXT_SEAT: no walk to the lobby (host or guest unknown)");
			return;
		}
		if (NativeRoom()) lobby::RoomStarted(!strcmp(seat, "0"));
		return;
	}
	case instance::RoomKind::Host:
	case instance::RoomKind::Join: break;
	}
	// The same rule as the room screens' (RoomLink Inputs): an outdated release opens and joins no room. The hub above
	// and the F9 test match (SFXT_NET_WINDOW=1) are lab paths and stay open (EMBER_PATCH.md "Outdated releases").
	if (const std::string data = native::DataBlock(RoomDataUpdate()); !data.empty()) {
		Log("online: SFXT_ROOM refused: %s", data.c_str());
		return;
	}
	if (!NativeRoom()) {
		Log("online: SFXT_ROOM needs Ember's xlive.dll (EmberNet) and the portable transport; no room at boot");
		return;
	}
	const bool host = room.kind == instance::RoomKind::Host;
	if (!host) strncpy_s(g_ticket, room.ticket.c_str(), _TRUNCATE);
	Log("online: SFXT_ROOM %s at boot", host ? "host" : "join");
	StartNativeRoom(host);
}

void StartNetplay(bool host) {
	CloseGgpo();
	g_lastPing = g_pingCount = 0; // a new peer
	g_netBattleNo = 0;
	g_peerSums.clear();
	if (NativeRoom()) return StartNativeRoom(host);
	StopBridge();
	if (g_useBridge) {
		if (host) strcpy_s(g_ticket, ""); // cleared, filled from the bridge's output
		if (!SpawnBridge(host)) return;
		if (host && *g_ticket) {
			ImGui::SetClipboardText(g_ticket);
			Log("netplay: ticket %s (copied to the clipboard)", g_ticket);
		}
		strcpy_s(g_remoteIp, "127.0.0.1");
		g_localPort = 7001;
		g_remotePort = kBridgePort;
	}
	OpenSession(host);
}

// A fresh GGPO session, so both peers count a new battle's frames from 0 (one kept
// across matches starts the next battle a frame apart on each peer). The bridge and the
// room lines stay up.
void OpenSession(bool host) {
	CloseGgpo();
	g_netHost = host;
	ResetForSession(g_netBattleNo);
	GGPOSessionCallbacks cb = SidecarCallbacks();
	if (!GGPO_SUCCEEDED(ggpo_start_session(&g_ggpo, &cb, const_cast<char*>("sfxt"), 2, sizeof(DWORD),
	                                       static_cast<unsigned short>(g_localPort)))) {
		g_netStatus = "start failed";
		return;
	}
	GGPOPlayer players[2]{};
	for (int i = 0; i < 2; ++i) {
		players[i].size = sizeof(GGPOPlayer);
		players[i].player_num = i + 1;
	}
	int localIdx = host ? 0 : 1, remoteIdx = host ? 1 : 0;
	players[localIdx].type = GGPO_PLAYERTYPE_LOCAL;
	players[remoteIdx].type = GGPO_PLAYERTYPE_REMOTE;
	strcpy_s(players[remoteIdx].u.remote.ip_address, g_remoteIp);
	players[remoteIdx].u.remote.port = static_cast<unsigned short>(g_remotePort);
	bool ok = GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &players[localIdx], &g_netLocalHandle)) &&
	          GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &players[remoteIdx], &g_netRemoteHandle));
	if (!ok) { g_netStatus = "add_player failed"; ggpo_close_session(g_ggpo); g_ggpo = nullptr; return; }
	// Input delay: the player's room choice, as in Ember only for their own inputs. Auto takes
	// it from the median round trip the room's session measured to this peer, as UMvC3 Ember
	// does: the one-way latency plus a frame, 2 to 4 frames, rollback covers the rest (Ember's
	// bands gave 2-3 at 150-180 ms, rollbacks long enough to look teleporty). 2 before any
	// ping. SFXT_DELAY=N (0..8) overrides; anything else is ignored. The rules are PL's DelayChoice.
	const char* delayEnv = getenv("SFXT_DELAY");
	const std::optional<int> delayOverride = net::ParseDelayOverride(delayEnv);
	if (delayEnv && !delayOverride)
		Log("netplay: SFXT_DELAY=\"%s\" ignored (a whole number of frames, 0 to %d)", delayEnv, net::kMaxDelayOverride);
	const net::DelayChoice d =
	    net::ChooseDelay({delayOverride, RoomInputDelay(), {std::vector<int>(g_pings, g_pings + (std::min)(g_pingCount, 16))}});
	g_netDelay = d.frames;
	g_netWindow = {};
	ggpo_set_frame_delay(g_ggpo, g_netLocalHandle, g_netDelay);
	ggpo_set_disconnect_timeout(g_ggpo, 10000); // loading screens may not Present (no idle)
	g_netMode = g_extra = true; // a rollback must restore the fighters' tail too
	g_netStatus = host ? "hosting, waiting for P2..." : "joining, connecting...";
	static constexpr const char* kDelaySources[] = {"SFXT_DELAY", "room", "auto", "no ping"};
	Log("netplay: %s, local port %d, remote %s:%d, delay %d (%s, ping %d ms)", host ? "host P1" : "join P2", g_localPort, g_remoteIp,
	    g_remotePort, g_netDelay, kDelaySources[static_cast<int>(d.source)], g_lastPing);
}

template <class F> void Attach(F& real, F hook, const char* name) {
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(reinterpret_cast<PVOID*>(&real), reinterpret_cast<PVOID>(hook));
	if (DetourTransactionCommit()) Log("overlay: hooking %s FAILED", name);
}

void DrawOverlay(IDirect3DDevice9* device) {
	// Pump the network every frame so the connect/sync handshake runs even before a battle.
	// (Only while no netplay frame steps: that one idles itself, and keeps rollbacks there.
	// Not after the session's battle either: a late rollback would save a freed System.)
	static int lastStalls = -1, lastSaves = -1, quiet;
	quiet = g_ggpoCounts.saves != lastSaves || g_netStalls != lastStalls ? 0 : quiet + 1;
	lastSaves = g_ggpoCounts.saves;
	lastStalls = g_netStalls;
	if (EmberNetClient::Get().Present()) {
		// The netplay assumes Present and the battle update share the game's main thread (as the legacy pair does);
		// the lock covers it if they do not. Logged once, for the record.
		if (static bool logged; !logged && g_gameThread) {
			logged = true;
			Log("net: present on thread %lu, battle updates on thread %lu", GetCurrentThreadId(), GetThreadId(g_gameThread));
		}
		std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
		PumpEmberNet();
		// A battle whose System stopped updating (gone, or left on a disconnect) ends its netplay here.
		if (g_online.active && !online::RollbackBattleAlive(g_online.number)) EndOnlineNet("its System is gone");
	}
	// Room to lobby (FLOW): its budgets, the overlay's close and the host's lobby line (PumpEmberNet read the lines).
	lobby::Pump();
	// ROOM-BATTLE (EMBER-UI items 1 and 3): the Ember room's lines flow every frame, a battle's included (the open
	// overlay and the curtain pump it as they draw); while FLOW walks the game's menus for the room, or the room's
	// match is in the game's Endless lobby, select or versus (not its battle), Ember's screens cover the game's with no
	// input. BETA6: in the lobby's select and versus a fighter's own presses go (a watcher's are held, roomlink::HoldsMenus).
	const bool nativeRoom = NativeRoom();
	bool battleShows = false;
	{
		std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
		battleShows = g_online.active;
	}
	// BETA3: arriving on the game's lobby screen for the room (and each way back to it after a battle) opens the room
	// board, which takes the input and the cursor; F10 closes it, and then nothing of Ember's covers the lobby.
	static bool onLobbyScreen;
	const bool lobbyScreen = nativeRoom && !battleShows && lobby::OnLobbyScreen();
	if (sfxt::ui::OpensRoomBoard(onLobbyScreen, lobbyScreen) && !g_roomOpen) {
		OpenRoom();
		Log("room: the room board opens on the game's lobby screen");
	} else if (g_roomOpen && nativeRoom && sfxt::ui::ClosesRoomBoard(onLobbyScreen, lobbyScreen, battleShows)) {
		// BETA5: the room's match leaves the lobby screen (or a battle shows): the board goes, select and versus show.
		g_roomOpen = false;
		HoldMenuPads(MatchResultPending());
		Log("room: overlay closed for the match (%s)", battleShows ? "battle" : "select");
	}
	onLobbyScreen = lobbyScreen;
	const bool curtain = nativeRoom && !g_roomOpen && !battleShows && roomlink::Curtain();
	const bool holdMenus = nativeRoom && !g_roomOpen && !battleShows && roomlink::HoldsMenus();
	static bool curtainHeld;
	if (const bool hold = holdMenus && lobby::InEndless(); hold) {
		HoldMenuPads(true);
		curtainHeld = true;
	} else if (curtainHeld) {
		curtainHeld = false;
		if (!g_roomOpen) HoldMenuPads(false);
	}
	if (static bool shown; curtain != shown) {
		shown = curtain;
		Log("room: curtain %s", curtain ? "up (Ember's screens over the game's menus)" : "down");
	}
	if (nativeRoom && !g_roomOpen && !curtain) roomlink::Pump();
	if (g_peerLost) {
		Log("netplay: %s", g_peerLost);
		g_netBattle = false; // the rest of this battle is local, even if a new room opens meanwhile
		EndNetplaySounds();  // also for a frame that ran stubbed after the disconnect event
		if (g_online.active) {
			// An online battle: its session ends here and the room (the game's own) carries on; bend comes with its end.
			std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
			DropOnlineSession();
		} else if (RoomPeerLost(g_peerLost, g_sessionMatch)) OpenSession(g_netHost); // the room goes on: a fresh session for its next match
		else NetLeave();
		g_peerLostShown = g_peerLost;
		g_peerLostAt = GetTickCount();
		g_peerLost = nullptr;
		HoldMenuPads(g_roomOpen); // no room match now: a result menu is this player's again
	}
	if (g_netMode && g_ggpo && !g_netStepped && quiet > 30) GgpoIdle(g_ggpo);
	if (GGPONetworkStats stats{}; g_netMode && g_ggpo && !g_online.Open() && GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)) &&
	                              stats.network.ping > 0 && stats.network.ping < 1000) // longer is a stall (a loading screen), not a route
	{
		g_lastPing = stats.network.ping; // the next battle's input delay
		g_netWindow.Ping(g_lastPing);
		if (static DWORD sampledAt; GetTickCount() - sampledAt >= 1000) sampledAt = GetTickCount(), g_pings[g_pingCount++ % 16] = g_lastPing;
	}
	// The online battle's `net: 15 s` ping: the round trip to its slowest other fighter as the bridge measures it through
	// the real path (GGPO's own peers are the bridge's loopback ports, so its ping says nothing of the link).
	if (g_netMode && g_online.Open())
		if (const std::optional<int> rtt = OnlineFighterRttMs()) g_netWindow.Ping(*rtt);
	if (g_directAccepted.exchange(false)) StartNetplay(true);
	RoomPump();
	if (device != g_overlayDevice) {
		if (g_overlayDevice) {
			sfxt::overlay::Release();
			ImGui_ImplDX9_Shutdown();
		} else {
			ImGui::CreateContext();
			ImGui::GetIO().IniFilename = nullptr;
			D3DDEVICE_CREATION_PARAMETERS params{};
			device->GetCreationParameters(&params);
			g_gameWindow = params.hFocusWindow ? params.hFocusWindow : GetForegroundWindow();
			ImGui_ImplWin32_Init(g_gameWindow);
			g_origWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_gameWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProcHook)));
		}
		ImGui_ImplDX9_Init(device);
		g_overlayDevice = device;
	}
	IDirect3DSurface9* backBuffer;
	if (const HRESULT hr = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer); FAILED(hr)) {
		if (static bool told; !told) told = true, Log("overlay: GetBackBuffer failed (0x%08lx): nothing of the overlay is drawn", hr);
		return;
	}
	D3DSURFACE_DESC desc;
	backBuffer->GetDesc(&desc);
	ImGuiIO& io = ImGui::GetIO();
	io.DisplaySize = {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
	io.DeltaTime = 1.0f / 60;
	// The room's theme sizes its own fonts and sets io.FontGlobalScale; a different value makes it rebuild its atlas
	// (2048x2048 rasterised and uploaded again every frame, from 800 lines up, until Beta 7). Before the theme is in,
	// ImGui's default font is scaled for the picture.
	if (g_roomOpen || curtain) sfxt::overlay::Prepare(device, static_cast<float>(desc.Height));
	else if (io.Fonts->Fonts.Size != 3) io.FontGlobalScale = desc.Height > 720 ? desc.Height / 720.0f : 1.0f;

	// One Ember screen at most (the room's overlay, else the curtain), and the cursor while one takes the mouse (ui/Cursor.hxx:
	// ImGui draws it, the game's own is left alone).
	const sfxt::ui::Screens screens = sfxt::ui::EmberScreens(g_menuOpen, g_roomOpen, curtain, nativeRoom && lobby::InEndless());
	sfxt::ui::EmberCursor(io, screens.input);
	ImGui_ImplDX9_NewFrame();
	// No font texture after NewFrame means the backend could not create it (a dynamic A8R8G8B8 texture of the atlas's
	// size in the default pool): it then draws nothing at all, without a word. Said once per device, with what the
	// device allows, for the "overlay never shows" reports.
	if (static IDirect3DDevice9* checked; checked != device && (g_roomOpen || curtain)) {
		checked = device;
		if (!io.Fonts->TexID) {
			D3DCAPS9 caps{};
			device->GetDeviceCaps(&caps);
			IDirect3DTexture9* trial = nullptr;
			const HRESULT dynamic = device->CreateTexture(io.Fonts->TexWidth, io.Fonts->TexHeight, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &trial, nullptr);
			if (trial) trial->Release(), trial = nullptr;
			const HRESULT managed = device->CreateTexture(io.Fonts->TexWidth, io.Fonts->TexHeight, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &trial, nullptr);
			if (trial) trial->Release();
			Log("overlay: no font texture: atlas %dx%d, device max %lux%lu, dynamic textures %s, pow2 %s, dynamic default %lx, managed %lx",
			    io.Fonts->TexWidth, io.Fonts->TexHeight, caps.MaxTextureWidth, caps.MaxTextureHeight, caps.Caps2 & D3DCAPS2_DYNAMICTEXTURES ? "yes" : "NO",
			    caps.TextureCaps & D3DPTEXTURECAPS_POW2 ? "required" : "free", static_cast<unsigned long>(dynamic), static_cast<unsigned long>(managed));
		}
	}
	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();
	g_screen.Presented(g_netStalls, g_lastPing);
	if (g_screen.shown) {
		ImGui::SetNextWindowPos({8, 8});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("stats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
		ImGui::TextUnformatted(g_screen.line);
		ImGui::End();
	}
	if (g_menuOpen) DrawNetplayMenu();
	// The stats: bottom centre, clear of the health bars, the F9 menu and the timer; hidden while the room is open.
	// In a netplay battle, Ember's three cells (ping, deepest rollback of the last second, input delay) and why
	// the game is frozen; the lab readout only for the stress and watch labs.
	if (!g_roomOpen && g_netMode && g_ggpo) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		// The online battle shows its worst link to another fighter, the round trip the bridge measures through the real
		// path (DELAY; GGPO's own, which a spectator's backend does not measure, only until the bridge has said one).
		GGPONetworkStats stats{};
		int ping = -1;
		if (g_online.Open()) {
			const std::optional<int> rtt = OnlineFighterRttMs();
			ping = rtt ? *rtt : g_online.session.WorstPingMs();
		} else if (GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)) && stats.network.ping > 0) {
			ping = stats.network.ping;
		}
		if (ping >= 0) ImGui::Text("PING %d ms", ping);
		else ImGui::TextUnformatted("PING -");
		ImGui::SameLine(0, 24);
		ImGui::Text("ROLLBACK %df", g_rollbackPeak.Recent());
		ImGui::SameLine(0, 24);
		ImGui::Text("DELAY %df", g_netDelay);
		if (GetTickCount() - g_netHeldAt < 250) ImGui::TextColored({1, 0.77f, 0.38f, 1}, "Waiting for opponent");
		if (g_desyncFrame >= 0 && GetTickCount() - g_desyncAt < 15000)
			ImGui::TextColored({1, 0.35f, 0.35f, 1}, "DESYNC at frame %d: reported. Leave the match from Pause.", g_desyncFrame);
		ImGui::End();
	} else if (!g_roomOpen && g_cancelShown && GetTickCount() - g_cancelAt < 15000) {
		// A cancelled online battle (no GGPO session): it ends as a no contest and the game goes back to the lobby.
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		ImGui::TextColored({1, 0.77f, 0.38f, 1}, "Match cancelled: %s. Back to the lobby.", g_cancelShown);
		ImGui::End();
	} else if (!g_roomOpen && g_peerLostShown && GetTickCount() - g_peerLostAt < 10000) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		ImGui::TextColored({1, 0.77f, 0.38f, 1}, "Match over: %s. Pause to leave the match.", g_peerLostShown);
		ImGui::End();
	} else if (!g_roomOpen && (g_stress || g_watch)) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		ImGui::TextUnformatted("SFxT sidecar");
		if (g_stress) ImGui::Text("rollback stress: %d frames", g_stress);
		else ImGui::TextUnformatted("rollback stress: off (SFXT_ROLLBACK_STRESS=N)");
		if (g_watch) ImGui::Text("watch: on, %zu writers logged", g_writers.size());
		ImGui::Text("battle frame %lu, %zu inputs", g_frame, g_inputs.size());
		if (g_stress) {
			ImGui::Text("checks %d, desynced %d, skipped %d", g_stats.checks, g_stats.failed, g_stats.skipped);
			if (g_stats.checks) {
				ImVec4 color = g_stats.mismatches ? ImVec4(1, 0.35f, 0.35f, 1) : ImVec4(0.4f, 1, 0.4f, 1);
				ImGui::TextColored(color, "last: frame %lu, %zu objects, %d mismatched, %.2f ms", g_stats.lastFrame, g_stats.objects,
				                   g_stats.mismatches, g_stats.ms);
			}
			if (g_stats.failed) ImGui::TextColored({1, 0.35f, 0.35f, 1}, "first desync: frame %lu (see sfxt.log)", g_stats.firstDesync);
		}
		ImGui::End();
	}
	// The native room carries out its own actions; only the forced room's go to RoomHandle.
	if (g_roomOpen) NativeRoom() ? (screens.opaque ? overlay::DrawCurtain(true) : overlay::DrawNative()) : RoomHandle(overlay::Draw(RoomViewNow(), RoomStages()));
	else if (curtain) overlay::DrawCurtain(false);
	ImGui::Render();
	// The first frame with an Ember screen on it, for the "overlay never shows" reports: no line means Present never
	// came this far while one was open.
	if (static bool first; !first && (g_roomOpen || curtain)) {
		first = true;
		const ImDrawData* d = ImGui::GetDrawData();
		Log("overlay: the first Ember frame: present %u, back buffer %ux%u, %d vertices", g_presents, desc.Width, desc.Height, d ? d->TotalVtxCount : -1);
	}
	// Draw on the back buffer whatever the game left bound at Present (its offscreen target in some display modes:
	// an overlay drawn there is never shown), and put the game's target back.
	IDirect3DSurface9 *target = nullptr, *depth = nullptr;
	device->GetRenderTarget(0, &target);
	const bool retarget = target && target != backBuffer;
	if (retarget) {
		if (static bool logged; !logged) logged = true, Log("overlay: the game presents with another render target bound; drawing on the back buffer");
		device->GetDepthStencilSurface(&depth); // the game's may be smaller than the back buffer; ImGui needs none
		device->SetDepthStencilSurface(nullptr);
		device->SetRenderTarget(0, backBuffer);
	}
	// The ImGui backend sets the states it draws with, but not every one the game may leave at Present that makes its
	// draw invisible: the colour write mask, user clip planes, vertex blending, a texture coordinate transform, sRGB
	// output, stream 0's instancing frequency, the mip range. These are set plain for the draw, and a state block puts
	// the game's back after (the game caches its states: a changed one behind its back breaks its next frame). What
	// the game left is logged the first times the overlay draws over it: a player whose overlay never shows, this line.
	struct DrawState {
		DWORD colourWrite, clipPlanes, vertexBlend, indexedBlend, srgbWrite, texTransform, texCoord, maxMip, srgbTexture;
		UINT streamFreq;
		void Get(IDirect3DDevice9* d) {
			d->GetRenderState(D3DRS_COLORWRITEENABLE, &colourWrite);
			d->GetRenderState(D3DRS_CLIPPLANEENABLE, &clipPlanes);
			d->GetRenderState(D3DRS_VERTEXBLEND, &vertexBlend);
			d->GetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, &indexedBlend);
			d->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgbWrite);
			d->GetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, &texTransform);
			d->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &texCoord);
			d->GetSamplerState(0, D3DSAMP_MAXMIPLEVEL, &maxMip);
			d->GetSamplerState(0, D3DSAMP_SRGBTEXTURE, &srgbTexture);
			d->GetStreamSourceFreq(0, &streamFreq);
		}
		void Set(IDirect3DDevice9* d) const {
			d->SetRenderState(D3DRS_COLORWRITEENABLE, colourWrite);
			d->SetRenderState(D3DRS_CLIPPLANEENABLE, clipPlanes);
			d->SetRenderState(D3DRS_VERTEXBLEND, vertexBlend);
			d->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, indexedBlend);
			d->SetRenderState(D3DRS_SRGBWRITEENABLE, srgbWrite);
			d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, texTransform);
			d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, texCoord);
			d->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, maxMip);
			d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, srgbTexture);
			d->SetStreamSourceFreq(0, streamFreq);
		}
	};
	static constexpr DrawState kPlain{0xF, 0, D3DVBF_DISABLE, FALSE, FALSE, D3DTTFF_DISABLE, 0, 0, FALSE, 1};
	if (const ImDrawData* draw = ImGui::GetDrawData(); draw && draw->TotalVtxCount > 0) {
		static int logged;
		if ((g_roomOpen || curtain) && logged < 4) {
			D3DDEVICE_CREATION_PARAMETERS made{};
			DrawState left{};
			if (SUCCEEDED(device->GetCreationParameters(&made)) && !(made.BehaviorFlags & D3DCREATE_PUREDEVICE)) left.Get(device);
			if (memcmp(&left, &kPlain, sizeof left) != 0) {
				++logged;
				Log("overlay: at Present the game leaves colour write 0x%lx, clip planes 0x%lx, vertex blend %lu/%lu, srgb write %lu, texture transform %lu, "
				    "texcoord %lu, max mip %lu, srgb texture %lu, stream 0 frequency 0x%x; the overlay draws with plain ones",
				    left.colourWrite, left.clipPlanes, left.vertexBlend, left.indexedBlend, left.srgbWrite, left.texTransform, left.texCoord, left.maxMip,
				    left.srgbTexture, left.streamFreq);
			}
		}
		IDirect3DStateBlock9* kept = nullptr;
		device->CreateStateBlock(D3DSBT_ALL, &kept);
		kPlain.Set(device);
		if (const HRESULT hr = device->BeginScene(); SUCCEEDED(hr)) {
			ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
			device->EndScene();
		} else if (static bool told; !told) {
			told = true;
			Log("overlay: BeginScene failed (0x%08lx): nothing of the overlay is drawn", hr);
		}
		if (kept) {
			kept->Apply();
			kept->Release();
		}
	}
	if (retarget) {
		device->SetRenderTarget(0, target);
		device->SetDepthStencilSurface(depth);
	}
	if (depth) depth->Release();
	if (target) target->Release();
	backBuffer->Release();
}

// Netplay pacing (Pace) lengthens frames here. The limiter waits until one period after its
// own last exit, so a wait anywhere else in the frame only eats into its spin: the period
// itself is lengthened for one frame (Ember's fD3D::LimitPacedFrame).
using FrameEndFn = int(__thiscall*)(void* self, float a);
FrameEndFn g_frameEnd;
void Where(uintptr_t address, char* out, size_t size);

int __fastcall FrameEndHook(void* self, void* /*edx*/, float a) {
	// The game presents inside its frame's end. On some machines the device's Present passes PresentHook once and then
	// never again while the game runs on (lariat_tubman, Beta 9: another overlay's hook, or something that restores
	// d3d9's bytes, takes the entry after us), so no Ember screen was ever drawn and the open board held the pads. Two
	// frame ends without a Present through our hook, on a device that is not lost: the overlay draws here, on the
	// finished frame the game presents next; said once, with what sits at Present's entry now.
	static unsigned presented, since;
	since = g_presents == presented ? since + 1 : 0;
	presented = g_presents;
	if (since >= 2 && g_device && g_device->TestCooperativeLevel() == D3D_OK) {
		if (static bool told; !told) {
			told = true;
			const BYTE* entry = static_cast<const BYTE*>(g_presentEntry);
			char target[MAX_PATH] = "no jump";
			if (entry[0] == 0xE9) Where(reinterpret_cast<uintptr_t>(entry + 5) + *reinterpret_cast<const int32_t*>(entry + 1), target, sizeof target);
			Log("overlay: Present no longer passes our hook (%u did): its entry is %02x %02x %02x %02x %02x (%s); the overlay draws at the frame's end",
			    g_presents, entry[0], entry[1], entry[2], entry[3], entry[4], target);
		}
		const hitch::Timer overlay(net::FramePart::Overlay);
		DrawOverlay(g_device);
	}
	const hitch::Timer timer(net::FramePart::Limiter);
	online::Tick();
	const double shiftMs = g_paceShiftMs;
	g_paceShiftMs = 0;
	BYTE* limiter = static_cast<BYTE*>(self) - 0x5D8;
	float* period = reinterpret_cast<float*>(limiter + 0x5F8);
	const LONGLONG lastExit = *reinterpret_cast<LONGLONG*>(limiter + 0x5F0);
	const float saved = *period;
	if (shiftMs <= 0 || saved <= 0 || !lastExit) return g_frameEnd(self, a);
	const float shifted = static_cast<float>(saved + shiftMs / 1000);
	*period = shifted;
	const int result = g_frameEnd(self, a);
	if (*period == shifted) *period = saved; // a display-settings change made meanwhile wins
	static const double tickMs = [] {
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		return 1000.0 / f.QuadPart;
	}();
	// A lost device skips the limiter (no new exit): nothing applied.
	const LONGLONG exit = *reinterpret_cast<LONGLONG*>(limiter + 0x5F0);
	if (exit != lastExit) g_paceAppliedMs += sf4e::pacing::AppliedShiftMs(saved * 1000.0, (exit - lastExit) * tickMs, shiftMs);
	return result;
}

HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty) {
	++g_presents;
	{
		const hitch::Timer timer(net::FramePart::Overlay);
		DrawOverlay(device);
	}
	const hitch::Timer timer(net::FramePart::Present);
	return g_present(device, src, dst, window, dirty);
}

// A frame shown through the swap chain's own Present never passes the device's (the overlay's usual place): the
// overlay draws here instead, only while the device's Present stays uncalled between two of these.
using ChainPresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
ChainPresentFn g_chainPresent;

HRESULT STDMETHODCALLTYPE ChainPresentHook(IDirect3DSwapChain9* chain, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty, DWORD flags) {
	static unsigned seen;
	if (seen == g_presents) {
		if (static bool logged; !logged) logged = true, Log("overlay: the game presents its swap chain itself; drawing there");
		if (IDirect3DDevice9* device; SUCCEEDED(chain->GetDevice(&device))) {
			DrawOverlay(device);
			device->Release();
		}
	}
	seen = g_presents;
	return g_chainPresent(chain, src, dst, window, dirty, flags);
}

// The backend's buffers live in the default pool: free them before a Reset;
// the next NewFrame makes them again.
// VSync off, as Ember's fD3D::BuildPresentParameters: with it on, Present waits for a vblank,
// so a pacing shift of a few milliseconds costs a whole refresh. The limiter keeps 60 fps.
void NoVSync(D3DPRESENT_PARAMETERS* params) {
	if (!params || params->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE) return;
	Log("overlay: vsync off (present interval was %lx)", params->PresentationInterval);
	params->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
}

HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
	if (device == g_overlayDevice) ImGui_ImplDX9_InvalidateDeviceObjects();
	NoVSync(params);
	return g_reset(device, params);
}

HRESULT STDMETHODCALLTYPE CreateDeviceHook(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND window, DWORD flags,
                                           D3DPRESENT_PARAMETERS* params, IDirect3DDevice9** device) {
	NoVSync(params);
	HRESULT hr = g_createDevice(d3d, adapter, type, window, flags, params, device);
	if (SUCCEEDED(hr)) {
		if (g_device) g_device->Release();
		(g_device = *device)->AddRef();
	}
	if (SUCCEEDED(hr) && !g_present) {
		// Every device shares d3d9.dll's code, so hooking the first one's vftable covers all.
		void** vt = *reinterpret_cast<void***>(*device);
		g_presentEntry = vt[17];
		g_present = reinterpret_cast<PresentFn>(vt[17]);
		g_reset = reinterpret_cast<ResetFn>(vt[16]);
		// SFXT_PRESENT_HOOK=0 leaves Present alone: the lab's way to the frame's end draw (FrameEndHook).
		if (const char* hook = getenv("SFXT_PRESENT_HOOK"); !hook || atoi(hook)) Attach(g_present, PresentHook, "Present");
		Attach(g_reset, ResetHook, "Reset");
		if (IDirect3DSwapChain9* chain; SUCCEEDED((*device)->GetSwapChain(0, &chain))) {
			g_chainPresent = reinterpret_cast<ChainPresentFn>((*reinterpret_cast<void***>(chain))[3]);
			Attach(g_chainPresent, ChainPresentHook, "SwapChain::Present");
			chain->Release();
		}
		char d3d9[MAX_PATH] = "?";
		GetModuleFileNameA(GetModuleHandleA("d3d9.dll"), d3d9, MAX_PATH);
		Log("overlay: device %ux%u %s, multisample %d, swap effect %d, d3d9 %s", params->BackBufferWidth, params->BackBufferHeight,
		    params->Windowed ? "windowed" : "full screen", static_cast<int>(params->MultiSampleType), static_cast<int>(params->SwapEffect), d3d9);
	}
	return hr;
}

IDirect3D9* WINAPI Create9Hook(UINT version) {
	IDirect3D9* d3d = g_create9(version);
	if (d3d && !g_createDevice) {
		g_createDevice = reinterpret_cast<CreateDeviceFn>((*reinterpret_cast<void***>(d3d))[16]);
		Attach(g_createDevice, CreateDeviceHook, "CreateDevice");
	}
	return d3d;
}

// "module+offset" for a code address, for the crash log.
void Where(uintptr_t address, char* out, size_t size) {
	HMODULE module = nullptr;
	char path[MAX_PATH] = "?";
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                       reinterpret_cast<LPCSTR>(address), &module))
		GetModuleFileNameA(module, path, MAX_PATH);
	const char* name = strrchr(path, '\\');
	sprintf_s(out, size, "%s+%lx", name ? name + 1 : path, static_cast<unsigned long>(address - reinterpret_cast<uintptr_t>(module)));
}

// Access violations (first chance, so also ones the game handles) with the module
// addresses found on the stack: the crash log WER does not keep for us.
// ponytail: raw stack scan, not a real unwind; enough to see which code called in.
void LogStack(const CONTEXT& c);

// R6025: the CRT calls this from _purecall (no frame of its own), so the return address
// past ours is the code that called a pure virtual, mostly on an object already destroyed.
void __cdecl PurecallLogger() {
	CONTEXT c{};
	RtlCaptureContext(&c);
	char at[160];
	Where(static_cast<uintptr_t*>(_AddressOfReturnAddress())[1], at, sizeof at);
	Log("crash: pure virtual call from %s, thread %lu, frame %d%s", at, GetCurrentThreadId(), g_netLastFrame, g_resimulating ? " (resim)" : "");
	LogStack(c);
	FlushLog(); // the CRT ends the process next
	reports::GamePureCall(at); // the report with a dump here, before it does (CR)
}

LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* info) {
	static int logged;
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || logged >= 4) return EXCEPTION_CONTINUE_SEARCH;
	++logged;
	char at[160];
	Where(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress), at, sizeof at);
	const CONTEXT& c = *info->ContextRecord;
	Log("crash: access violation at %s (%s %08lx), thread %lu, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx",
	    at, info->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
	    static_cast<unsigned long>(info->ExceptionRecord->ExceptionInformation[1]), GetCurrentThreadId(), c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi,
	    c.Edi, c.Ebp, c.Esp);
	LogStack(c);
	FlushLog(); // on disk before the crash handler takes the process
	return EXCEPTION_CONTINUE_SEARCH;
}

// A game thread stuck inside one System::Update for 5 s is logged once per stall with its registers
// and stack, as a crash is. Not between updates: the result screen, menus and loading run none.
constexpr int kStackWords = 2048; // the stack scanned for code addresses, from esp

// The words on a thread's stack from esp up to the stack's end, at most kStackWords: how many.
int StackWords(const CONTEXT& c, const DWORD*& stack) {
	stack = reinterpret_cast<const DWORD*>(c.Esp);
	MEMORY_BASIC_INFORMATION region{};
	if (!VirtualQuery(stack, &region, sizeof region)) return 0;
	auto* end = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
	return static_cast<int>((std::min)(static_cast<ptrdiff_t>(kStackWords), end - stack));
}

void LogStackWords(const DWORD* stack, int words);

DWORD WINAPI HangWatchdog(void*) {
	static DWORD copied[kStackWords]; // only this thread uses it
	for (LONG last = -1, still = 0;; Sleep(1000)) {
		const LONG now = g_updates;
		if (now != last || !g_gameThread || now == 0 || !g_inUpdate) { last = now; still = 0; continue; }
		if (++still != 5) continue;
		CONTEXT c{};
		c.ContextFlags = CONTEXT_FULL;
		if (SuspendThread(g_gameThread) == static_cast<DWORD>(-1)) continue;
		// Only the registers and a copy of the stack while it is suspended: nothing that takes a lock (the log's queue,
		// the heap, the loader's) the game thread may hold. The lines come after it runs again.
		const bool got = GetThreadContext(g_gameThread, &c) != 0;
		const DWORD* stack = nullptr;
		const int words = got ? StackWords(c, stack) : 0;
		if (words) memcpy(copied, stack, words * sizeof(DWORD));
		ResumeThread(g_gameThread);
		if (!got) continue;
		char at[160] = "";
		Where(c.Eip, at, sizeof at);
		Log("hang: game thread stuck at %s for 5 s, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx",
		    at, c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
		LogStackWords(copied, words);
		reports::Hang(GetThreadId(g_gameThread), c, at); // a dump with the stuck thread at these registers (CR)
	}
}

void LogStack(const CONTEXT& c) {
	const DWORD* stack = nullptr;
	LogStackWords(stack, StackWords(c, stack));
}

void LogStackWords(const DWORD* stack, int words) {
	char at[160];
	for (int i = 0, shown = 0; i < words && shown < 24; ++i) {
		MEMORY_BASIC_INFORMATION code{};
		if (!VirtualQuery(reinterpret_cast<void*>(stack[i]), &code, sizeof code) || !(code.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
			continue;
		Where(stack[i], at, sizeof at);
		Log("  [esp+%x] %s", i * 4, at);
		++shown;
	}
}

} // namespace

void OpenRoomOverlay() { OpenRoom(); }
bool RoomOverlayOpen() { return g_roomOpen; }
bool NetplayBattle() { return g_netMode && g_ggpo && g_netBattle; }
void CloseRoomOverlay() {
	g_roomOpen = false;
	HoldMenuPads(MatchResultPending()); // a room match's result menu stays the room's
	if (MatchResultPending()) Log("room: result menu held for the room's next match");
	Log("room: overlay closed (Back)");
}

void NetHost() {
	if (g_useBridge) return StartNetplay(true);
	Winsock();
	g_bridgeHost = true;
	LocalAddress(g_ticket, sizeof g_ticket);
	g_localPort = g_remotePort = kDirectPort;
	g_netStatus = "waiting for P2 (direct)";
	Log("direct: hosting on %s, TCP+UDP %d", g_ticket, kDirectPort);
	std::thread(ListenDirect).detach();
}
void NetLeave() {
	if (g_online.active) {
		std::lock_guard<std::recursive_mutex> lock(g_onlineLock);
		EndOnlineNet("the room was left");
	}
	CloseGgpo();
	StopBridge();
	g_netMode = false;
	EndNetplaySounds();
	g_netStatus = "idle";
	Log("netplay: left the room");
	// Room to lobby (FLOW): every way out of a room ends here (the overlay's Leave, a lost peer, the legacy room).
	// Outside g_onlineLock (EndOnlineNet's hold has ended): the lobby's lock nests only inside it (PumpEmberNet's lines).
	lobby::RoomLeft();
}
void NetEndFailedJoin() {
	const char* why = g_netStatus;
	NetLeave();
	g_netStatus = why;
}
void NetJoin(const char* ticket) {
	strncpy_s(g_ticket, ticket, _TRUNCATE);
	Winsock();
	in_addr ip{};
	g_useBridge = inet_pton(AF_INET, g_ticket, &ip) != 1; // an IPv4 address joins directly
	if (!g_useBridge) {
		g_bridgeHost = false;
		strcpy_s(g_remoteIp, g_ticket);
		g_localPort = g_remotePort = kDirectPort;
		Log("direct: joining %s, TCP+UDP %d", g_remoteIp, kDirectPort);
		std::thread(ConnectDirect).detach();
	}
	StartNetplay(false);
}
const char* NetTicket() { return g_hasCode ? g_code : g_ticket; }
const char* NetCodeNote() { return g_hasCode ? "" : g_codeNote.load(); }
void NetPublic(const std::string& about) {
	if (g_useBridge) PeerSend(about.empty() ? "!private" : "!public " + about);
}
void NetListRooms() {
	if (g_listing.exchange(true)) return;
	HANDLE out = nullptr, in = nullptr;
	HANDLE proc = RunBridge(L"list", out, in);
	if (!proc) {
		g_listing = false;
		return;
	}
	CloseHandle(in);
	CloseHandle(proc);
	std::thread(ReadRoomList, out).detach();
}
bool NetRoomList(std::vector<std::string>& rooms) {
	std::lock_guard<std::mutex> lock(g_roomListMutex);
	rooms = g_roomList;
	return !g_listing;
}
const char* NetStatus() { return g_bridgeConnected ? "connected" : g_netStatus; }
bool NetConnected() { return g_bridgeConnected; }

void PeerSend(const std::string& line) {
	std::string out = line + "\n";
	if (!g_useBridge) { // one peer: "@<id> " is for it, "!" lines are the bridge's
		if (line.rfind('!', 0) == 0) return;
		if (line.rfind('@', 0) == 0) out.erase(0, (std::min)(out.find(' ') + 1, out.size() - 1));
		std::lock_guard<std::mutex> lock(g_peerMutex);
		if (g_peerSocket == INVALID_SOCKET) g_unsent += out;
		else send(g_peerSocket, out.data(), static_cast<int>(out.size()), 0);
		return;
	}
	const std::shared_ptr<AsyncWriter> in = std::atomic_load(&g_bridgeIn);
	if (!in) return;
	// The native bridge takes only its control lines on stdin (I5); room lines and !pair are the legacy form's.
	if (g_bridgeNative && line.rfind("!public", 0) != 0 && line.rfind("!private", 0) != 0 && line.rfind("!impair", 0) != 0) return;
	const hitch::Timer timer(net::FramePart::Link);
	static int dropped;
	if (!in->Write(out) && dropped++ < 4) Log("bridge: a line to the bridge was dropped (its stdin is closed, or full for %u bytes)", static_cast<unsigned>(kBridgeInMax));
}

void NetPeerChecksum(int battle, int frame, unsigned sum) {
	if (battle < g_sessionMatch) return; // a battle this side has left
	if (battle == g_sessionMatch)
		for (const Checkpoint& c : g_checkpoints)
			if (c.final && c.frame == frame) {
				if (c.sum != sum) Desync(c, sum);
				return;
			}
	// Ours is not final yet (or this side has not reached that battle): kept until it is.
	if (g_peerSums.size() < 256) g_peerSums[{battle, frame}] = sum;
}

bool PeerReceive(int& from, std::string& line) {
	std::lock_guard<std::mutex> lock(g_peerMutex);
	if (g_peerLines.empty()) return false;
	from = g_peerLines.front().first;
	line = std::move(g_peerLines.front().second);
	g_peerLines.pop_front();
	return true;
}

void NetPair(int a, int b) {
	char line[32];
	if (a < 0 || b < 0) strcpy_s(line, "!pair");
	else sprintf_s(line, "!pair %d %d", a, b);
	if (g_useBridge && g_bridgeHost) PeerSend(line);
}

void NetSetSide(bool p1) {
	g_lastPing = g_pingCount = 0; // pings to the last opponent
	// A room battle still on (its result screen) keeps its session, so the slower player still reaches
	// that screen; the next battle opens a fresh one on this side (UpdateHook).
	if (g_netBattle) g_netHost = p1;
	else OpenSession(p1);
}

void NetSetBattle(int match) { g_netBattleNo = match; }
int NetBattleMatch() { return g_netBattle && g_ggpo ? g_sessionMatch : -1; }


int NetMatchWinner() {
	long long end[2];
	if (!g_teamStartTaken || !TeamTotals(end)) {
		Log("match: winner unknown (no team counters)");
		return -1;
	}
	const long long p1 = end[0] - g_teamStart[0], p2 = end[1] - g_teamStart[1];
	Log("match: rounds won P1 %lld, P2 %lld", p1, p2);
	return p1 == p2 ? -1 : p1 > p2 ? 0 : 1;
}

// The probe<->xlive barrier (F-probe-1, instance::kPortReadyEventName). Created in DllMain, set once the probe has
// published the final base. xlive opens it by name and waits before PortBaseFromEnvironment.
HANDLE g_portReady;

// Publish the chosen base to the one name both xlive and the bridge resolve B from. The two writes are the process
// environment block (what xlive's GetEnvironmentVariableA and an inherited bridge child read) and the CRT copy (what the
// sidecar's getenv-based PortBase() reads): one authoritative place so the two representations can never diverge
// (F-probe-3). The barrier, not this call's ordering, is what makes xlive read after the write.
void PublishPortBase(int base) {
	wchar_t w[8];
	_snwprintf_s(w, _TRUNCATE, L"%d", base);
	SetEnvironmentVariableW(L"SFXT_BRIDGE_PORT", w);   // process block: xlive's GetEnvironmentVariableA + inherited child
	_wputenv_s(L"SFXT_BRIDGE_PORT", w);                // CRT copy: the sidecar's getenv-based PortBase()
}

} // namespace sfxt

// Detours needs an export to accept the DLL for injection.
extern "C" __declspec(dllexport) void SfxtSidecar() {}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
	using namespace sfxt;
	// The process ends: the lines still queued, unless the log's thread (ended by now) was writing when it stopped.
	if (reason == DLL_PROCESS_DETACH) {
		if (!reserved) guests::Restore(); // unloaded (FreeLibrary), not the process's end: the game's own bytes back
		FlushLog(false, false);
		return TRUE;
	}
	if (reason != DLL_PROCESS_ATTACH || DetourIsHelperProcess()) return TRUE;
	g_selfModule = self;
	DetourRestoreAfterWith();
	OpenLog();
	Log("sidecar: data dir %s", instance::Utf8(instance::DataDir()).c_str());
	AddVectoredExceptionHandler(1, CrashLogger);
	// CR: the CRT's handlers, and the reports' hooks (SetUnhandledExceptionFilter, GetProcAddress on xlive.dll).
	reports::InstallHandlers();
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	reports::AttachHooks();
	if (const LONG error = DetourTransactionCommit()) Log("reports: hooks FAILED (%ld)", error);
	CloseHandle(CreateThread(nullptr, 0, HangWatchdog, nullptr, 0, nullptr));
	// The probe<->xlive barrier (F-probe-1): created non-signaled here, under the loader lock, so it exists before either
	// the probe thread below or xlive's XLiveInitializeEx can run. CreateEventW loads no DLL, so it is safe here. The
	// probe thread sets it once B is published; xlive waits on it (bounded) before it reads SFXT_BRIDGE_PORT, so it can
	// never dial 17000 while the probe is still resolving a different base. Not closed: it lives for the process.
	g_portReady = CreateEventW(nullptr, TRUE /*manual-reset*/, FALSE, instance::kPortReadyEventName);
	// Reports and the expiry check start a process and threads: not under the loader lock, so from a thread of their
	// own (it runs once DllMain has returned). Not from the battle step: menus never run it.
	CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD {
		// Default-base probe (BETA, I4 note): off the loader lock, before xlive's XLiveInitializeEx read (which waits on
		// g_portReady) and before the first SpawnBridge/PortBase(), pick a host base whose whole B..B+10 footprint binds
		// when the default (17000) is OS-reserved. Winsock() here is the off-lock WSAStartup; an explicit
		// SFXT_BRIDGE_PORT is pinned and the probe is a no-op for it.
		Winsock();
		bool explicitSet = false;
		const int configured = instance::ResolveConfiguredBase(&explicitSet);
		const int chosen = instance::ProbeUsablePortBase(configured, explicitSet);
		if (chosen != configured) {
			PublishPortBase(chosen);
			Log("online: bridge base %d is unusable, using %d", configured, chosen);
		}
		// Whether B moved or not, the base is now final: release xlive's read (it may have been waiting since boot).
		if (g_portReady) SetEvent(g_portReady);
		reports::Install("sfxt-ember@" SFXT_EMBER_VERSION);
		if (reports::SelfTest()) return 0; // SFXT_CRASH_TEST=<kind> (I11): its report, then the process ends
		expiry::Start();
		if (g_build) StartBootRoom();
		return 0;
	}, nullptr, 0, nullptr));
	if (const char* stress = getenv("SFXT_ROLLBACK_STRESS")) g_stress = atoi(stress);
	g_watch = getenv("SFXT_WATCH") != nullptr;
	g_checkAll = getenv("SFXT_CHECK_ALL") != nullptr;
	g_extra = getenv("SFXT_EXTRA") != nullptr;
	if (const char* g = getenv("SFXT_GGPO")) g_ggpoWindow = atoi(g);
	g_soundLog = getenv("SFXT_SOUND_LOG") != nullptr;
	g_double = getenv("SFXT_DOUBLE") != nullptr;
	const char* transport = getenv("SFXT_TRANSPORT");
	g_useBridge = !transport || _stricmp(transport, "direct");
	// The Ember SFxT Patch (docs/design/patch/EMBER_PATCH.md): the overlay's files are served in place of the
	// game's from the first file the game opens. The launcher names the overlay (SFXT_PATCH_OVERLAY); else
	// patch\overlay beside the sidecar. SFXT_PATCH=0 serves nothing.
	if (const char* off = getenv("SFXT_PATCH"); !off || atoi(off)) {
		wchar_t game[MAX_PATH], overlay[MAX_PATH];
		GetModuleFileNameW(nullptr, game, MAX_PATH);
		if (wchar_t* slash = wcsrchr(game, L'\\')) *slash = 0;
		const DWORD n = GetEnvironmentVariableW(L"SFXT_PATCH_OVERLAY", overlay, MAX_PATH);
		if (!n || n >= MAX_PATH) {
			GetModuleFileNameW(self, overlay, MAX_PATH);
			if (wchar_t* slash = wcsrchr(overlay, L'\\')) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - overlay), L"patch\\overlay");
		}
		if (const char* log = getenv("SFXT_PATCH_LOG"); log && atoi(log)) // the first 200 served opens
			patch::SetRedirectLog([](const wchar_t* from, const wchar_t* to) { Log("patch: served %ls <- %ls", from, to); });
		DetourTransactionBegin();
		DetourUpdateThread(GetCurrentThread());
		const size_t served = patch::AttachRedirect(game, overlay);
		const LONG error = DetourTransactionCommit();
		if (error) patch::ClearRedirect(); // the game reads its own files then, and so does the fingerprint
		Log("patch: %zu files served from %ls%s", served, overlay, served && error ? " (hooks FAILED)" : "");
	}
	g_build = DetectBuild();
	reports::SetTag("game_build", g_build ? g_build->name : "unsupported");
	if (!g_build) {
		Log("sidecar: unsupported SFTK.exe build (or still SteamStub-packed), nothing hooked");
		return TRUE;
	}
	Log("sidecar: SFxT Ember %s, %s build", SFXT_EMBER_VERSION, g_build->name);
	instance::DisableRenderingThread();
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name)) {
		instance::Apply(*online);
		colours::Apply(*online); // before the exe's entry point builds the palette and the DLC colour map
		guests::Apply(*online);  // after the overlay's hooks (the gate files), before the title reads const.lua
	}
	else Log("sidecar: no online addresses for the %s build; multi-instance and save xuid left as they are", g_build->name);
	// Both are no-ops outside a resim, so they go in at boot: a DetourAttach suspends the threads, which mid-match is a hitch.
	PatchEffectTick();
	PatchDecorResim();
	g_update = reinterpret_cast<UpdateFn>(Rebase(g_build->systemUpdate));
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	documents::Attach(); // SFXT_DOCUMENTS=instance: the instance's own saves and config (UNLOCK, SAVES.md recipe A)
	DetourAttach(reinterpret_cast<PVOID*>(&g_update), reinterpret_cast<PVOID>(UpdateHook));
	g_readPads = reinterpret_cast<ReadPadsFn>(Rebase(g_build->readPads));
	DetourAttach(reinterpret_cast<PVOID*>(&g_readPads), reinterpret_cast<PVOID>(ReadPadsHook));
	AttachSounds(); // SidecarSound.cxx: the Actor's sound calls
	g_hudChange = reinterpret_cast<HudChangeFn>(Rebase(g_build->hudChange));
	DetourAttach(reinterpret_cast<PVOID*>(&g_hudChange), reinterpret_cast<PVOID>(HudChangeHook));
	g_hudCancelSwaps = reinterpret_cast<HudCancelSwapsFn>(Rebase(g_build->hudCancelSwaps));
	DetourAttach(reinterpret_cast<PVOID*>(&g_hudCancelSwaps), reinterpret_cast<PVOID>(HudCancelSwapsHook));
	g_hudCancelEvents = reinterpret_cast<HudCancelEventsFn>(Rebase(g_build->hudCancelEvents));
	DetourAttach(reinterpret_cast<PVOID*>(&g_hudCancelEvents), reinterpret_cast<PVOID>(HudCancelEventsHook));
	AttachSoundQueueCheck();
	g_matchSeed = reinterpret_cast<MatchSeedFn>(Rebase(g_build->matchSeed));
	DetourAttach(reinterpret_cast<PVOID*>(&g_matchSeed), reinterpret_cast<PVOID>(MatchSeedHook));
	g_titleWait = reinterpret_cast<TitleStateFn>(Rebase(g_build->titleWait));
	DetourAttach(reinterpret_cast<PVOID*>(&g_titleWait), reinterpret_cast<PVOID>(TitleWaitHook));
	g_titleDemoWait = reinterpret_cast<TitleStateFn>(Rebase(g_build->titleDemoWait));
	DetourAttach(reinterpret_cast<PVOID*>(&g_titleDemoWait), reinterpret_cast<PVOID>(TitleDemoWaitHook));
	g_integrity = Rebase(g_build->integrityCheck);
	DetourAttach(reinterpret_cast<PVOID*>(&g_integrity), reinterpret_cast<PVOID>(IntegrityHook));
	g_saveRequest = reinterpret_cast<SaveRequestFn>(Rebase(g_build->saveRequest));
	DetourAttach(reinterpret_cast<PVOID*>(&g_saveRequest), reinterpret_cast<PVOID>(SaveRequestHook));
	g_itemActorCtor = reinterpret_cast<ItemActorCtorFn>(Rebase(g_build->itemActorCtor));
	DetourAttach(reinterpret_cast<PVOID*>(&g_itemActorCtor), reinterpret_cast<PVOID>(ItemActorCtorHook));
	g_frameEnd =reinterpret_cast<FrameEndFn>(Rebase(g_build->frameEnd));
	DetourAttach(reinterpret_cast<PVOID*>(&g_frameEnd), reinterpret_cast<PVOID>(FrameEndHook));
	AttachMatchHooks();
	online::AttachDirectorHooks(); // SC2, I9: always; each call checks the online flag and EmberNet (no switch)
	const char* overlay = getenv("SFXT_OVERLAY");
	if (!overlay || atoi(overlay)) {
		g_create9 = reinterpret_cast<Create9Fn>(DetourFindFunction("d3d9.dll", "Direct3DCreate9"));
		if (g_create9) DetourAttach(reinterpret_cast<PVOID*>(&g_create9), reinterpret_cast<PVOID>(Create9Hook));
	}
	LONG error = DetourTransactionCommit();
	// The data fingerprint reads every gameplay file once: off the render thread (the room screen asks for it), through
	// the file hooks attached above. Started after AttachSounds, whose results (VoicesInSim) it hashes, whatever the
	// commit gave; it runs once DllMain has returned.
	CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return WarmRoomVersion(), 0; }, nullptr, 0, nullptr));
	Log("sidecar loaded: image %p, stress %d, overlay %s, hook %s", GetModuleHandleW(nullptr), g_stress, g_create9 ? "on" : "off",
	    error ? "FAILED" : "ok");
	return TRUE;
}
