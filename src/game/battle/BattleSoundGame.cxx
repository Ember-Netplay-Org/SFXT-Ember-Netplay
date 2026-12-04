#include "BattleSoundGame.hxx"

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "../CodePatch.hxx"

namespace sfxt::game {
namespace {

// The Actor's players (C 0x87AE70 / 0x87AF40 at 0x87AE91-0x87AEBF, the same walk in 0x49BE30): category c's are a vector of
// 8-byte {player*, control} at actor + 0x54 + 0x10 * c (13 categories), and a handle's serial (handle >> 16) is the
// player's u16 at +0x3C. The tick (C 0xB0F490) reads the player's cue at +0x38 (-1: ended), its CRI player at +0x10 and its
// position at +0x50. A silenced Actor (+0x1F8 set) plays nothing.
constexpr std::size_t kActorPlayers = 0x54, kCategoryPlayers = 0x10, kPlayerEntry = 8, kPlayerSerial = 0x3C, kPlayerCue = 0x38,
                      kPlayerCri = 0x10, kPlayerPosition = 0x50, kActorSilenced = 0x1F8;

struct CategoryPlayers {
	BYTE* const* vector; // {begin, end}
	std::size_t Count() const { return static_cast<std::size_t>(vector[1] - vector[0]) / kPlayerEntry; }
	BYTE* At(std::size_t i) const { return *reinterpret_cast<BYTE* const*>(vector[0] + kPlayerEntry * i); }
};

CategoryPlayers PlayersOf(const void* actor, unsigned category) {
	return {reinterpret_cast<BYTE* const*>(static_cast<const BYTE*>(actor) + kActorPlayers + category * kCategoryPlayers)};
}

// The Actor's player of a handle, as its lookups find it (category, index, serial), or null.
BYTE* SoundPlayer(const void* actor, std::uint32_t handle) {
	const unsigned category = handle & 0xFF, index = (handle >> 8) & 0xFF;
	if (!handle || category >= kSoundCategories) return nullptr;
	const CategoryPlayers players = PlayersOf(actor, category);
	if (index >= players.Count()) return nullptr;
	BYTE* player = players.At(index);
	return player && *reinterpret_cast<const WORD*>(player + kPlayerSerial) == (handle >> 16) ? player : nullptr;
}

// 0x8AA650 (cdecl(owner shared_ptr*), called only by the voice event 0x8AAFE0 and 0x8AAA00) answers `player type == 0` at
// 0x8AA6B1 (`85 C0 / c7 45 fc ff ff ff ff / 8b 75 ec / 0f 94 c3`): only this machine's human got a character's first-attack
// line and its partner lines, so the two machines of an online battle picked different ones. `shr eax, 1` (D1 E8) counts
// type 1, the remote human, too. The pattern is the bytes from the `jz +5` before it to the `sete bl`, unique in the
// Community exe (fix11 and the retail 1.4 have the same ones); the patch is the two bytes ten into it. A pattern, not an
// address row: CodePatch finds it, and only on a build whose voices are in the simulation (the voice chain rows).
constexpr std::uint8_t kVoiceHumanBytes[] = {0xD1, 0xE8};
constexpr std::size_t kVoiceHumanOffset = 10;

// The voice chain: a voice component's next event (+0x174, -1: none), and what event 3 asks of the partner: the vftable
// slot 0xA0 / 4 answering, or its flags at +0x94 clear of 0x180.
constexpr std::size_t kVoiceNextEvent = 0x174, kPartnerFlags = 0x94, kPartnerAnswers = 0xA0 / 4;
constexpr DWORD kPartnerBusy = 0x180;

bool PlayerPlays(const BYTE* player) {
	return player && *reinterpret_cast<const int*>(player + kPlayerCue) != -1;
}

using PlayFn = std::uint32_t(__thiscall*)(void* actor, int category, int a, int b, int cue, int e);
using HandleFn = int(__thiscall*)(void* actor, std::uint32_t handle);
using ActorDtorFn = void(__thiscall*)(void* actor);
using SetCallbackFn = int(__thiscall*)(void* actor, std::uint32_t handle, GameFunctor functor);
using SetPositionFn = int(__thiscall*)(void* actor, std::uint32_t handle, const float* xyzw);
using StopCategoriesFn = void(__fastcall*)(int first, void* edx, void* actor, int last);
using VoiceEventFn = int(__stdcall*)(BYTE* component, int event, int flag);
using MemberCallbackFn = int(__thiscall*)(std::uint32_t object, BYTE* cri, BYTE* position);

// The object of the weak_ptr {object, counter} at `at` while a strong reference is left, else null (none taken).
BYTE* Alive(const BYTE* at) {
	if (!at) return nullptr;
	BYTE* object = *reinterpret_cast<BYTE* const*>(at);
	const BYTE* counter = *reinterpret_cast<BYTE* const*>(at + 4);
	return object && counter && *reinterpret_cast<const LONG*>(counter + 4) > 0 ? object : nullptr;
}

// The chain part's two usercalls, as functions of a convention the compiler knows (fastcall: ecx, edx, and the callee's
// address on the stack), so no value it keeps in a register lives across the game's code: an __asm block that calls out
// tells clang-cl only of the registers it names, and the clang build kept &partner in edx across these calls. 0x8A9FF0: ecx
// the component, esi the out shared_ptr. 0x47CEB0: esi the owner OBJECT (it calls its vf+0x68 with ecx = esi), edi the out
// shared_ptr. Each thunk keeps every register the compiler may hold (ebx, esi, edi) whatever the game's code does with them.
__declspec(naked) void __fastcall VoiceOwnerOf(BYTE* /*component*/, GameShared* /*out*/, std::uintptr_t /*function*/) {
	__asm {
		push ebx
		push esi
		mov esi, edx
		call dword ptr [esp + 12]
		pop esi
		pop ebx
		ret 4
	}
}
__declspec(naked) void __fastcall VoicePartnerOf(void* /*owner*/, GameShared* /*out*/, std::uintptr_t /*function*/) {
	__asm {
		push ebx
		push esi
		push edi
		mov esi, ecx
		mov edi, edx
		call dword ptr [esp + 16]
		pop edi
		pop esi
		pop ebx
		ret 4
	}
}

void ReleaseShared(std::uintptr_t function, GameShared* shared) {
	const std::uintptr_t release = function;
	__asm {
		mov eax, shared
		call release
	}
}

} // namespace

GameSound* GameSound::s_owner = nullptr;

std::uint32_t GameSound::PlayReal(const net::SoundArgs& args) {
	return reinterpret_cast<PlayFn>(play_)(args.actor, args.category, args.a, args.b, args.cue, args.e);
}

int GameSound::StopReal(void* actor, std::uint32_t handle) {
	return reinterpret_cast<HandleFn>(stop_)(actor, handle);
}

int GameSound::PlayingReal(void* actor, std::uint32_t handle) {
	return reinterpret_cast<HandleFn>(playing_)(actor, handle);
}

int GameSound::CueReal(void* actor, std::uint32_t handle) {
	return reinterpret_cast<HandleFn>(cue_)(actor, handle);
}

bool GameSound::PlayRefused(void* actor) const {
	return *reinterpret_cast<const int*>(static_cast<const BYTE*>(actor) + kActorSilenced) != 0;
}

std::size_t GameSound::Capacity(void* actor, int category) const {
	return category < 0 || category >= static_cast<int>(kSoundCategories) ? 0 : PlayersOf(actor, static_cast<unsigned>(category)).Count();
}

bool GameSound::IsPlaying(void* actor, std::uint32_t handle) const {
	return PlayerPlays(SoundPlayer(actor, handle));
}

namespace {

// The size of the loaded exe (its PE header's SizeOfImage), the span a caller's address must fall in.
std::uint32_t ImageSize(const void* image) {
	const auto* bytes = static_cast<const std::uint8_t*>(image);
	std::uint32_t pe = 0, size = 0;
	std::memcpy(&pe, bytes + 0x3C, sizeof pe);
	std::memcpy(&size, bytes + pe + 0x50, sizeof size);
	return size;
}

} // namespace

GameSound::GameSound(HookSet& hooks, BattleSound& sound, const BattleAddresses& a, const void* image)
	: sound_(sound), image_(image), imageSize_(ImageSize(image)) {
	s_owner = this;
	auto at = [image](const Code& code) { return reinterpret_cast<std::uintptr_t>(Resolve(code.va, image)); };
	play_ = Resolve(a.sound.play.va, image);
	stop_ = Resolve(a.sound.stop.va, image);
	playing_ = Resolve(a.sound.playing.va, image);
	cue_ = Resolve(a.sound.cue.va, image);
	actorDtor_ = Resolve(a.sound.actorDtor.va, image);
	const auto& c = a.soundCallbacks;
	if (c.Complete() && a.sound.setCallback.Present() && a.sound.setPosition.Present() && a.sound.stopCategories.Present()) {
		setCallback_ = Resolve(a.sound.setCallback.va, image);
		setPosition_ = Resolve(a.sound.setPosition.va, image);
		stopCategories_ = Resolve(a.sound.stopCategories.va, image);
		binderInvoke_ = at(c.binderInvoke);
		callbacks_ = {static_cast<std::uint32_t>(at(c.voiceChain)), static_cast<std::uint32_t>(at(c.voice)),
		              static_cast<std::uint32_t>(at(c.effect)), static_cast<std::uint32_t>(at(c.effectTracked))};
	}
	criStartMs_ = a.criPlayer.startMs;
	// Voices are part of the simulation only on a build that has every address of them (Steam has no voice component
	// getter): a missing one leaves the cue sheets unread, so no stub ends, and no voice chain runs.
	const auto& v = a.voiceChain;
	if (v.Complete() && a.components.voiceComponent.Present() && a.sound.cueSheets.Present()) {
		cueSheets_ = reinterpret_cast<std::uintptr_t>(Resolve(a.sound.cueSheets.va, image));
		voiceComponent_ = at(a.components.voiceComponent);
		voiceEvent_ = at(v.event);
		voiceOwner_ = at(v.owner);
		voicePartner_ = at(v.partner);
		sharedRelease_ = at(v.sharedRelease);
		ApplyVoicePatch(image);
	}
	AttachHooks(hooks, a);
}

GameSound::~GameSound() {
	if (humanPatch_ && humanPatch_->IsApplied()) humanPatch_->Revert();
	if (s_owner == this) s_owner = nullptr;
}

void GameSound::AttachHooks(HookSet& hooks, const BattleAddresses& a) {
	auto detour = [](auto fn) { return reinterpret_cast<void*>(fn); };
	hooks.Attach(&play_, detour(&PlayDetour), "sound.play", a.sound.play.prologue);
	hooks.Attach(&stop_, detour(&StopDetour), "sound.stop", a.sound.stop.prologue);
	hooks.Attach(&playing_, detour(&PlayingDetour), "sound.playing", a.sound.playing.prologue);
	hooks.Attach(&cue_, detour(&CueDetour), "sound.cue", a.sound.cue.prologue);
	hooks.Attach(&actorDtor_, detour(&ActorDtorDetour), "sound.actorDtor", a.sound.actorDtor.prologue);
	if (!setCallback_) return;
	hooks.Attach(&setCallback_, detour(&SetCallbackDetour), "sound.setCallback", a.sound.setCallback.prologue);
	hooks.Attach(&setPosition_, detour(&SetPositionDetour), "sound.setPosition", a.sound.setPosition.prologue);
	hooks.Attach(&stopCategories_, detour(&StopCategoriesDetour), "sound.stopCategories", a.sound.stopCategories.prologue);
}

// THE LOCAL SEAT (BETA13): the voice event gave the first-attack line (and the events 1, 4-6, partner lines of 11/12) only to
// a character whose player is this machine's human (type == 0), so in an online battle each machine played it for its own
// seat only, and the voice's next event, its stub, and the chain after it differed (run 20261119-0608-voice-diag: same
// frame, every other gate equal, DEV -> 1, the test PC -> 0). Every human counts now (type 0 or 1): offline nothing changes
// (no type 1 there), online both machines pick the same lines, as an offline two-human battle does. When the bytes there
// are not the expected ones the voices stay out of the sim's agreement (VoiceSim::PatchFailed), and the fingerprint says
// so, so such a game is not put in a room with ones that patched it.
void GameSound::ApplyVoicePatch(const void* image) {
	humanPatch_.emplace("voice.humanTest", kVoiceHumanPattern, kVoiceHumanOffset, kVoiceHumanBytes);
	humanPatched_ = humanPatch_->FindInImage(image) == CodePatch::Found::Found && humanPatch_->Apply() == CodePatch::Applied::Ok;
}

VoiceSim GameSound::Voices() const {
	if (!cueSheets_) return VoiceSim::Absent;
	return humanPatched_ ? VoiceSim::Patched : VoiceSim::PatchFailed;
}

// A sound's start time. The Actor's Play only queues the start; the game's sound phase (C 0x79F060, once a frame) runs it
// (C 0x79DC90: CRI SetCueIndex and Start, the one Start call in the exe, C 0x79DD2C), and the start (C 0x5F1840) reads the CRI
// player's start time in ms at its +0x48: the field criAtomExPlayer_SetStartTime sets, which the game itself never writes
// (0 from the player's creation). The CRI player of an Actor's player P: P+0x10 is a shared_ptr to the game's Sound::Player,
// whose first field is its implementation, whose first field is the CRI handle. Community Fix v1.1 fc1d9604, by
// disassembly (2026-12-02); run on the Complete PC Fix v1.2 (13d70093, the same code but for two bytes). Steam: not ported
// (criStartMs is 0 there). The value stays on the player, so once one was set every later Play of ours sets its own (0
// unless late).
bool GameSound::SetStartMs(void* actor, std::uint32_t handle, int ms) {
	if (!criStartMs_ || (!ms && !startTimesSet_)) return false;
	const BYTE* player = SoundPlayer(actor, handle);
	BYTE* cri = nullptr;
	if (player)
		if (const BYTE* const* shared = *reinterpret_cast<const BYTE* const* const*>(player + kPlayerCri))
			if (const BYTE* impl = *shared) cri = *reinterpret_cast<BYTE* const*>(impl);
	if (!cri) {
		++startMisses_;
		return false;
	}
	*reinterpret_cast<int*>(cri + criStartMs_) = ms;
	if (ms) startTimesSet_ = true;
	return true;
}

// THE END (net/SoundStubs.hxx): a cue's length from its ACB's CueTable, as the CRI calls the game links read it: the
// registry entry `sheet` (under the registry's lock, as 0x79E760), its CriAtomExAcbHn, the CueTable row `cue`, its Length
// column (big-endian ms). 0: no such sheet, cue or column, or a looping cue (no length). The lengths are part of the sim,
// so the battle voice ACBs (<CHR>_CV*_E/J.acb) are gameplay files of the room's fingerprint (patch/manifest.json): two
// machines in one room read the same CueTables.
unsigned GameSound::TakeStartMisses() {
	return std::exchange(startMisses_, 0u);
}

std::uint32_t GameSound::CueLengthMs(int sheet, int cue) const {
	BYTE* registry = cueSheets_ ? *reinterpret_cast<BYTE* const*>(cueSheets_) : nullptr;
	if (!registry || sheet < 0 || cue < 0) return 0;
	auto* lock = reinterpret_cast<CRITICAL_SECTION*>(registry + 40);
	EnterCriticalSection(lock);
	std::uint32_t ms = 0;
	BYTE* const* entries = reinterpret_cast<BYTE* const*>(registry + 8);
	if (static_cast<std::size_t>(sheet) < static_cast<std::size_t>(entries[1] - entries[0]) / 8)
		if (BYTE* object = Alive(entries[0] + 8 * sheet))
			if (BYTE* inner = *reinterpret_cast<BYTE**>(object))
				if (BYTE* acb = *reinterpret_cast<BYTE**>(inner + 28))
					if (BYTE* tables = *reinterpret_cast<BYTE**>(acb + 0xC)) {
						BYTE* reader = tables + 276;
						const BYTE* table = *reinterpret_cast<BYTE**>(reader);
						if (table && static_cast<std::uint32_t>(cue) < *reinterpret_cast<const std::uint32_t*>(reader + 40) &&
						    *reinterpret_cast<const WORD*>(table + 20) > 6) {
							const BYTE* row = *reinterpret_cast<BYTE* const*>(table + 4) + cue * *reinterpret_cast<const std::uint32_t*>(table + 16);
							const WORD* columns = *reinterpret_cast<const WORD* const*>(table + 32);
							ms = _byteswap_ulong(*reinterpret_cast<const std::uint32_t*>(row + columns[6]));
						}
					}
	LeaveCriticalSection(lock);
	return ms >= 0x7FFFFFFF ? 0 : ms;
}

// The stub's position and callback on its real sound, after the frame (never inside one). As the tick (C 0xB0F490): only
// while the player plays (+0x38 is -1 once it ended), fn(object, &player+0x10 (its CRI player), &player+0x50 (the
// position)), and a 0 stops the sound.
FollowResult GameSound::Follow(const net::Sound& real) {
	BYTE* player = SoundPlayer(real.args.actor, real.handle);
	if (!PlayerPlays(player)) return FollowResult::Ended;
	if (real.position.set && setPosition_)
		reinterpret_cast<SetPositionFn>(setPosition_)(real.args.actor, real.handle, real.position.xyzw);
	if (!real.callback.fn) return FollowResult::Followed;
	if (reinterpret_cast<MemberCallbackFn>(real.callback.fn)(real.callback.object, player + kPlayerCri, player + kPlayerPosition)) return FollowResult::Followed;
	StopReal(real.args.actor, real.handle);
	return FollowResult::CallbackStopped;
}

// The voice chain's chain part (C 0x8AB680 at 0x8AB6DC-0x8AB774), for the voice component whose line ended: unless its next
// event (+0x174) is none, the owner's partner's voice component plays that event (0x8AAFE0, flag 0), except event 3 while
// the partner neither answers its vf+0xA0 nor is clear of flags 0x180 at +0x94; the next event is then none. Run inside
// the frame where the stub ended, so 0x8AAFE0's plays are stubs and its random numbers the sim's.
ChainStep GameSound::RunVoiceChain(std::uint32_t voiceObject) {
	BYTE* voice = reinterpret_cast<BYTE*>(static_cast<std::uintptr_t>(voiceObject));
	ChainStep step{voice, nullptr, 0};
	if (!voice || !voiceOwner_ || !voiceEvent_ || *reinterpret_cast<const int*>(voice + kVoiceNextEvent) == -1) return step;
	GameShared owner{}, partner{}, partnerVoice{};
	// As 0x8AB6DC-0x8AB76F: the owner, its partner, the partner's voice component (0x4FC680 stdcall (out, &partner
	// shared_ptr)), and the releases (0x412D90, eax the shared_ptr, null-safe) in the game's order: partner voice, partner,
	// owner.
	VoiceOwnerOf(voice, &owner, voiceOwner_);
	if (void* ownerObject = owner.object) {
		VoicePartnerOf(ownerObject, &partner, voicePartner_);
		if (BYTE* other = static_cast<BYTE*>(partner.object)) {
			reinterpret_cast<void(__stdcall*)(GameShared*, GameShared*)>(voiceComponent_)(&partnerVoice, &partner);
			if (partnerVoice.object) {
				const int event = *reinterpret_cast<const int*>(voice + kVoiceNextEvent);
				step.partner = partnerVoice.object;
				step.event = event;
				if (event != 3 || reinterpret_cast<int(__thiscall*)(BYTE*)>((*reinterpret_cast<void***>(other))[kPartnerAnswers])(other) ||
				    !(*reinterpret_cast<const DWORD*>(other + kPartnerFlags) & kPartnerBusy))
					reinterpret_cast<VoiceEventFn>(voiceEvent_)(static_cast<BYTE*>(partnerVoice.object), event, 0);
				*reinterpret_cast<int*>(voice + kVoiceNextEvent) = -1;
			}
			ReleaseShared(sharedRelease_, &partnerVoice);
		}
		ReleaseShared(sharedRelease_, &partner);
	}
	ReleaseShared(sharedRelease_, &owner);
	return step;
}

// The detours ---------------------------------------------------------------------------------------------------------

// Where a play or a stop came from in the exe: the return addresses on the stack above the detour that point just past a
// call instruction in the exe (a scan, since the game's frames carry no frame pointers), innermost first, as
// preferred-base VAs. Only when the sound lines are logged.
BattleSound::CallerPath GameSound::Callers(const void* stack) const {
	BattleSound::CallerPath path;
	if (!sound_.Detailed()) return path;
	const auto base = reinterpret_cast<std::uintptr_t>(image_);
	const auto* word = static_cast<const std::uintptr_t*>(stack);
	for (std::size_t i = 0; i < kStackWords && path.count < path.va.size(); ++i) {
		const std::uintptr_t at = word[i];
		if (at < base + 0x1000 + 6 || at >= base + imageSize_) continue;
		const auto* code = reinterpret_cast<const std::uint8_t*>(at);
		const bool call = code[-5] == 0xE8 || (code[-2] == 0xFF && (code[-1] & 0x38) == 0x10) ||
		                  (code[-3] == 0xFF && (code[-2] & 0x38) == 0x10) || (code[-6] == 0xFF && (code[-5] & 0x38) == 0x10);
		if (call) path.va[path.count++] = static_cast<std::uint32_t>(at - base + kPreferredBase);
	}
	return path;
}

std::uint32_t __fastcall GameSound::PlayDetour(void* actor, void*, int category, int a, int b, int cue, int e) {
	s_owner->sound_.NoteCaller("play", s_owner->Callers(_AddressOfReturnAddress()));
	return s_owner->sound_.OnPlay({actor, category, a, b, cue, e});
}

int __fastcall GameSound::StopDetour(void* actor, void*, std::uint32_t handle) {
	s_owner->sound_.NoteCaller("stop", s_owner->Callers(_AddressOfReturnAddress()));
	if (s_owner->sound_.OnStop(actor, handle)) return 0;
	return s_owner->StopReal(actor, handle);
}

int __fastcall GameSound::PlayingDetour(void* actor, void*, std::uint32_t handle) {
	if (const std::optional<int> stub = s_owner->sound_.OnPlaying(actor, handle)) return *stub;
	return s_owner->PlayingReal(actor, handle);
}

int __fastcall GameSound::CueDetour(void* actor, void*, std::uint32_t handle) {
	if (const std::optional<int> stub = s_owner->sound_.OnCue(actor, handle)) return *stub;
	return s_owner->CueReal(actor, handle);
}

// SetCallback: the binder's {fn, object} goes to BattleSound; on a stub the functor is destroyed as the Actor's own does
// with its by-value argument.
int __fastcall GameSound::SetCallbackDetour(void* actor, void*, std::uint32_t handle, GameFunctor functor) {
	GameSound& game = *s_owner;
	net::SoundCallback asked{};
	if (functor.invoke == game.binderInvoke_ && functor.storage) asked = {functor.storage[0], functor.storage[1] + functor.storage[2]};
	if (!game.sound_.OnSetCallback(actor, handle, asked)) return reinterpret_cast<SetCallbackFn>(game.setCallback_)(actor, handle, functor);
	return functor.release ? reinterpret_cast<int(__cdecl*)(std::uint32_t*)>(functor.release)(functor.storage) : 0;
}

int __fastcall GameSound::SetPositionDetour(void* actor, void*, std::uint32_t handle, const float* xyzw) {
	GameSound& game = *s_owner;
	float position[4];
	std::copy_n(xyzw, 4, position);
	if (game.sound_.OnSetPosition(actor, handle, position)) return 0;
	return reinterpret_cast<SetPositionFn>(game.setPosition_)(actor, handle, xyzw);
}

// A round start's stop of whole categories: `last` is -1 for the one category `first`.
void __fastcall GameSound::StopCategoriesDetour(int first, void* edx, void* actor, int last) {
	GameSound& game = *s_owner;
	const int end = last == -1 ? first + 1 : last;
	if (!game.sound_.OnStopCategories(actor, first, end)) reinterpret_cast<StopCategoriesFn>(game.stopCategories_)(first, edx, actor, last);
}

void __fastcall GameSound::ActorDtorDetour(void* actor, void*) {
	s_owner->sound_.OnActorGone(actor);
	reinterpret_cast<ActorDtorFn>(s_owner->actorDtor_)(actor);
}

} // namespace sfxt::game
