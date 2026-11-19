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

#include "Hitch.hxx"
#include "OnlineBuild.hxx"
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
	if (g_soundLog) Log("sound: play %s actor %p cat %d a %d b %d cue %d e %d -> %08lx", how, s.actor, s.category, s.a, s.b, s.cue, s.e, handle);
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

using VoiceEventFn = int(__stdcall*)(BYTE* component, int event, int flag);
using SoundControlPlayFn = int(__thiscall*)(BYTE* component, int type, int category, int cue, int priority, int delay, int position);
VoiceEventFn g_voiceEvent;      // the voice event (its trampoline once the SFXT_SOUND_LOG hook is on)
VoiceEventFn g_voiceEventEntry; // its entry (through that hook, for the chain's own call)
SoundControlPlayFn g_soundControlPlay;

// The object of the weak_ptr {object, counter} at `at` while a strong reference is left, else null (none taken).
BYTE* Alive(const BYTE* at) {
	if (!at) return nullptr;
	BYTE* object = *reinterpret_cast<BYTE* const*>(at);
	const BYTE* counter = *reinterpret_cast<BYTE* const*>(at + 4);
	return object && counter && *reinterpret_cast<const LONG*>(counter + 4) > 0 ? object : nullptr;
}
template <typename T> T Read(const BYTE* object, size_t offset) { return object ? *reinterpret_cast<const T*>(object + offset) : T(-1); }

// THE END (net/SoundStubs.hxx): a cue's length from its ACB's CueTable, as the CRI calls the game links read it (see
// OnlineBuild.cxx's stub-end notes): the registry entry `sheet` (under the registry's lock, as 0x79E760), its
// CriAtomExAcbHn, the CueTable row `cue`, its Length column (big-endian ms). 0: no such sheet, cue or column, or a
// looping cue (no length). The ACB files are the game's, the same on every machine.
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
void RunVoiceChain(BYTE* voice) {
	if (!voice || !g_voiceOwner || !g_voiceEventEntry || *reinterpret_cast<const int*>(voice + 0x174) == -1) return;
	GameShared owner{}, partner{}, partnerVoice{};
	GameShared* ownerAt = &owner;
	GameShared* partnerAt = &partner;
	// As 0x8AB6DC-0x8AB76F: 0x8A9FF0 ecx component, esi the out shared_ptr; 0x47CEB0 esi the owner OBJECT (it calls its
	// vf+0x68 with ecx = esi), edi the out shared_ptr; 0x4FC680 stdcall (out, &partner shared_ptr); the releases (0x412D90,
	// eax the shared_ptr, null-safe) in the game's order: partner voice, partner, owner.
	const uintptr_t ownerOf = g_voiceOwner, partnerOf = g_voicePartner;
	__asm {
		mov ecx, voice
		mov esi, ownerAt
		call ownerOf
	}
	if (void* ownerObject = owner.object) {
		__asm {
			mov esi, ownerObject
			mov edi, partnerAt
			call partnerOf
		}
		if (BYTE* other = static_cast<BYTE*>(partner.object)) {
			reinterpret_cast<void(__stdcall*)(GameShared*, GameShared*)>(g_voiceComponent)(&partnerVoice, &partner);
			if (partnerVoice.object) {
				const int event = *reinterpret_cast<const int*>(voice + 0x174);
				if (g_soundLog) Log("sound: voice chain: voice %p ends, partner voice %p plays event %d", voice, partnerVoice.object, event);
				if (event != 3 || reinterpret_cast<int(__thiscall*)(BYTE*)>((*reinterpret_cast<void***>(other))[0xA0 / 4])(other) ||
				    !(*reinterpret_cast<const DWORD*>(other + 0x94) & 0x180))
					g_voiceEventEntry(static_cast<BYTE*>(partnerVoice.object), event, 0);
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
		return handle;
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
DWORD __fastcall SoundPlayHook(void* actor, void* /*edx*/, int category, int a, int b, int cue, int e) {
	const net::SoundArgs args{actor, category, a, b, cue, e};
	if (!g_sounds.Stubbing()) {
		if (g_resimulating) {
			LogSoundPlay("dropped", args, 0);
			return 0;
		}
		const DWORD handle = g_soundPlay(actor, category, a, b, cue, e);
		LogSoundPlay("real", args, handle);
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
		Log("sound: stop %s actor %p handle %08lx", !net::IsStubHandle(handle) ? "real" : g_sounds.Stubbing() ? "stub" : "stub-outside", actor, handle);
	if (g_sounds.Stop(actor, handle)) return 0;
	return g_soundStop(actor, handle);
}

int __fastcall SoundPlayingHook(void* actor, void* /*edx*/, DWORD handle) {
	if (const std::optional<int> stub = g_sounds.Playing(actor, handle)) return *stub;
	return g_soundPlaying(actor, handle);
}

int __fastcall SoundCueHook(void* actor, void* /*edx*/, DWORD handle) {
	if (const std::optional<int> stub = g_sounds.Cue(actor, handle)) return *stub;
	return g_soundCue(actor, handle);
}

// SetCallback on a stub: the binder's {fn, object} is kept with the stub when Sync may run it (one of the render-side
// callbacks; the voice chain becomes its tail, see SoundStubs), else dropped as before; the functor is destroyed as the
// Actor's own does with its by-value argument.
int __fastcall SoundSetCallbackHook(void* actor, void* /*edx*/, DWORD handle, GameFunctor functor) {
	net::SoundCallback callback{};
	if (functor.invoke == g_binderInvoke && functor.storage) callback = {functor.storage[0], functor.storage[1] + functor.storage[2]};
	if (!net::IsStubHandle(handle)) {
		// F-snd-5: a real voice in a netplay battle with the chain would run 0x8AB680 in the tick, inside the sim, on
		// this machine's audio timing. Not seen so far; logged once (whatever SFXT_SOUND_LOG) to learn whether it happens.
		if (callback.fn && callback.fn == g_sounds.SwapFrom() && SoundNetplayOpen())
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
	for (net::SoundStubState& saved : g_stubRing) net::SoundStubs::Forget(saved.playing, actor);
	g_soundActorDtor(actor);
}

// DIAG (first-attack voice, 2026-11-19): in a two-PC battle each machine played the FirstAttack line (event 0, prio 5)
// only for its own seat's character, so a gate on the way reads per-machine state. These lines show the gates' inputs,
// with SFXT_SOUND_LOG, inside a netplay frame only; they read memory and call only the getters the game itself calls
// there. Offsets (fix11.exe.i64): a component's owner is the weak_ptr at +0xC (0x48A510), the owner's mediator the one at
// +0x4C (0x4EAA30), the mediator's battle settings X the one at its +0xC (ActorMediator vf0 0xB5E5F0 -> 0x4E4A70);
// 0x8AAFE0 checks owner vf+116 (Chara::Detail::Actor: +0x1BCC) and, for event 0, X[0] (0x8AA7B0 / 0x8AA710); the
// Coordinator (0x8B9340) checks owner +0x1B34 before it; 0xBA6B90 refuses when X+500 bit 3, X+60 == 2 with X+64
// (0xB92900) and mediator vf+88 all hold, for a type >= 16, an unbound cue sheet or a type bound to another category.
bool VoiceDiag() { return g_soundLog && g_sounds.Stubbing() && SoundNetplayOpen(); }


int __stdcall VoiceEventHook(BYTE* component, int event, int flag) {
	if (!VoiceDiag()) return g_voiceEvent(component, event, flag);
	BYTE* owner = Alive(component + 0xC);
	BYTE* mediator = Alive(owner ? owner + 0x4C : nullptr);
	BYTE* x = Alive(mediator ? mediator + 0xC : nullptr);
	const int active = owner ? reinterpret_cast<int(__thiscall*)(BYTE*)>((*reinterpret_cast<void***>(owner))[29])(owner) : -1;
	const int category = Read<int>(component, 0x1C) + 9;
	const int result = g_voiceEvent(component, event, flag);
	Log("sound: voice event %d flag %d frame %d component %p cat %d side %d (local seat %d) owner %p +1B34 %d +1BCC %d vf116 %d "
	    "X %p X[0] %d voice %08lx next %d -> %d",
	    event, flag, g_soundFrame, component, category, (category - 9) / 2, SoundLocalSeat(), owner, Read<int>(owner, 0x1B34),
	    Read<int>(owner, 0x1BCC), active, x, Read<int>(x, 0), static_cast<unsigned long>(Read<DWORD>(component, 0x170)),
	    Read<int>(component, 0x174), result);
	return result;
}

int __fastcall SoundControlPlayHook(BYTE* component, void* /*edx*/, int type, int category, int cue, int priority, int delay, int position) {
	const int played = g_soundControlPlay(component, type, category, cue, priority, delay, position);
	if (played || !VoiceDiag()) return played;
	BYTE* owner = Alive(component + 0xC);
	BYTE* mediator = Alive(owner ? owner + 0x4C : nullptr);
	BYTE* x = Alive(mediator ? mediator + 0xC : nullptr);
	const int flags = Read<int>(x, 500), mode = Read<int>(x, 60), modeOn = Read<int>(x, 64);
	const int muted = mediator ? reinterpret_cast<int(__thiscall*)(BYTE*)>((*reinterpret_cast<void***>(mediator))[22])(mediator) : -1;
	const bool silent = x && mode == 2 && modeOn && (flags & 8) && muted;
	const int* slots = reinterpret_cast<const int*>(component);
	const char* why = silent ? "muted (X+500 bit 3, X+60 == 2 with X+64, mediator vf+88)"
	    : type < 0 || type >= 16 ? "type >= 16"
	    : slots[2 * type + 9] == -1 ? "no cue sheet"
	    : slots[2 * type + 8] != category ? "type bound to another category"
	    : "the Actor's play failed";
	Log("sound: voice play refused: %s; component %p type %d cat %d cue %d prio %d frame %d side %d (local seat %d) mediator %p "
	    "(vftable %p) X %p X+500 %08x X+60 %d X+64 %d vf88 %d sheet %d bound cat %d",
	    why, component, type, category, cue, priority, g_soundFrame, (category - 9) / 2, SoundLocalSeat(), mediator,
	    mediator ? *reinterpret_cast<void**>(mediator) : nullptr, x, flags, mode, modeOn, muted,
	    type >= 0 && type < 16 ? slots[2 * type + 9] : -1, type >= 0 && type < 16 ? slots[2 * type + 8] : -1);
	return played;
}

// BETA6: one line per netplay battle of what its real sounds did (net/SoundStubs.hxx Counts): many pushed out or
// stopped, or many starts in one Sync (a burst after a rollback), say where the next "strange voices" come from.
void LogSoundTally(const char* when) {
	const net::SoundStubs::Counts& n = g_sounds.Tally();
	if (n.stubs)
		Log("sound: %s: %u stub plays (replays included), %u pushed out of a full category (played out), %u real starts (at most %u "
		    "in one frame), %u real stops, %u taken back by a rollback; %u callbacks (%u voice chains cut to their tail), %u positions, "
		    "%u category stops, %u ended on their length (%u voice chains run)",
		    when, n.stubs, n.pushedOut, n.started, n.maxStartsPerSync, n.stopped, n.retaken, n.callbacks, n.swapped, n.positions, n.categoryStops,
		    n.ended, n.chained);
	g_sounds.ClearTally();
}
} // namespace

void ResetSounds() {
	LogSoundTally("the last battle");
	g_sounds.Reset();
	g_stubRing.fill({});
	g_introSoundFrames = 0;
	g_voiceNoLengthLogged = false;
}

// After a netplay frame and any rollback before it: make the real sounds follow the stubs.
void SyncSounds() {
	const hitch::Timer timer(net::FramePart::Sound);
	g_sounds.Sync();
}

// The battle's netplay ended, the rest of it is local: no SyncSounds comes any more, so the real sounds the stubs
// started are stopped and the stubs forgotten (the sim's stub handles then read as ended sounds).
void EndNetplaySounds() {
	LogSoundTally("netplay ended");
	g_sounds.EndNetplay();
	g_stubRing.fill({});
}

// THE LOCAL SEAT (BETA13): 0x8AAFE0 gave the first-attack line (and the events 1, 4-6, partner lines of 11/12) only to
// a character whose player is this machine's human (0x8AA650: type == 0), so in an online battle each machine played
// it for its own seat only, and the voice's next event, its stub, and the chain after it differed (run
// 20261119-0608-voice-diag: same frame, every other gate equal, DEV -> 1, the test PC -> 0). Every human counts now
// (type 0 or 1, `shr eax, 1` for `test eax, eax`): offline nothing changes (no type 1 there), online both machines pick
// the same lines, as an offline two-human battle does.
void PatchVoiceHumanTest(uintptr_t at) {
	static constexpr BYTE kTest[] = {0x85, 0xC0}, kHuman[] = {0xD1, 0xE8};
	BYTE* code = reinterpret_cast<BYTE*>(at);
	if (memcmp(code, kTest, sizeof kTest)) return Log("sound: voice human test at %p is not `test eax, eax`, left as is", code);
	DWORD protect;
	if (!VirtualProtect(code, sizeof kHuman, PAGE_EXECUTE_READWRITE, &protect)) return Log("sound: voice human test: no write");
	memcpy(code, kHuman, sizeof kHuman);
	VirtualProtect(code, sizeof kHuman, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), code, sizeof kHuman);
}

// The Actor's sound calls, inside the sidecar's Detours transaction (the BETA13 ones only on a build with the columns).
void AttachSounds() {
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
		g_voiceEvent = g_voiceEventEntry = reinterpret_cast<VoiceEventFn>(Rebase(online->voiceEvent));
		g_cueSheets = Rebase(online->cueSheets);
		g_voiceOwner = Rebase(online->voiceOwner);
		g_voicePartner = Rebase(online->voicePartner);
		g_voiceComponent = Rebase(online->voiceComponent);
		g_sharedRelease = Rebase(online->sharedRelease);
		if (online->voiceHumanTest) PatchVoiceHumanTest(Rebase(online->voiceHumanTest));
		if (g_soundLog) {
			DetourAttach(reinterpret_cast<PVOID*>(&g_voiceEvent), reinterpret_cast<PVOID>(VoiceEventHook));
			g_soundControlPlay = reinterpret_cast<SoundControlPlayFn>(Rebase(online->soundControlPlay));
			DetourAttach(reinterpret_cast<PVOID*>(&g_soundControlPlay), reinterpret_cast<PVOID>(SoundControlPlayHook));
		}
	}
}

} // namespace sfxt
