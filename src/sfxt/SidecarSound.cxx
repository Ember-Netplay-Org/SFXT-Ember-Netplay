// Battle sounds in netplay (SidecarSound.hxx, net/SoundStubs.hxx): the Actor's sound hooks, moved from Sidecar.cxx.
#include "SidecarSound.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <vector>

#include "Hitch.hxx"
#include "OnlineBuild.hxx"
#include "PatchCode.hxx"
#include "Sfxt.hxx"

namespace sfxt {

// Battle sounds in netplay (net/SoundStubs.hxx): stubs inside a netplay simulated frame, the Actor's own sounds
// everywhere else. The stubs are on in an RAII SoundFrame around the simulated update (NetSimUpdate, which only netplay
// and lab battles run, and the sync test's GgpoFrame), not decided from game state; each frame driver calls SyncSounds
// after it, and EndNetplaySounds where a netplay battle turns local. Nothing else turns the stubs on.
namespace {
using SoundPlayFn = DWORD(__thiscall*)(void* actor, int category, int a, int b, int cue, int e);
using SoundHandleFn = int(__thiscall*)(void* actor, DWORD handle);
using SoundActorDtorFn = void(__thiscall*)(void* actor);
SoundPlayFn g_soundPlay;
SoundHandleFn g_soundStop, g_soundPlaying, g_soundCue;
SoundActorDtorFn g_soundActorDtor;
} // namespace
// The frame number a stub records (the log's): the GGPO frame once it steps, before the first FIGHT the netplay frames
// run so far (no GGPO frame moves there; NetSimUpdate counts them).
int g_soundFrame, g_introSoundFrames;
bool g_soundFight;

namespace {

// BETA13 (net/SoundStubs.hxx): the Actor's SetCallback and SetPosition (OnlineBuild sound columns; null on a build
// without them, where a stub keeps only Play and Stop). The game's functor, as SetCallback takes it by
// value (0x489460's: 0xE318C0, release, clone, storage, invoke; the callee destroys it with release(storage)).
struct GameFunctor {
	uintptr_t vftable, release, clone;
	uint32_t* storage;
	uintptr_t invoke;
};
using SoundSetCallbackFn = int(__thiscall*)(void* actor, DWORD handle, GameFunctor functor);
using SoundSetPositionFn = int(__thiscall*)(void* actor, DWORD handle, const float* xyzw);
using SoundStopCategoriesFn = void(__fastcall*)(int first, void* edx, void* actor, int last);
SoundSetCallbackFn g_soundSetCallback;
SoundSetPositionFn g_soundSetPosition;
SoundStopCategoriesFn g_soundStopCategories;
uintptr_t g_binderInvoke;
std::array<uintptr_t, 3> g_followedCallbacks; // the render-side callbacks Sync runs (any other is not kept on a stub)

// The Actor's players (C 0x87AE70 / 0x87AF40 at 0x87AE91-0x87AEBF, the same walk in 0x49BE30): category c's are a
// vector of 8-byte {player*, control} at actor + 0x54 + 0x10 * c (13 categories), and a handle's serial (handle >> 16) is
// the player's u16 at +0x3C. The tick (C 0xB0F490) reads the player's cue at +0x38 (-1: ended), its CRI player at +0x10
// and its position at +0x50.
constexpr size_t kActorPlayers = 0x54, kCategoryPlayers = 0x10, kPlayerEntry = 8, kPlayerSerial = 0x3C, kPlayerCue = 0x38,
                 kPlayerCri = 0x10, kPlayerPosition = 0x50;
constexpr unsigned kSoundCategories = 13;
struct CategoryPlayers {
	BYTE* const* vector; // {begin, end}
	size_t Count() const { return static_cast<size_t>(vector[1] - vector[0]) / kPlayerEntry; }
	BYTE* At(size_t i) const { return *reinterpret_cast<BYTE* const*>(vector[0] + kPlayerEntry * i); }
};
CategoryPlayers PlayersOf(void* actor, unsigned category) {
	return {reinterpret_cast<BYTE* const*>(static_cast<BYTE*>(actor) + kActorPlayers + category * kCategoryPlayers)};
}

} // namespace

// SFXT_SOUND_LOG=1: one line per Play (what the game asked, what it got and how) and per Stop, for the AUDIO runs.
bool g_soundLog;

namespace {
void LogSoundPlay(const char* how, const net::SoundArgs& s, DWORD handle) {
	// The tag is the last simulated netplay frame: the play's own inside a frame, the one before it outside.
	if (g_soundLog)
		Log("sound: play %s actor %p cat %d a %d b %d cue %d e %d -> %08lx %s %d", how, s.actor, s.category, s.a, s.b, s.cue, s.e, handle,
		    g_soundFight ? "frame" : "intro", g_soundFrame);
}

// SFXT_SOUND_LOG: by-handle calls with a real handle inside a simulated frame. Such a sound was started outside the
// frames (an announcer call), so its answer is this machine's: a battle's line with none says no frame read one.
unsigned g_realInFrame;
void CountRealInFrame(DWORD handle) {
	if (g_soundLog && handle && !net::IsStubHandle(handle) && g_sounds.Stubbing()) ++g_realInFrame;
}

// The Actor's player of a handle, as its lookups find it (category, index, serial), or null.
BYTE* SoundPlayer(void* actor, DWORD handle) {
	const unsigned category = handle & 0xFF, index = (handle >> 8) & 0xFF;
	if (!handle || category >= kSoundCategories) return nullptr;
	const CategoryPlayers players = PlayersOf(actor, category);
	if (index >= players.Count()) return nullptr;
	BYTE* player = players.At(index);
	return player && *reinterpret_cast<const WORD*>(player + kPlayerSerial) == (handle >> 16) ? player : nullptr;
}

// A sound's start time. The Actor's Play only queues the start; the game's sound phase (C 0x79F060, once a frame) runs it
// (C 0x79DC90: CRI SetCueIndex and Start, the one Start call in the exe, C 0x79DD2C), and the start (C 0x5F1840) reads
// the CRI player's start time in ms at its +0x48: the field criAtomExPlayer_SetStartTime sets, which the game itself
// never writes (0 from the player's creation). The CRI player of an Actor's player P: P+0x10 is a shared_ptr to the
// game's Sound::Player, whose first field is its implementation, whose first field is the CRI handle. Community Fix
// v1.1 fc1d9604, by disassembly (2026-12-02); run on the Complete PC Fix v1.2 (13d70093, the same code but for
// two bytes). Steam: not ported (OnlineBuild::criStartMs is 0 there). The value stays on the player, so once one was set every later Play of
// ours sets its own (0 unless late).
size_t g_criStartMs; // OnlineBuild::criStartMs; 0: the build's layout is not verified, nothing is written
bool g_startTimesSet;
unsigned g_startTimeMisses;
bool SetStartMs(void* actor, DWORD handle, int ms) {
	if (!g_criStartMs || (!ms && !g_startTimesSet)) return false;
	const BYTE* player = SoundPlayer(actor, handle);
	BYTE* cri = nullptr;
	if (player)
		if (const BYTE* const* shared = *reinterpret_cast<const BYTE* const* const*>(player + kPlayerCri))
			if (const BYTE* impl = *shared) cri = *reinterpret_cast<BYTE* const*>(impl);
	if (!cri) {
		++g_startTimeMisses;
		return false;
	}
	*reinterpret_cast<int*>(cri + g_criStartMs) = ms;
	if (ms) g_startTimesSet = true;
	return true;
}
// SFXT_SOUND_START_MS (a test's): every sound of an offline battle starts this far into its cue, the proof that the
// start time works (with SFXT_SOUND_LOG=baseline the native lines show each sound that much shorter).
int g_testStartMs;

using VoiceEventFn = int(__stdcall*)(BYTE* component, int event, int flag);
VoiceEventFn g_voiceEvent; // the voice event the chain calls

// The object of the weak_ptr {object, counter} at `at` while a strong reference is left, else null (none taken).
BYTE* Alive(const BYTE* at) {
	if (!at) return nullptr;
	BYTE* object = *reinterpret_cast<BYTE* const*>(at);
	const BYTE* counter = *reinterpret_cast<BYTE* const*>(at + 4);
	return object && counter && *reinterpret_cast<const LONG*>(counter + 4) > 0 ? object : nullptr;
}

// THE END (net/SoundStubs.hxx): a cue's length from its ACB's CueTable, as the CRI calls the game links read it (see
// OnlineBuild.cxx's stub-end notes): the registry entry `sheet` (under the registry's lock, as 0x79E760), its
// CriAtomExAcbHn, the CueTable row `cue`, its Length column (big-endian ms). 0: no such sheet, cue or column, or a
// looping cue (no length). The lengths are part of the sim, so the battle voice ACBs (<CHR>_CV*_E/J.acb) are gameplay
// files of the room's fingerprint (patch/manifest.json): two machines in one room read the same CueTables.
uintptr_t g_cueSheets; // the variable holding the registry
uint32_t CueLengthMs(int sheet, int cue) {
	BYTE* registry = g_cueSheets ? *reinterpret_cast<BYTE**>(g_cueSheets) : nullptr;
	if (!registry || sheet < 0 || cue < 0) return 0;
	auto* lock = reinterpret_cast<CRITICAL_SECTION*>(registry + 40);
	EnterCriticalSection(lock);
	uint32_t ms = 0;
	BYTE* const* entries = reinterpret_cast<BYTE* const*>(registry + 8);
	if (static_cast<size_t>(sheet) < static_cast<size_t>(entries[1] - entries[0]) / 8)
		if (BYTE* object = Alive(entries[0] + 8 * sheet))
			if (BYTE* inner = *reinterpret_cast<BYTE**>(object))
				if (BYTE* acb = *reinterpret_cast<BYTE**>(inner + 28))
					if (BYTE* tables = *reinterpret_cast<BYTE**>(acb + 0xC)) {
						BYTE* reader = tables + 276;
						const BYTE* table = *reinterpret_cast<BYTE**>(reader);
						if (table && static_cast<uint32_t>(cue) < *reinterpret_cast<const uint32_t*>(reader + 40) &&
						    *reinterpret_cast<const WORD*>(table + 20) > 6) {
							const BYTE* row = *reinterpret_cast<BYTE* const*>(table + 4) + cue * *reinterpret_cast<const uint32_t*>(table + 16);
							const WORD* columns = *reinterpret_cast<const WORD* const*>(table + 32);
							ms = _byteswap_ulong(*reinterpret_cast<const uint32_t*>(row + columns[6]));
						}
					}
	LeaveCriticalSection(lock);
	return ms >= 0x7FFFFFFF ? 0 : ms;
}

// The voice chain's chain part (C 0x8AB680 at 0x8AB6DC-0x8AB774), for the voice component whose line ended: unless its
// next event (+0x174) is none, the owner's partner's voice component plays that event (0x8AAFE0, flag 0), except event 3
// while the partner neither answers its vf+0xA0 nor is clear of flags 0x180 at +0x94; the next event is then none. Run
// inside the frame where the stub ended, so 0x8AAFE0's plays are stubs and its random numbers the sim's.
uintptr_t g_voiceOwner, g_voicePartner, g_voiceComponent, g_sharedRelease;
struct GameShared {
	void* object;
	void* counter;
};
void ReleaseShared(GameShared* shared) {
	const uintptr_t release = g_sharedRelease;
	__asm {
		mov eax, shared
		call release
	}
}
// The chain part's two usercalls, as functions of a convention the compiler knows (fastcall: ecx, edx), so no value it
// keeps in a register lives across the game's code: an __asm block that calls out tells clang-cl only of the registers
// it names, and the clang build kept &partner in edx across these calls. 0x8A9FF0: ecx the component, esi the out
// shared_ptr. 0x47CEB0: esi the owner OBJECT (it calls its vf+0x68 with ecx = esi), edi the out shared_ptr. Each thunk
// keeps every register the compiler may hold (ebx, esi, edi) whatever the game's code does with them.
__declspec(naked) void __fastcall VoiceOwnerOf(BYTE* /*component*/, GameShared* /*out*/) {
	__asm {
		push ebx
		push esi
		mov esi, edx
		call dword ptr [g_voiceOwner]
		pop esi
		pop ebx
		ret
	}
}
__declspec(naked) void __fastcall VoicePartnerOf(void* /*owner*/, GameShared* /*out*/) {
	__asm {
		push ebx
		push esi
		push edi
		mov esi, ecx
		mov edi, edx
		call dword ptr [g_voicePartner]
		pop edi
		pop esi
		pop ebx
		ret
	}
}
void RunVoiceChain(BYTE* voice) {
	if (!voice || !g_voiceOwner || !g_voiceEvent || *reinterpret_cast<const int*>(voice + 0x174) == -1) return;
	GameShared owner{}, partner{}, partnerVoice{};
	// As 0x8AB6DC-0x8AB76F: the owner, its partner, the partner's voice component (0x4FC680 stdcall (out, &partner
	// shared_ptr)), and the releases (0x412D90, eax the shared_ptr, null-safe) in the game's order: partner voice,
	// partner, owner.
	VoiceOwnerOf(voice, &owner);
	if (void* ownerObject = owner.object) {
		VoicePartnerOf(ownerObject, &partner);
		if (BYTE* other = static_cast<BYTE*>(partner.object)) {
			reinterpret_cast<void(__stdcall*)(GameShared*, GameShared*)>(g_voiceComponent)(&partnerVoice, &partner);
			if (partnerVoice.object) {
				const int event = *reinterpret_cast<const int*>(voice + 0x174);
				if (g_soundLog) Log("sound: voice chain: voice %p ends, partner voice %p plays event %d", voice, partnerVoice.object, event);
				if (event != 3 || reinterpret_cast<int(__thiscall*)(BYTE*)>((*reinterpret_cast<void***>(other))[0xA0 / 4])(other) ||
				    !(*reinterpret_cast<const DWORD*>(other + 0x94) & 0x180))
					g_voiceEvent(static_cast<BYTE*>(partnerVoice.object), event, 0);
				*reinterpret_cast<int*>(voice + 0x174) = -1;
			}
			ReleaseShared(&partnerVoice);
		}
		ReleaseShared(&partner);
	}
	ReleaseShared(&owner);
}

bool g_voiceNoLengthLogged; // this battle's first voice without a length was logged

// The Actor's own Play and Stop, for the real sounds SyncSounds starts and stops.
struct GameSounds final : net::SoundBackend {
	uint32_t Play(const net::SoundArgs& s) override {
		const DWORD handle = g_soundPlay(s.actor, s.category, s.a, s.b, s.cue, s.e);
		LogSoundPlay("synced", s, handle);
		if (handle) SetStartMs(s.actor, handle, 0);
		return handle;
	}
	bool StartLate(const net::Sound& real, uint32_t frames) override {
		// Not a sound without a length (a loop, or a sheet not read), and not past the cue's end (nothing left to play).
		// Not category 0 either: the Actor starts that category's players itself too (its crossfades, C 0x87C570 and
		// 0x87C460), past the Play hook, where a start time left on the player would stay.
		const unsigned long ms = frames * 1000ul / 60, length = CueLengthMs(real.args.a, real.args.b);
		if (!length || ms >= length || real.args.category == 0) return false;
		if (!SetStartMs(real.args.actor, real.handle, static_cast<int>(ms))) return false;
		if (g_soundLog) Log("sound: start %08lx %lu ms in (%u frames late)", static_cast<unsigned long>(real.handle), ms, frames);
		return true;
	}
	void Stop(void* actor, uint32_t handle) override {
		if (g_soundLog) Log("sound: stop synced actor %p handle %08lx", actor, static_cast<unsigned long>(handle));
		g_soundStop(actor, handle);
	}
	// The stub's position and callback on its real sound, after the frame (never inside one: the real player keeps the
	// Actor's default callback, so its tick in the sim runs none of the game's). As the tick (C 0xB0F490): only while the
	// player plays (+0x38 is -1 once it ended), fn(object, &player+0x10 (its CRI player), &player+0x50 (the position)),
	// and a 0 stops the sound.
	void Follow(const net::Sound& real, bool started) override {
		BYTE* player = SoundPlayer(real.args.actor, real.handle);
		if (!player || *reinterpret_cast<const int*>(player + kPlayerCue) == -1) return;
		if (real.position.set && g_soundSetPosition) g_soundSetPosition(real.args.actor, real.handle, real.position.xyzw);
		if (started && g_soundLog)
			Log("sound: follow actor %p handle %08lx (stub %08lx): callback %08lx object %08lx, position %s%.1f %.1f %.1f", real.args.actor,
			    static_cast<unsigned long>(real.handle), static_cast<unsigned long>(real.stub), static_cast<unsigned long>(real.callback.fn),
			    static_cast<unsigned long>(real.callback.object), real.position.set ? "" : "(none) ", real.position.xyzw[0],
			    real.position.xyzw[1], real.position.xyzw[2]);
		if (!real.callback.fn) return;
		using MemberCallback = int(__thiscall*)(uint32_t object, BYTE* cri, BYTE* position);
		if (!reinterpret_cast<MemberCallback>(real.callback.fn)(real.callback.object, player + kPlayerCri, player + kPlayerPosition)) {
			if (g_soundLog) Log("sound: callback stops actor %p handle %08lx", real.args.actor, static_cast<unsigned long>(real.handle));
			g_soundStop(real.args.actor, real.handle);
		}
	}
	// THE END: the Actor's Play is (category, sheet a, cue index b, priority, delay e): the cue's length in frames.
	uint32_t LengthFrames(const net::SoundArgs& s) override {
		const uint32_t ms = CueLengthMs(s.a, s.b);
		if (g_soundLog) Log("sound: length sheet %d cue %d: %lu ms", s.a, s.b, static_cast<unsigned long>(ms));
		// A voice (categories 9-12) with no length never ends: once per battle, as its sheet may still have been loading.
		if (!ms && s.category >= 9 && s.category <= 12 && !g_voiceNoLengthLogged) {
			g_voiceNoLengthLogged = true;
			Log("sound: voice cat %d sheet %d cue %d has no length (0 ms): its stub never ends", s.category, s.a, s.b);
		}
		return ms ? (ms * 60 + 999) / 1000 : 0;
	}
	void ChainEnded(const net::Sound& stub) override {
		if (g_soundLog) Log("sound: chain stub %08lx ends (tick %lu)", static_cast<unsigned long>(stub.handle), static_cast<unsigned long>(stub.end));
		RunVoiceChain(reinterpret_cast<BYTE*>(static_cast<uintptr_t>(stub.callback.object)));
	}
} g_gameSounds;
} // namespace
net::SoundStubs g_sounds(g_gameSounds);
std::array<net::SoundStubState, 128> g_stubRing;

namespace {
// SFXT_SOUND_LOG, a battle the sidecar does not step (offline): how long the game's own sounds play, the baseline the
// netplay lines ("real ... stopped playing after N frames") are read against.
struct NativeSound {
	net::SoundArgs args;
	DWORD handle;
	int since;
};
std::vector<NativeSound> g_nativeSounds;
int g_nativeFrames;
} // namespace

void AuditNativeSounds() {
	++g_nativeFrames;
	const auto ended = std::remove_if(g_nativeSounds.begin(), g_nativeSounds.end(), [](const NativeSound& sound) {
		const BYTE* player = SoundPlayer(sound.args.actor, sound.handle);
		if (player && *reinterpret_cast<const int*>(player + kPlayerCue) != -1) return false;
		Log("sound: native %08lx (cat %d a %d b %d) stopped playing after %d frames of %lu ms", sound.handle, sound.args.category, sound.args.a,
		    sound.args.b, g_nativeFrames - sound.since, static_cast<unsigned long>(CueLengthMs(sound.args.a, sound.args.b)));
		return true;
	});
	g_nativeSounds.erase(ended, g_nativeSounds.end());
}

namespace {
// A netplay battle's sounds from outside the frames are the scene flow's announcer calls (round, FIGHT, K.O.), real ones.
// A rollback across a KO puts the scene back to Fight, the replay reaches the KO again and the Finish scene calls "K.O."
// a second time over the first (heard twice, some 0.1 s apart). A call is tagged with the last simulated frame; a
// rollback to that frame or before it (SoundsRestored) has undone the scene switch that made it, so the same call again
// while the first still plays is that one: its handle is the answer and nothing new starts. A call no rollback reached
// is the game's own when it comes again (the result screen calls one cue twice in a frame). Calls before the first
// FIGHT are not kept: no rollback runs there, and their tag is not a GGPO frame.
struct OutsideCall {
	net::SoundArgs args;
	DWORD handle = 0;
	int frame = 0;
	bool rolledBack = false; // stays set: a second rollback across the same KO is answered the same way
};
std::array<OutsideCall, 4> g_outsideCalls;
size_t g_outsideCallsNext;
DWORD PlayingOutsideCall(const net::SoundArgs& args) {
	for (const OutsideCall& call : g_outsideCalls) {
		if (!call.handle || !call.rolledBack || !(call.args == args)) continue;
		const BYTE* player = SoundPlayer(args.actor, call.handle);
		if (player && *reinterpret_cast<const int*>(player + kPlayerCue) != -1) return call.handle;
	}
	return 0;
}

DWORD __fastcall SoundPlayHook(void* actor, void* /*edx*/, int category, int a, int b, int cue, int e) {
	const net::SoundArgs args{actor, category, a, b, cue, e};
	if (!g_sounds.Stubbing()) {
		if (g_resimulating) {
			LogSoundPlay("dropped", args, 0);
			return 0;
		}
		const bool netplay = NetplayBattle();
		if (netplay)
			if (const DWORD again = PlayingOutsideCall(args)) {
				LogSoundPlay("kept", args, again);
				return again;
			}
		const DWORD handle = g_soundPlay(actor, category, a, b, cue, e);
		LogSoundPlay("real", args, handle);
		if (handle) SetStartMs(actor, handle, netplay ? 0 : g_testStartMs);
		if (netplay && handle && g_soundFight) g_outsideCalls[g_outsideCallsNext++ % g_outsideCalls.size()] = {args, handle, g_soundFrame};
		if (g_soundLog && handle && !netplay) g_nativeSounds.push_back({args, handle, g_nativeFrames});
		return handle;
	}
	if (*reinterpret_cast<int*>(static_cast<BYTE*>(actor) + 0x1F8) || category < 0 || category >= static_cast<int>(kSoundCategories))
		return 0; // as Play
	const size_t capacity = PlayersOf(actor, static_cast<unsigned>(category)).Count();
	const net::SoundStubs::Played played = g_sounds.Play(args, capacity, g_soundFrame, g_resimulating);
	LogSoundPlay(g_resimulating ? "stub-resim" : "stub", args, played.handle);
	return played.handle;
}

int __fastcall SoundStopHook(void* actor, void* /*edx*/, DWORD handle) {
	if (g_soundLog)
		Log("sound: stop %s%s actor %p handle %08lx %s %d", !net::IsStubHandle(handle) ? "real" : "stub", g_sounds.Stubbing() ? "" : "-outside", actor,
		    handle, g_soundFight ? "frame" : "intro", g_soundFrame);
	CountRealInFrame(handle);
	if (g_sounds.Stop(actor, handle)) return 0;
	return g_soundStop(actor, handle);
}

int __fastcall SoundPlayingHook(void* actor, void* /*edx*/, DWORD handle) {
	CountRealInFrame(handle);
	if (const std::optional<int> stub = g_sounds.Playing(actor, handle)) return *stub;
	return g_soundPlaying(actor, handle);
}

int __fastcall SoundCueHook(void* actor, void* /*edx*/, DWORD handle) {
	CountRealInFrame(handle);
	if (const std::optional<int> stub = g_sounds.Cue(actor, handle)) return *stub;
	return g_soundCue(actor, handle);
}

// SetCallback on a stub: the binder's {fn, object} is kept with the stub when Sync may run it (one of the render-side
// callbacks; the voice chain becomes its tail, see SoundStubs), else dropped as before; the functor is destroyed as the
// Actor's own does with its by-value argument.
int __fastcall SoundSetCallbackHook(void* actor, void* /*edx*/, DWORD handle, GameFunctor functor) {
	net::SoundCallback callback{};
	if (functor.invoke == g_binderInvoke && functor.storage) callback = {functor.storage[0], functor.storage[1] + functor.storage[2]};
	CountRealInFrame(handle);
	if (!net::IsStubHandle(handle)) {
		// F-snd-5: a real voice in a netplay battle with the chain would run 0x8AB680 in the tick, inside the sim, on
		// this machine's audio timing. Not seen so far; logged once (whatever SFXT_SOUND_LOG) to learn whether it happens.
		if (callback.fn && callback.fn == g_sounds.SwapFrom() && NetplayBattle())
			if (static bool logged; !logged) {
				logged = true;
				Log("sound: real voice chain in netplay: actor %p handle %08lx object %08lx (%s)", actor, handle,
				    static_cast<unsigned long>(callback.object), g_sounds.Stubbing() ? "in a frame" : "outside a frame");
			}
		return g_soundSetCallback(actor, handle, functor);
	}
	const uint32_t asked = callback.fn;
	const bool chain = callback.fn && callback.fn == g_sounds.SwapFrom();
	if (!chain && std::find(g_followedCallbacks.begin(), g_followedCallbacks.end(), callback.fn) == g_followedCallbacks.end()) callback = {};
	if (g_soundLog)
		Log("sound: callback %s actor %p handle %08lx fn %08lx object %08lx%s", g_sounds.Stubbing() ? "stub" : "stub-outside", actor, handle,
		    static_cast<unsigned long>(asked), static_cast<unsigned long>(callback.object), chain ? " (voice chain: its tail only)" : callback.fn ? "" : " (dropped)");
	g_sounds.SetCallback(actor, handle, callback);
	return functor.release ? reinterpret_cast<int(__cdecl*)(uint32_t*)>(functor.release)(functor.storage) : 0;
}

int __fastcall SoundSetPositionHook(void* actor, void* /*edx*/, DWORD handle, const float* xyzw) {
	CountRealInFrame(handle);
	if (!net::IsStubHandle(handle)) return g_soundSetPosition(actor, handle, xyzw);
	float position[4];
	std::copy_n(xyzw, 4, position);
	g_sounds.SetPosition(actor, handle, position);
	return 0;
}

// A round start's stop of whole categories: inside a netplay frame the stubs' (SoundStubs::StopCategories), outside the
// Actor's own.
void __fastcall SoundStopCategoriesHook(int first, void* edx, void* actor, int last) {
	const int end = last == -1 ? first + 1 : last;
	if (g_soundLog) Log("sound: stop categories %d..%d actor %p %s", first, end - 1, actor, g_sounds.Stubbing() ? "stub" : "real");
	if (!g_sounds.StopCategories(actor, first, end)) g_soundStopCategories(first, edx, actor, last);
}

void __fastcall SoundActorDtorHook(void* actor, void* /*edx*/) {
	g_sounds.ActorGone(actor);
	for (OutsideCall& call : g_outsideCalls)
		if (call.args.actor == actor) call = {};
	g_nativeSounds.erase(std::remove_if(g_nativeSounds.begin(), g_nativeSounds.end(), [&](const NativeSound& sound) { return sound.args.actor == actor; }),
	                     g_nativeSounds.end());
	for (net::SoundStubState& saved : g_stubRing) net::SoundStubs::Forget(saved.playing, actor);
	g_soundActorDtor(actor);
}

// BETA6: one line per netplay battle of what its real sounds did (net/SoundStubs.hxx Counts): many pushed out or
// stopped, or many starts in one Sync (a burst after a rollback), say where the next "strange voices" come from.
void LogSoundTally(const char* when) {
	const net::SoundStubs::Counts& n = g_sounds.Tally();
	if (n.stubs)
		Log("sound: %s: %u stub plays (replays included), %u pushed out of a full category (played out), %u real starts (at most %u "
		    "in one frame), %u real stops, %u taken back by a rollback; %u callbacks (%u voice chains cut to their tail), %u positions, "
		    "%u category stops, %u ended on their length (%u voice chains run), %u sounds played over an ended one's tail, %u started late into their cue (%u without a CRI player)",
		    when, n.stubs, n.pushedOut, n.started, n.maxStartsPerSync, n.stopped, n.retaken, n.callbacks, n.swapped, n.positions, n.categoryStops,
		    n.ended, n.chained, n.madeRoom, n.startedLate, g_startTimeMisses);
	g_startTimeMisses = 0;
	g_sounds.ClearTally();
}
} // namespace

bool g_voiceHumanPatched; // AttachSounds: PatchVoiceHumanTest took (DllMain, before any reader's thread runs)

bool VoicesInSim() { return g_voiceHumanPatched && g_cueSheets; }

bool VoicePatchFailed() { return g_cueSheets && !g_voiceHumanPatched; }

namespace {
// SFXT_SOUND_LOG: what each real sound did, one line when it starts to follow a stub (or another one, after a rollback)
// and one when its player stops playing it, so a run's log says which of the final frames' sounds were heard, how late,
// and which were heard without having happened.
struct Heard {
	uint32_t stub;
	int stubFrame, since, startFrame; // since: the Sync it started in (held frames count); startFrame: the netplay frame
	bool startFight, playing, seen;
};
std::unordered_map<uint32_t, Heard> g_heard; // by the real sound's handle
int g_syncs;

void AuditSounds() {
	++g_syncs;
	for (auto& entry : g_heard) entry.second.seen = false;
	auto look = [](const net::Sound& real, const char* state) {
		if (!real.handle) return;
		const auto [at, fresh] = g_heard.try_emplace(real.handle, Heard{0, 0, g_syncs, g_soundFrame, g_soundFight, true, true});
		Heard& heard = at->second;
		heard.seen = true;
		if (fresh || heard.stub != real.stub || heard.stubFrame != real.frame) {
			Log("sound: real %08lx follows stub %08lx of frame %d (cat %d a %d b %d), started at %s %d", static_cast<unsigned long>(real.handle),
			    static_cast<unsigned long>(real.stub), real.frame, real.args.category, real.args.a, real.args.b, heard.startFight ? "frame" : "intro",
			    heard.startFrame);
			heard.stub = real.stub;
			heard.stubFrame = real.frame;
		}
		if (!heard.playing) return;
		// The player's own end, a stop and a steal all leave the handle without its player (the serial is cleared or new).
		const BYTE* player = SoundPlayer(real.args.actor, real.handle);
		if (player && *reinterpret_cast<const int*>(player + kPlayerCue) != -1) return;
		heard.playing = false;
		Log("sound: real %08lx stopped playing after %d frames (%s)", static_cast<unsigned long>(real.handle), g_syncs - heard.since, state);
	};
	for (const net::Sound& real : g_sounds.RealSounds()) look(real, "followed");
	for (const net::Sound& real : g_sounds.Released()) look(real, "playing out");
	for (auto entry = g_heard.begin(); entry != g_heard.end();)
		if (entry->second.seen) ++entry;
		else {
			if (entry->second.playing)
				Log("sound: real %08lx let go after %d frames", static_cast<unsigned long>(entry->first), g_syncs - entry->second.since);
			entry = g_heard.erase(entry);
		}
}
} // namespace

void SoundsRestored(int frame) {
	for (OutsideCall& call : g_outsideCalls)
		if (call.handle && call.frame >= frame) call.rolledBack = true;
}

void ResetSounds() {
	LogSoundTally("the last battle");
	if (g_soundLog) Log("sound: battle");
	g_heard.clear();
	g_outsideCalls = {};
	g_sounds.Reset();
	g_stubRing.fill({});
	g_introSoundFrames = 0;
	g_voiceNoLengthLogged = false;
}

// After a netplay frame and any rollback before it: make the real sounds follow the stubs.
void SyncSounds() {
	const hitch::Timer timer(net::FramePart::Sound);
	g_sounds.Sync(g_soundFight ? HeldSoundFrame() : (std::numeric_limits<int>::max)());
	if (g_soundLog) AuditSounds();
}

// The battle's netplay ended, the rest of it is local: no SyncSounds comes any more, so the real sounds the stubs
// started are stopped and the stubs forgotten (the sim's stub handles then read as ended sounds).
void EndNetplaySounds() {
	LogSoundTally("netplay ended");
	if (g_soundLog) Log("sound: netplay over: %u by-handle calls with a real handle inside a frame", g_realInFrame);
	g_realInFrame = 0;
	g_sounds.EndNetplay();
	g_stubRing.fill({});
}

// THE LOCAL SEAT (BETA13): 0x8AAFE0 gave the first-attack line (and the events 1, 4-6, partner lines of 11/12) only to
// a character whose player is this machine's human (0x8AA650: type == 0), so in an online battle each machine played
// it for its own seat only, and the voice's next event, its stub, and the chain after it differed (run
// 20261119-0608-voice-diag: same frame, every other gate equal, DEV -> 1, the test PC -> 0). Every human counts now
// (type 0 or 1, `shr eax, 1` for `test eax, eax`): offline nothing changes (no type 1 there), online both machines pick
// the same lines, as an offline two-human battle does.
// False when the bytes there were not the expected ones: the voices then stay out of the sim (VoicesInSim), and the
// fingerprint says so (";sim=stock"), so such a game is not put in a room with ones that patched it.
bool PatchVoiceHumanTest(uintptr_t at) {
	static constexpr BYTE kTest[] = {0x85, 0xC0}, kHuman[] = {0xD1, 0xE8};
	if (PatchCode(reinterpret_cast<void*>(at), kTest, kHuman)) return true;
	Log("sound: voice human test at %08lx not patched; the voices stay out of the sim", static_cast<unsigned long>(at));
	return false;
}

// The Actor's sound calls, inside the sidecar's Detours transaction (the BETA13 ones only on a build with the columns).
void AttachSounds() {
	if (const char* ms = getenv("SFXT_SOUND_START_MS")) g_testStartMs = atoi(ms);
	g_soundPlay = reinterpret_cast<SoundPlayFn>(Rebase(g_build->soundPlay));
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundPlay), reinterpret_cast<PVOID>(SoundPlayHook));
	g_soundStop = reinterpret_cast<SoundHandleFn>(Rebase(g_build->soundStop));
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundStop), reinterpret_cast<PVOID>(SoundStopHook));
	g_soundPlaying = reinterpret_cast<SoundHandleFn>(Rebase(g_build->soundPlaying));
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundPlaying), reinterpret_cast<PVOID>(SoundPlayingHook));
	g_soundCue = reinterpret_cast<SoundHandleFn>(Rebase(g_build->soundCue));
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundCue), reinterpret_cast<PVOID>(SoundCueHook));
	g_soundActorDtor = reinterpret_cast<SoundActorDtorFn>(Rebase(g_build->soundActorDtor));
	DetourAttach(reinterpret_cast<PVOID*>(&g_soundActorDtor), reinterpret_cast<PVOID>(SoundActorDtorHook));
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name)) g_criStartMs = online->criStartMs;
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name); online && online->soundSetCallback) {
		g_soundSetCallback = reinterpret_cast<SoundSetCallbackFn>(Rebase(online->soundSetCallback));
		DetourAttach(reinterpret_cast<PVOID*>(&g_soundSetCallback), reinterpret_cast<PVOID>(SoundSetCallbackHook));
		g_soundSetPosition = reinterpret_cast<SoundSetPositionFn>(Rebase(online->soundSetPosition));
		DetourAttach(reinterpret_cast<PVOID*>(&g_soundSetPosition), reinterpret_cast<PVOID>(SoundSetPositionHook));
		g_soundStopCategories = reinterpret_cast<SoundStopCategoriesFn>(Rebase(online->soundStopCategories));
		DetourAttach(reinterpret_cast<PVOID*>(&g_soundStopCategories), reinterpret_cast<PVOID>(SoundStopCategoriesHook));
		g_binderInvoke = Rebase(online->binderInvoke);
		g_followedCallbacks = {Rebase(online->voiceCallback), Rebase(online->effectCallback), Rebase(online->effectTrackedCallback)};
		g_sounds.SwapCallback(static_cast<uint32_t>(Rebase(online->voiceChainCallback)), static_cast<uint32_t>(Rebase(online->voiceCallback)));
	}
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name); online && online->voiceEvent) {
		g_voiceEvent = reinterpret_cast<VoiceEventFn>(Rebase(online->voiceEvent));
		g_cueSheets = Rebase(online->cueSheets);
		g_voiceOwner = Rebase(online->voiceOwner);
		g_voicePartner = Rebase(online->voicePartner);
		g_voiceComponent = Rebase(online->voiceComponent);
		g_sharedRelease = Rebase(online->sharedRelease);
		g_voiceHumanPatched = online->voiceHumanTest && PatchVoiceHumanTest(Rebase(online->voiceHumanTest));
	}
}

} // namespace sfxt
