// SFxT prototype sidecar: hooks the battle step and, with SFXT_ROLLBACK_STRESS=N,
// rolls the battle back N frames every N frames, resimulates and compares the
// state hash of every mementoable object with the one the first run produced.
// Log: <data dir>\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\sfxt; Instance.cxx). An overlay in the top left shows the same
// results on screen (SFXT_OVERLAY=0 turns it off).
#include <winsock2.h>
#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <bitset>
#include <intrin.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <chrono>
#include <deque>
#include <random>
#include <string>
#include <thread>
#include <set>
#include <vector>

#include <tlhelp32.h>

#include <detours/detours.h>
#if SFXT_WITH_LAB
#include "lab/LabInstall.hxx"
#endif
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <ggponet.h>
#include <common/sf4e__PacingController.hxx>

#include "ConsoleColours.hxx"
#include "Documents.hxx"
#include "GameData.hxx"
#include "Guests.hxx"
#include "Hitch.hxx"
#include "Instance.hxx"
#include "OneGame.hxx"
#include "SidecarSound.hxx"
#include "Version.hxx"
#include "net/ActorTimers.hxx"
#include "net/FighterTail.hxx"
#include "net/MotionTracks.hxx"
#include "net/DelayChoice.hxx"
#include "net/HudFollow.hxx"
#include "net/SoundStubs.hxx"
#include "Sfxt.hxx"
#include "patch/Redirect.hxx"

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
BYTE* g_timeState; // this battle's (one reference to it is kept, below)
constexpr size_t kTeams = 0x74; // vector<Team> begin/end in the time state

// A battle's time state (Battle::Time::Director +0x4C -> vf13), which holds the round history and each team's result
// counters. The sidecar keeps the one reference vf13 hands out, so the state outlives its System.
BYTE* TimeStateOf(void* timeDirector) {
	void* owner = *reinterpret_cast<void**>(static_cast<BYTE*>(timeDirector) + 0x4C);
	void* out[2] = {};
	// ponytail: (director+0x4C)->vf13 hands back a shared_ptr; its one reference is kept (one per battle).
	reinterpret_cast<void(__thiscall*)(void*, void**)>((*static_cast<void***>(owner))[13])(owner, out);
	return static_cast<BYTE*>(out[0]);
}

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
	if (BYTE* holder = g_ggpo ? *reinterpret_cast<BYTE**>(director + 0x4C) : nullptr) {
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

// The title waits for Start: fast boot arms its press there (FastBootAtTitle).
using TitleStateFn = void(__fastcall*)(void* title, void* edx, void* slot);
TitleStateFn g_titleWait;
void __fastcall TitleWaitHook(void* title, void* edx, void* slot) {
	FastBootAtTitle();
	g_titleWait(title, edx, slot);
}

// The game checks each character's regulation files (path in eax, character code std::string
// in esi, extension in edi) by hashing a fresh read against a table that has no entries for
// the PS3/Vita characters whose files ship anyway: BLC (Kuro), CMG (Cole), WHC (Toro). Any
// load of them (the attract demo picks at random) failed the check and the game quit
// ("Error when loading assets"). The real load reads the file separately afterwards.
// MGM (Mega Man) and PCM (Pac-Man) have entries, with the PC data's checksums; GUESTS lets them
// through too rather than list the Complete PC Fix's: the game data fingerprint (GameData.cxx) hashes every guest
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
// The current battle is the forced Versus match (TakeForcedBattle), not the attract demo or a local fight.
bool g_netBattle;
GGPOPlayerHandle g_netLocalHandle, g_netRemoteHandle;
int g_netDelay; // the local input delay set on the session
char g_remoteIp[32] = "127.0.0.1";
int g_localPort = 7001;
int g_remotePort = 7000;
const char* g_netStatus = "idle";
int g_lastPing;         // the last round trip GGPO measured to the peer, in ms (0: none yet)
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
	int frames = 0, late = 0, rollbacks = 0, resims = 0, deepest = 0, run = 0, heldAt = 0;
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
		          deepest, resims, held - heldAt, ping, g_netDelay);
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
// The opponent is gone: why, for DrawOverlay to end the netplay (outside GGPO's callbacks).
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

struct GgpoCounts { int saves, loads, resims; } g_ggpoCounts;

} // namespace

int HeldSoundFrame() {
	static const bool hold = getenv("SFXT_SOUND_HOLD") != nullptr;
	int frame = 0;
	return hold && g_ggpo && GGPO_SUCCEEDED(ggpo_get_last_confirmed_frame(g_ggpo, &frame)) ? frame : INT_MAX;
}

namespace {
// The checksum of the newest saved frame (the F9 menu).
int g_netLastFrame;
unsigned g_netLastChecksum;

// Desync check, live. Every kSumEvery-th frame's gameplay checksum is kept as last saved (a resim saves it again). Once
// no rollback can reach it (kFinalLag frames on; GGPO predicts at most 8) it is final and logged as
// "net: final frame <n> checksum <sum>": the two copies' logs of a battle must agree line for line.
constexpr int kSumEvery = 10, kFinalLag = 12;
struct Checkpoint {
	int frame = -1;
	unsigned sum = 0;
	bool final = false;
};
std::array<Checkpoint, 8> g_checkpoints;

// Each final checksum, once: logged.
void FinalizeChecksums(int now) {
	for (Checkpoint& c : g_checkpoints) {
		if (c.frame < 0 || c.final || c.frame > now - kFinalLag) continue;
		c.final = true;
		Log("net: final frame %d checksum %08x (%d rollbacks)", c.frame, c.sum, g_ggpoCounts.loads);
	}
}

void ResetChecksums() {
	for (Checkpoint& c : g_checkpoints) c = {};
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
	g_soundFight = g_netFought;
	g_soundFrame = g_netFought ? g_simFrame : ++g_introSoundFrames;
	{
		const SoundFrame sounds(g_sounds); // a simulated frame: its sounds are stubs, synced by the frame driver
		g_sounds.BeginFrame();             // its stubs that reached their end end (and run their voice chain) here
		result = GameUpdate(systemPtr);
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
	return true;
}
void __cdecl GgpoFree(void* buffer) { free(buffer); }
// GGPO exits the process on a failed assertion (its ASSERT calls exit(1)): the line, and the log on disk, first.
void __cdecl GgpoAssert(const char* message) {
	Log("ggpo: %s", message);
	FlushLog();
}

// A gameplay checksum with the sim's random number stream folded in (FNV-1a over its seed), on a build whose
// voices are part of the sim (VoicesInSim: Community). Elsewhere (Steam, the F9 test match path) the voice draws
// still differ per machine, so hashing them would report desyncs.
unsigned WithSimRng(unsigned sum) {
	if (!VoicesInSim()) return sum;
	for (int shift = 0; shift < 32; shift += 8) sum = (sum ^ ((g_simRng >> shift) & 0xFF)) * 16777619u;
	return sum;
}

// A final-able checkpoint of this frame: its gameplay checksum with the sim stream (the last one saved is kept until
// final: a resimulation saves it again), and the F9 menu's.
unsigned TakeCheckpoint(System& system, int frame) {
	Checkpoint& c = g_checkpoints[frame / kSumEvery % g_checkpoints.size()];
	c = {frame, WithSimRng(system.GameplayChecksum()), false};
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
	++g_ggpoCounts.saves;
	g_simFrame = frame;
	System system(g_system);
	if (!g_netSkipSave) {
		system.RecordAll(static_cast<DWORD>(frame));
		RecordExtra(system, static_cast<DWORD>(frame));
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

void RestoreFrame(DWORD frame) {
	if (g_inFightRing[frame % g_inFightRing.size()]) {
		ReturnToFight(g_system);
		const auto& request = g_requestRing[frame % g_requestRing.size()];
		BYTE* machine = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(g_system) + 0x24);
		std::copy_n(request.begin(), 4, machine + 0x38);
		std::copy(request.begin() + 4, request.end(), machine + 0x74);
	}
	System system(g_system);
	system.RestoreAll(frame);
	RestoreExtra(system, frame);
	if (g_padInput) std::copy(g_padRing[frame % g_padRing.size()].begin(), g_padRing[frame % g_padRing.size()].end(), g_padInput + kPadStateBegin);
	system.RestoreRng(frame);
	g_simRng = g_simRngRing[frame % g_simRngRing.size()];
	g_sounds.Restore(g_stubRing[frame % g_stubRing.size()]);
	SoundsRestored(static_cast<int>(frame));
	if (g_soundLog) Log("sound: restore frame %lu", frame);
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

// Every slot's pad for the frame GGPO runs now: the pair's (or the sync test's) two 4-byte inputs, this copy's own
// included.
GGPOErrorCode SynchronizedPads(Pads& pads) {
	const hitch::Timer timer(net::FramePart::GgpoInput);
	pads = {};
	DWORD two[2] = {0, 0};
	int disconnect = 0;
	const GGPOErrorCode r = ggpo_synchronize_input(g_ggpo, two, sizeof(two), &disconnect);
	if (GGPO_SUCCEEDED(r)) pads = {two[0], two[1], 0, 0};
	return r;
}

// Sim one frame with the inputs GGPO hands back (a replayed frame during rollback).
bool __cdecl GgpoAdvance(int /*flags*/) {
	++g_ggpoCounts.resims;
	g_rollbackPeak.Replayed();
	g_netWindow.maxDepth = (std::max)(g_netWindow.maxDepth, g_rollbackPeak.burst);
	Pads pads{};
	SynchronizedPads(pads);
	g_netSkipSave = g_netSkipFrames > 0;
	if (g_netSkipSave) --g_netSkipFrames;
	else if (!g_netSkipResim) {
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
	Log("ggpo: event %d", static_cast<int>(e->code));
	switch (e->code) {
		case GGPO_EVENTCODE_SYNCHRONIZING_WITH_PEER: g_netStatus = "synchronizing..."; break;
		case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER: g_netStatus = "synchronized"; break;
		case GGPO_EVENTCODE_RUNNING: g_netStatus = "connected - play!"; break;
		case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER:
			g_netStatus = "peer disconnected";
			g_netMode = false;
			EndNetplaySounds(); // the battle runs locally from its next update
			// Only a battle's session: one opened before the battle is not idled through loading screens, and is replaced anyway.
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

// The sidecar's GGPO callbacks, for every session it opens (the synctest and the pair).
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

// The netplay's state for a new peer session. Not the synctest's: it runs without any of this.
void ResetForSession() {
	g_netStepped = false;
	g_pacer.InitDefaults();
	g_pacer.continuous = true;
	g_pacer.riftGain = 2.0 / 120.0;
	g_paceShiftMs = g_paceAppliedMs = 0;
	g_netStalled = false;
	g_syncWaitSince = 0;
	++g_netSession;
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
		static const bool fireballs = getenv("SFXT_ROOM_FIREBALLS") != nullptr; // a fireball war, a fireball in 3 of 4 macros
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

// Once per battle frame, as Ember's StepPacing: books what the limiter applied, samples the
// rift (a held frame's pair is stale: the controller drops it and the next 45), and asks for
// the next frame's shift.
void Pace() {
	g_pacer.OnShiftApplied(g_paceAppliedMs);
	g_paceAppliedMs = 0;
	if (g_netStalled) g_pacer.OnPredictionStall();
	else if (GGPONetworkStats stats{}; GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)))
		g_pacer.OnRiftSample(stats.timesync.local_frames_behind, stats.timesync.remote_frames_behind);
	if (g_pacer.outstandingMs < 0) g_pacer.outstandingMs = 0; // the side behind waits for the other
	g_paceShiftMs = g_pacer.NextShiftMs();
}

int NetplayFrame(void* systemPtr) {
	g_netStepping = true;
	GgpoIdle(g_ggpo);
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
	static const bool bot = getenv("SFXT_BOT") != nullptr;
	// Outside a running round the game ignores the pads; sending none keeps the remote's
	// predictions right there, so no rollback reaches back into a KO or an intro, whose
	// animation-driven flow a resim does not reproduce.
	System sim(systemPtr);
	const bool live = RoundRunning(sim) && InFight(systemPtr);
	GGPOErrorCode r = GGPO_OK;
	{
		const hitch::Timer timer(net::FramePart::GgpoInput);
		DWORD local = bot ? BotPads() : LivePad(); // this peer's controller
		if (!live) local = 0;
		if (!GGPO_SUCCEEDED(r = ggpo_add_local_input(g_ggpo, g_netLocalHandle, &local, sizeof(local)))) return stall(r);
	}
	// Both slots, this copy's own included, from the synchronised input.
	Pads pads{};
	if (!GGPO_SUCCEEDED(r = SynchronizedPads(pads))) return stall(r);
	FinalizeChecksums(g_simFrame);
	g_ggpoPads = pads;
	g_ggpoInject = true;
	int result = NetSimUpdate(systemPtr);
	g_ggpoInject = false;
	GgpoAdvanceFrame(g_ggpo);
	HudResync();
	SyncSounds();
	g_netStepping = false;
	g_netStepped = true;
	return result;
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

void CloseGgpo() {
	if (g_ggpo) ggpo_close_session(g_ggpo);
	g_ggpo = nullptr;
}

// The pair's session ends (its opponent is gone): the rest is this copy's alone.
void EndNetplay() {
	CloseGgpo();
	g_netMode = false;
	EndNetplaySounds(); // also for a frame that ran stubbed after the disconnect event
	g_netStatus = "idle";
	Log("netplay: session closed");
}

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
	const LONG attached = DetourAttach(reinterpret_cast<void**>(&g_effectTick), reinterpret_cast<void*>(&EffectTickHook));
	Log("effect tick: resims skip it (hooked at %p, attach %ld)", found, attached);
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
	const LONG attached = DetourAttach(reinterpret_cast<void**>(&g_actorUpdate), reinterpret_cast<void*>(&ActorUpdateHook));
	Log("decor resim: skipped (actor update hooked at %p, attach %ld)", found, attached);
}

int Update(void* systemPtr) {
	if (!g_gameThread)
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_gameThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
	InterlockedIncrement(&g_updates);
	static const bool lab = getenv("SFXT_LAB") != nullptr;
	g_hudStepped = g_stress || g_watch || g_ggpoWindow || g_netMode || g_ggpo || lab;
	if (!g_hudStepped) {
		if (g_hud) { // the stepped battle's cockpit goes with it; its next battle may be one the sidecar does not step
			g_hud = nullptr;
			g_hudSaved.reset();
		}
		// SFXT_SOUND_LOG=baseline: the sound baseline, an offline battle the game runs alone with the bot on both pads.
		static const bool soundBots = g_soundLog && !strcmp(getenv("SFXT_SOUND_LOG"), "baseline");
		if (soundBots) {
			System offline(systemPtr);
			const bool running = RoundRunning(offline);
			g_ggpoPads = {running ? BotPads(0) : 0, running ? BotPads(1) : 0, 0, 0};
			g_ggpoInject = true;
		}
		const int result = GameUpdate(systemPtr);
		g_ggpoInject = false;
		if (g_soundLog) AuditNativeSounds();
		return result;
	}
	System system(systemPtr);
	const bool forced = TakeForcedBattle();
	// A rematch runs on the same System: a new forced battle starts over as a new System does.
	if (systemPtr != g_system || forced) {
		g_system = systemPtr;
		g_frame = 0;
		g_inputs.clear();
		g_extraState.clear();
		g_actionComponents.clear();
		g_fighterOrder.clear();
		g_voiceComponents.clear();
		guests::BattleReset();
		g_timeState = nullptr;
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
		g_netBattle = forced;
		if (g_netBattle) PatchProjectileCamera();
		// A fresh session for the forced battle, so both copies count its frames from 0; also after the old session timed
		// out: a copy that loads first has already left it.
		if (forced && g_ggpo) OpenSession(g_netHost);
		// Set here, after the CRT's own startup has written it.
		*reinterpret_cast<void**>(Rebase(g_build->purecallHandler)) = EncodePointer(reinterpret_cast<void*>(PurecallLogger));
		Log("battle System %p%s", systemPtr, forced ? " (forced Versus)" : "");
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
	const int result = Update(systemPtr);
	InterlockedExchange(&g_inUpdate, 0);
	hitch::UpdateEnd(0, g_netMode ? g_simFrame : -1, hitch::On() ? SceneName(systemPtr) : nullptr); // the RTTI walk only when a line can use it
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

// Netplay menu (F9 toggles it): a direct GGPO match between two copies for rollback testing. (ImGui_ImplWin32_WndProcHandler
// is declared at global scope by imgui_impl_win32.h.)
HWND g_gameWindow;
WNDPROC g_origWndProc;
bool g_menuOpen;

LRESULT CALLBACK WndProcHook(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
	if (msg == WM_KEYDOWN && w == VK_F9) g_menuOpen = !g_menuOpen;
	if (msg == WM_KEYDOWN && w == VK_F8 && !(l & 0x40000000)) g_screen.shown = !g_screen.shown;
	// Feed ImGui only while the menu is open, so normal play keeps every input.
	if (g_menuOpen && ::ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) return 1;
	// B164: key-ups reach the game even while open. Its keyboard is fed by these messages: an Enter that opened the menu
	// would otherwise stay held in the game after it closed. A key-up only releases; ImGui has had it above.
	if (g_menuOpen && (msg == WM_KEYDOWN || msg == WM_CHAR || (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST))) return 0;
	return CallWindowProcW(g_origWndProc, hwnd, msg, w, l);
}

void StartNetplay(bool host); // defined with the GGPO session below

// The F9 window's own Host and Join are a developer's test only (no build check between the copies): SFXT_NET_WINDOW=1
// turns them on. Without it the window shows the match's figures alone.
bool NetWindowTests() {
	static const bool on = [] {
		const char* v = getenv("SFXT_NET_WINDOW");
		return v && !strcmp(v, "1");
	}();
	return on;
}

// The test match's own controls (NetWindowTests): the other copy's address and both ports, then Host on one copy and Join
// on the other.
void DrawNetplayTests() {
	ImGui::Separator();
	ImGui::InputText("remote IP", g_remoteIp, sizeof(g_remoteIp));
	ImGui::InputInt("local port", &g_localPort);
	ImGui::InputInt("remote port", &g_remotePort);
	if (ImGui::Button("Host (P1)", {140, 0})) StartNetplay(true);
	ImGui::SameLine();
	if (ImGui::Button("Join (P2)", {140, 0})) StartNetplay(false);
}

void DrawNetplayMenu() {
	ImGui::SetNextWindowPos({40, 40}, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize({320, 0}, ImGuiCond_FirstUseEver);
	ImGui::Begin("SFxT Netplay (F9)", &g_menuOpen, ImGuiWindowFlags_NoCollapse);
	ImGui::TextUnformatted("GGPO rollback test match");
	if (NetWindowTests()) DrawNetplayTests();
	else ImGui::TextWrapped("This window's test match is for development (SFXT_NET_WINDOW=1).");
	ImGui::Spacing();
	ImGui::Text("status: %s", g_netStatus);
	if (g_netMode) {
		ImGui::Text("round %lu, confirmed frame %d", g_netRound, g_netLastFrame);
		ImGui::Text("checksum %08x  (must match your peer's)", g_netLastChecksum);
		ImGui::Text("rollbacks %d, resim frames %d", g_ggpoCounts.loads, g_ggpoCounts.resims);
		ImGui::Text("held frames %d, refused rollbacks %d", g_netStalls, g_netRefused);
	}
	if (NetWindowTests()) ImGui::TextDisabled("Both force the same match, then play.");
	ImGui::End();
}

// Start a direct-UDP GGPO match. Host is P1, join is P2 (both peers must agree), so the local pad always drives the right
// side. The remote endpoint is the other copy's IP:port.
void StartNetplay(bool host) {
	CloseGgpo();
	g_lastPing = g_pingCount = 0; // a new peer
	OpenSession(host);
}

// GGPO's sockets need winsock, which nothing else of the game may have started. Not in DllMain: WSAStartup may load
// DLLs, which the loader lock forbids there.
void Winsock() {
	static WSADATA wsa;
	static const int started = WSAStartup(MAKEWORD(2, 2), &wsa);
	(void)started;
}

// A fresh GGPO session, so both peers count a new battle's frames from 0 (one kept
// across matches starts the next battle a frame apart on each peer).
void OpenSession(bool host) {
	CloseGgpo();
	g_netHost = host;
	ResetForSession();
	Winsock();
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
	// Input delay, as in Ember only for this copy's own inputs: Auto takes it from the median round trip the last session
	// measured to this peer, as UMvC3 Ember does: the one-way latency plus a frame, 2 to 4 frames, rollback covers the
	// rest (Ember's bands gave 2-3 at 150-180 ms, rollbacks long enough to look teleporty). 2 before any ping.
	// SFXT_DELAY=N (0..8) overrides; anything else is ignored. The rules are DelayChoice's.
	const char* delayEnv = getenv("SFXT_DELAY");
	net::DelayInputs delay;
	delay.override = net::ParseDelayOverride(delayEnv);
	if (delayEnv && !delay.override)
		Log("netplay: SFXT_DELAY=\"%s\" ignored (a whole number of frames, 0 to %d)", delayEnv, net::kMaxDelayOverride);
	delay.pings = {std::vector<int>(g_pings, g_pings + (std::min)(g_pingCount, 16))};
	const net::DelayChoice d = net::ChooseDelay(delay);
	g_netDelay = d.frames;
	g_netWindow = {};
	ggpo_set_frame_delay(g_ggpo, g_netLocalHandle, g_netDelay);
	ggpo_set_disconnect_timeout(g_ggpo, 10000); // loading screens may not Present (no idle)
	g_netMode = g_extra = true; // a rollback must restore the fighters' tail too
	g_netStatus = host ? "hosting, waiting for P2..." : "joining, connecting...";
	static constexpr const char* kDelaySources[] = {"SFXT_DELAY", "auto", "no ping"};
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
	if (g_peerLost) {
		Log("netplay: %s", g_peerLost);
		g_netBattle = false; // the rest of this battle is local
		EndNetplay();
		g_peerLostShown = g_peerLost;
		g_peerLostAt = GetTickCount();
		g_peerLost = nullptr;
	}
	if (g_netMode && g_ggpo && !g_netStepped && quiet > 30) GgpoIdle(g_ggpo);
	if (GGPONetworkStats stats{}; g_netMode && g_ggpo && GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)) &&
	                              stats.network.ping > 0 && stats.network.ping < 1000) // longer is a stall (a loading screen), not a route
	{
		g_lastPing = stats.network.ping; // the next battle's input delay
		g_netWindow.Ping(g_lastPing);
		if (static DWORD sampledAt; GetTickCount() - sampledAt >= 1000) sampledAt = GetTickCount(), g_pings[g_pingCount++ % 16] = g_lastPing;
	}
	if (device != g_overlayDevice) {
		if (g_overlayDevice) {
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
	io.FontGlobalScale = desc.Height > 720 ? desc.Height / 720.0f : 1.0f; // ImGui's default font, scaled for the picture
	// The game hides the Windows cursor: while the menu is open ImGui draws its own into the frame (it shows in every
	// display mode and under Proton), and its Win32 backend sets the Windows one to none. Otherwise the backend leaves the
	// game's cursor alone.
	io.MouseDrawCursor = g_menuOpen;
	if (g_menuOpen) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
	ImGui_ImplDX9_NewFrame();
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
	// The stats: bottom centre, clear of the health bars, the F9 menu and the timer.
	// In a netplay battle, Ember's three cells (ping, deepest rollback of the last second, input delay) and why
	// the game is frozen; the lab readout only for the stress and watch labs.
	if (g_netMode && g_ggpo) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		GGPONetworkStats stats{};
		const int ping = GGPO_SUCCEEDED(ggpo_get_network_stats(g_ggpo, g_netRemoteHandle, &stats)) && stats.network.ping > 0 ? stats.network.ping : -1;
		if (ping >= 0) ImGui::Text("PING %d ms", ping);
		else ImGui::TextUnformatted("PING -");
		ImGui::SameLine(0, 24);
		ImGui::Text("ROLLBACK %df", g_rollbackPeak.Recent());
		ImGui::SameLine(0, 24);
		ImGui::Text("DELAY %df", g_netDelay);
		if (GetTickCount() - g_netHeldAt < 250) ImGui::TextColored({1, 0.77f, 0.38f, 1}, "Waiting for opponent");
		ImGui::End();
	} else if (g_peerLostShown && GetTickCount() - g_peerLostAt < 10000) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		ImGui::TextColored({1, 0.77f, 0.38f, 1}, "Match over: %s. Pause to leave the match.", g_peerLostShown);
		ImGui::End();
	} else if (g_stress || g_watch) {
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
	ImGui::Render();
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
	// the game's back after (the game caches its states: a changed one behind its back breaks its next frame).
	struct DrawState {
		DWORD colourWrite, clipPlanes, vertexBlend, indexedBlend, srgbWrite, texTransform, texCoord, maxMip, srgbTexture;
		UINT streamFreq;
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

// Who drives the battles of this process, decided once (ChooseBattleOwner) and nowhere else: the sidecar's own netcode
// (its battle step, pads, sounds, HUD, seed and item hooks, its resim patches, the F9 pair and FRaccie's lab), or, under
// SFXT_SYNCTEST in a lab build, the rollback core (src/lab/SyncTestLab: its own hooks in one transaction, GameBattle,
// the synctest). The two never both hook a battle: the core's commit verifies every prologue, so a hook the sidecar left
// on one of its targets fails it whole.
enum class BattleOwner { Sidecar, RollbackLab };

// The sidecar's netcode hooks, attached inside the caller's open transaction. Both resim patches are no-ops outside a
// resim, so they go in at boot: a DetourAttach suspends the threads, which mid-match is a hitch.
void AttachSidecarNetcode() {
	PatchEffectTick();
	PatchDecorResim();
	g_update = reinterpret_cast<UpdateFn>(Rebase(g_build->systemUpdate));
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
	g_matchSeed = reinterpret_cast<MatchSeedFn>(Rebase(g_build->matchSeed));
	DetourAttach(reinterpret_cast<PVOID*>(&g_matchSeed), reinterpret_cast<PVOID>(MatchSeedHook));
	g_itemActorCtor = reinterpret_cast<ItemActorCtorFn>(Rebase(g_build->itemActorCtor));
	DetourAttach(reinterpret_cast<PVOID*>(&g_itemActorCtor), reinterpret_cast<PVOID>(ItemActorCtorHook));
}

const char* Switch(const char* name) {
	return getenv(name);
}

#if SFXT_WITH_LAB
BattleOwner ChooseBattleOwner() {
	return lab::SyncTestRequested(&Switch) ? BattleOwner::RollbackLab : BattleOwner::Sidecar;
}

// The lab lives for the process; the game's lab battle is the forced Versus (SFXT_FORCE_PICKS, Match.cxx).
void StartRollbackLab() {
	std::string why;
	const std::optional<lab::LabOptions> options = lab::ReadLabOptions(&Switch, &why);
	if (!options) {
		Log("lab: not started (%s): battles run the game's own update", why.c_str());
		return;
	}
	const auto log = [](std::string_view line) { Log("%.*s", static_cast<int>(line.size()), line.data()); };
	if (!lab::InstallSyncTestLab(*options, log, &TakeForcedBattle, &guests::ResetCaches, instance::DataDir(), &why))
		Log("lab: not installed (%s): battles run the game's own update", why.c_str());
}
#else
BattleOwner ChooseBattleOwner() {
	return BattleOwner::Sidecar;
}
void StartRollbackLab() {}
#endif

} // namespace

bool NetplayBattle() { return g_netMode && g_ggpo && g_netBattle; }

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
	DetourRestoreAfterWith();
	OpenLog();
	Log("sidecar: data dir %s", instance::Utf8(instance::DataDir()).c_str());
	AddVectoredExceptionHandler(1, CrashLogger);
	CloseHandle(CreateThread(nullptr, 0, HangWatchdog, nullptr, 0, nullptr));
	// One game per player (OneGame.hxx): the game keeps the claim its start made, so it outlives the launcher. No DLL is
	// loaded by it either.
	if (wchar_t several[2]; !GetEnvironmentVariableW(L"SFXT_INSTANCE", several, 2)) xlive::HoldOneGame(); // unset or empty
	if (const char* stress = getenv("SFXT_ROLLBACK_STRESS")) g_stress = atoi(stress);
	g_watch = getenv("SFXT_WATCH") != nullptr;
	g_checkAll = getenv("SFXT_CHECK_ALL") != nullptr;
	g_extra = getenv("SFXT_EXTRA") != nullptr;
	if (const char* g = getenv("SFXT_GGPO")) g_ggpoWindow = atoi(g);
	g_soundLog = getenv("SFXT_SOUND_LOG") != nullptr;
	g_double = getenv("SFXT_DOUBLE") != nullptr;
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
	if (!g_build) {
		Log("sidecar: unsupported SFTK.exe build (or still SteamStub-packed), nothing hooked");
		return TRUE;
	}
	Log("sidecar: SFxT Ember %s, %s build", SFXT_EMBER_VERSION, g_build->name);
	// Before the exe's entry point: the game reads its render-thread flag once, at its start (Instance.hxx).
	instance::DisableRenderingThread();
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name)) {
		instance::Apply(*online);
		colours::Apply(*online); // before the exe's entry point builds the palette and the DLC colour map
		guests::Apply(*online);  // after the overlay's hooks (the gate files), before the title reads const.lua
	}
	else Log("sidecar: no online addresses for the %s build; multi-instance and save xuid left as they are", g_build->name);
	const BattleOwner owner = ChooseBattleOwner();
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	documents::Attach(); // SFXT_DOCUMENTS=instance: the instance's own saves and config (UNLOCK, SAVES.md recipe A)
	if (owner == BattleOwner::Sidecar) AttachSidecarNetcode();
	g_titleWait = reinterpret_cast<TitleStateFn>(Rebase(g_build->titleWait));
	DetourAttach(reinterpret_cast<PVOID*>(&g_titleWait), reinterpret_cast<PVOID>(TitleWaitHook));
	g_integrity = Rebase(g_build->integrityCheck);
	DetourAttach(reinterpret_cast<PVOID*>(&g_integrity), reinterpret_cast<PVOID>(IntegrityHook));
	g_frameEnd = reinterpret_cast<FrameEndFn>(Rebase(g_build->frameEnd));
	DetourAttach(reinterpret_cast<PVOID*>(&g_frameEnd), reinterpret_cast<PVOID>(FrameEndHook));
	AttachMatchHooks();
	const char* overlay = getenv("SFXT_OVERLAY");
	if (!overlay || atoi(overlay)) {
		g_create9 = reinterpret_cast<Create9Fn>(DetourFindFunction("d3d9.dll", "Direct3DCreate9"));
		if (g_create9) DetourAttach(reinterpret_cast<PVOID*>(&g_create9), reinterpret_cast<PVOID>(Create9Hook));
	}
	LONG error = DetourTransactionCommit();
	// The guests' Mega Man and Pac-Man load through IntegrityHook: without the hooks, no guest (I10), before the
	// fingerprint below reads the state.
	if (error) guests::Withdraw("the sidecar's hooks did not go in");
	// The data fingerprint reads every gameplay file once: off the game's threads, through the file hooks attached above.
	// Started after AttachSounds, whose results (VoicesInSim) it hashes, whatever the commit gave; it runs once DllMain has
	// returned.
	CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return LogGameData(), 0; }, nullptr, 0, nullptr));
	Log("sidecar loaded: image %p, stress %d, overlay %s, hook %s, battles driven by %s", GetModuleHandleW(nullptr), g_stress,
	    g_create9 ? "on" : "off", error ? "FAILED" : "ok", owner == BattleOwner::Sidecar ? "the sidecar" : "the rollback core's lab");
	if (owner == BattleOwner::RollbackLab) StartRollbackLab(); // its own transaction, after the port base's
	return TRUE;
}
