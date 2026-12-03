// BattleSound's side in the game (src/game/battle/BattleSoundGame.cxx) over a fake exe image: the Actor's hooks are real
// Detours hooks over small functions written into the image, the Actor's memory is laid out as the game's (players per
// category, cue sheets, voice components), so the detours, the trampolines, the voice chain's register thunks, the cue
// length walk and the voice patch run as they do in the game while the game is not there.

#include <cstring>
#include <vector>

#include "game/battle/BattleSound.hxx"
#include "game/battle/BattleSoundGame.hxx"
#include "game/battle/SoundExtraAddresses.hxx"

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

using Bytes = std::vector<std::uint8_t>;

void Put32(Bytes& bytes, std::uintptr_t value) {
	for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
template <typename T>
std::uintptr_t Address(T* pointer) {
	return reinterpret_cast<std::uintptr_t>(pointer);
}
// code: bytes, each address appended as 4 bytes where the caller adds it.
Bytes Asm(std::initializer_list<std::uint8_t> head, std::uintptr_t address = 0, std::initializer_list<std::uint8_t> tail = {}) {
	Bytes bytes(head);
	if (address) Put32(bytes, address);
	bytes.insert(bytes.end(), tail.begin(), tail.end());
	return bytes;
}
void PutCode(FakeImage& image, std::size_t offset, const Bytes& bytes) {
	std::memcpy(image.At(offset), bytes.data(), bytes.size());
}

// How often each original ran (the game's functions count their calls).
unsigned g_stop, g_dtor, g_setCallback, g_setPosition, g_stopCategories, g_release;
// What the voice chain's fake functions saw.
unsigned g_releases, g_lastEvent, g_lastComponent, g_ownerComponent;

constexpr std::size_t kPlay = 0x3000, kStop = 0x3100, kPlaying = 0x3200, kCue = 0x3300, kDtor = 0x3400, kSetCallback = 0x3500,
                      kSetPosition = 0x3600, kStopCategories = 0x3700, kRelease = 0x3800, kCueSheets = 0x7000, kOwner = 0x6000,
                      kPartner = 0x6100, kVoiceComponent = 0x6200, kSharedRelease = 0x6300, kVoiceEvent = 0x6400, kAnswer = 0x6500,
                      kCallbackStops = 0x6600, kCallbackRuns = 0x6700, kBinder = 0x6800, kPatchSite = 0x5000;
const short kPrologue[] = {0x55, 0x8B, 0xEC};

// The Actor's functions: each starts `push ebp; mov ebp, esp`, counts its call where it matters and returns a constant.
void PutActor(FakeImage& image) {
	PutCode(image, kPlay, Asm({0x55, 0x8B, 0xEC, 0xB8, 0x34, 0x12, 0x00, 0x00, 0x5D, 0xC2, 0x14, 0x00}));            // 0x1234, ret 0x14
	PutCode(image, kStop, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_stop), {0x33, 0xC0, 0x5D, 0xC2, 0x04, 0x00}));
	PutCode(image, kPlaying, Asm({0x55, 0x8B, 0xEC, 0xB8, 0x07, 0x00, 0x00, 0x00, 0x5D, 0xC2, 0x04, 0x00}));       // 7
	PutCode(image, kCue, Asm({0x55, 0x8B, 0xEC, 0xB8, 0x09, 0x00, 0x00, 0x00, 0x5D, 0xC2, 0x04, 0x00}));           // 9
	PutCode(image, kDtor, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_dtor), {0x5D, 0xC3}));
	PutCode(image, kSetCallback, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_setCallback), {0xB8, 0x55, 0x00, 0x00, 0x00, 0x5D, 0xC2, 0x18, 0x00}));
	PutCode(image, kSetPosition, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_setPosition), {0x33, 0xC0, 0x5D, 0xC2, 0x08, 0x00}));
	PutCode(image, kStopCategories, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_stopCategories), {0x5D, 0xC2, 0x08, 0x00}));
	PutCode(image, kRelease, Asm({0x55, 0x8B, 0xEC, 0xFF, 0x05}, Address(&g_release), {0x33, 0xC0, 0x5D, 0xC3}));
}

BattleAddresses Table(bool voices) {
	BattleAddresses a;
	auto at = [](std::size_t offset) { return Code{kPreferredBase + offset, kPrologue}; };
	a.sound.play = at(kPlay);
	a.sound.stop = at(kStop);
	a.sound.playing = at(kPlaying);
	a.sound.cue = at(kCue);
	a.sound.actorDtor = at(kDtor);
	a.sound.setCallback = at(kSetCallback);
	a.sound.setPosition = at(kSetPosition);
	a.sound.stopCategories = at(kStopCategories);
	a.sound.cueSheets = Global{kPreferredBase + kCueSheets};
	if (voices) a.components.voiceComponent = Code{kPreferredBase + kVoiceComponent, {}};
	return a;
}

SoundExtraAddresses Callbacks() {
	SoundExtraAddresses x;
	x.binderInvoke = kPreferredBase + kBinder;
	x.voiceChainCallback = kPreferredBase + 0x6900;
	x.voiceCallback = kPreferredBase + 0x6A00;
	x.effectCallback = kPreferredBase + 0x6B00;
	x.effectTrackedCallback = kPreferredBase + 0x6C00;
	return x;
}

SoundExtraAddresses Voices() {
	SoundExtraAddresses x = Callbacks();
	x.voiceEvent = kPreferredBase + kVoiceEvent;
	x.voiceOwner = kPreferredBase + kOwner;
	x.voicePartner = kPreferredBase + kPartner;
	x.sharedRelease = kPreferredBase + kSharedRelease;
	return x;
}

// An Actor's memory: category 4 has four players, category 5 one (with a CRI player behind it), the others none.
struct FakeActor {
	alignas(8) std::uint8_t bytes[0x400] = {};
	std::uint8_t fourPlayers[4 * 8] = {};
	std::uint8_t onePlayer[8] = {};
	alignas(8) std::uint8_t player[0x80] = {};
	std::uint8_t cri[0x80] = {};
	std::uint8_t* criField = cri;                                   // the implementation's first field: the CRI handle
	std::uint8_t* implPtr = reinterpret_cast<std::uint8_t*>(&criField); // the shared_ptr's object

	FakeActor() {
		SetPlayers(4, fourPlayers, 4);
		SetPlayers(5, onePlayer, 1);
		*reinterpret_cast<std::uint8_t**>(onePlayer) = player;
		*reinterpret_cast<std::uint16_t*>(player + 0x3C) = 9;                 // the serial
		*reinterpret_cast<int*>(player + 0x38) = 3;                           // the cue: playing
		*reinterpret_cast<std::uint8_t***>(player + 0x10) = &implPtr;        // P+0x10: shared_ptr to the Sound::Player
	}
	void SetPlayers(unsigned category, std::uint8_t* first, std::size_t count) {
		auto** vector = reinterpret_cast<std::uint8_t**>(bytes + 0x54 + 0x10 * category);
		vector[0] = first;
		vector[1] = first + 8 * count;
	}
	static constexpr std::uint32_t kHandle = 5 | 0 << 8 | 9 << 16; // the one player of category 5
};

bool IsStub(std::uint32_t handle) {
	return (handle & 0xFF00) == 0xFF00;
}

using PlayFn = std::uint32_t(__thiscall*)(void*, int, int, int, int, int);
using HandleFn = int(__thiscall*)(void*, std::uint32_t);
using SetCallbackFn = int(__thiscall*)(void*, std::uint32_t, GameFunctor);
using SetPositionFn = int(__thiscall*)(void*, std::uint32_t, const float*);
using StopCategoriesFn = void(__fastcall*)(int, void*, void*, int);

struct Calls {
	FakeImage& image;
	std::uint32_t Play(void* actor, int category) const { return reinterpret_cast<PlayFn>(image.At(kPlay))(actor, category, 1, 2, 0, 0); }
	int Stop(void* actor, std::uint32_t h) const { return reinterpret_cast<HandleFn>(image.At(kStop))(actor, h); }
	int Playing(void* actor, std::uint32_t h) const { return reinterpret_cast<HandleFn>(image.At(kPlaying))(actor, h); }
	int Cue(void* actor, std::uint32_t h) const { return reinterpret_cast<HandleFn>(image.At(kCue))(actor, h); }
	void Dtor(void* actor) const { reinterpret_cast<void(__thiscall*)(void*)>(image.At(kDtor))(actor); }
	int SetCallback(void* actor, std::uint32_t h, GameFunctor f) const { return reinterpret_cast<SetCallbackFn>(image.At(kSetCallback))(actor, h, f); }
	int SetPosition(void* actor, std::uint32_t h, const float* p) const { return reinterpret_cast<SetPositionFn>(image.At(kSetPosition))(actor, h, p); }
	void StopCategories(void* actor, int first, int last) const {
		reinterpret_cast<StopCategoriesFn>(image.At(kStopCategories))(first, nullptr, actor, last);
	}
};

void ResetCounters() {
	g_stop = g_dtor = g_setCallback = g_setPosition = g_stopCategories = g_release = 0;
	g_releases = g_lastEvent = g_lastComponent = g_ownerComponent = 0;
}

void WithoutTheCallbackColumnsTheActorsCallbacksAreLeftAlone() { // Steam: no binder, no voices
	FakeImage image(0);
	PutActor(image);
	ResetCounters();
	FakeActor actor;
	BattleSound sound;
	HookSet hooks;
	sound.InstallInto(hooks, Table(false), SoundExtraAddresses{}, image.At(0));
	CHECK(hooks.Commit());
	CHECK(sound.Voices() == VoiceSim::Absent);
	CHECK_EQ(*image.At(kPlay), 0xE9);        // hooked: Detours' jump
	CHECK_EQ(*image.At(kSetCallback), 0x55); // not hooked
	CHECK_EQ(*image.At(kStopCategories), 0x55);
	const Calls calls{image};
	sound.PrepareSlots(4);
	sound.BeginBattle();
	CHECK_EQ(calls.Play(&actor, 4), 0x1234u); // outside a frame the Actor's own Play runs, through the trampoline
	std::uint32_t stub = 0;
	{
		BattleSound::FrameScope scope(sound);
		sound.BeginFrame({1, true});
		stub = calls.Play(&actor, 4);
		CHECK(IsStub(stub));
		CHECK_EQ(calls.Playing(&actor, stub), 1);
		CHECK_EQ(calls.Cue(&actor, stub), 0);
		CHECK_EQ(calls.Stop(&actor, stub), 0);
		CHECK_EQ(g_stop, 0u); // a stub never reaches the Actor
		CHECK_EQ(calls.Playing(&actor, stub), 0);
		CHECK_EQ(calls.Play(&actor, 13), 0u); // no such category: as the Actor's Play fails
		CHECK_EQ(calls.Playing(&actor, FakeActor::kHandle), 7); // a real handle: the Actor answers
		CHECK_EQ(calls.Cue(&actor, FakeActor::kHandle), 9);
	}
	CHECK_EQ(calls.Playing(&actor, stub), 0);
	CHECK_EQ(calls.Cue(&actor, stub), -1);
	CHECK_EQ(calls.Stop(&actor, FakeActor::kHandle), 0);
	CHECK_EQ(g_stop, 1u);
	{
		BattleSound::FrameScope scope(sound);
		sound.BeginFrame({2, true});
		const std::uint32_t again = calls.Play(&actor, 4);
		CHECK_EQ(calls.Playing(&actor, again), 1);
		calls.Dtor(&actor); // the Actor goes: its stubs are forgotten, then its own destructor runs
		CHECK_EQ(g_dtor, 1u);
		CHECK_EQ(calls.Playing(&actor, again), 0);
	}
	sound.EndBattle();
}

void WithTheCallbackColumnsASubstitutedCallbackStaysWithItsStub() {
	FakeImage image(0);
	PutActor(image);
	ResetCounters();
	FakeActor actor;
	BattleSound sound;
	HookSet hooks;
	sound.InstallInto(hooks, Table(false), Callbacks(), image.At(0));
	CHECK(hooks.Commit());
	CHECK_EQ(*image.At(kSetCallback), 0xE9);
	CHECK_EQ(*image.At(kSetPosition), 0xE9);
	CHECK_EQ(*image.At(kStopCategories), 0xE9);
	CHECK(sound.Voices() == VoiceSim::Absent); // callbacks are not voices
	const Calls calls{image};
	sound.PrepareSlots(4);
	sound.BeginBattle();
	std::uint32_t storage[3] = {static_cast<std::uint32_t>(Address(image.At(0x6A00))), 0x10, 0x20}; // {fn, adjust, object}
	const GameFunctor binder{0, Address(image.At(kRelease)), 0, storage, Address(image.At(kBinder))};
	const float position[4] = {1.0f, 2.0f, 3.0f, 4.0f};
	{
		BattleSound::FrameScope scope(sound);
		sound.BeginFrame({1, true});
		const std::uint32_t stub = calls.Play(&actor, 4);
		CHECK_EQ(calls.SetCallback(&actor, stub, binder), 0);
		CHECK_EQ(g_setCallback, 0u); // kept with the stub, not given to the Actor
		CHECK_EQ(g_release, 1u);     // and the functor destroyed as the Actor's own does
		CHECK_EQ(calls.SetPosition(&actor, stub, position), 0);
		CHECK_EQ(g_setPosition, 0u);
		CHECK_EQ(calls.SetCallback(&actor, FakeActor::kHandle, binder), 0x55); // a real handle: the Actor's own, functor and all
		CHECK_EQ(g_setCallback, 1u);
		CHECK_EQ(g_release, 1u);
		CHECK_EQ(calls.SetPosition(&actor, FakeActor::kHandle, position), 0);
		CHECK_EQ(g_setPosition, 1u);
		calls.StopCategories(&actor, 4, -1); // one category: -1 for the end
		CHECK_EQ(g_stopCategories, 0u);
	}
	calls.StopCategories(&actor, 4, 5); // outside a frame the Actor's own
	CHECK_EQ(g_stopCategories, 1u);
	CHECK_EQ(sound.Tally().callbacks, 1u);
	CHECK_EQ(sound.Tally().positions, 1u);
	CHECK_EQ(sound.Tally().categoryStops, 1u);
}

void TheVoicePatchIsAppliedOnceFoundAndRevertedWithTheObject() {
	FakeImage image(0);
	PutActor(image);
	const SoundExtraAddresses community = SoundExtraAddressesFor(ExeBuild::Community);
	const SoundExtraAddresses withPattern = [&] {
		SoundExtraAddresses x = Voices();
		x.voiceHumanPattern = community.voiceHumanPattern;
		x.voiceHumanOffset = community.voiceHumanOffset;
		x.voiceHumanBytes = community.voiceHumanBytes;
		return x;
	}();
	{
		BattleSound sound;
		HookSet hooks;
		sound.InstallInto(hooks, Table(true), withPattern, image.At(0));
		CHECK(sound.Voices() == VoiceSim::PatchFailed); // the pattern is not in the image
		CHECK(hooks.Commit());
	}
	Bytes site;
	for (short b : community.voiceHumanPattern) site.push_back(static_cast<std::uint8_t>(b));
	PutCode(image, kPatchSite, site);
	{
		BattleSound sound;
		HookSet hooks;
		sound.InstallInto(hooks, Table(true), withPattern, image.At(0));
		CHECK(sound.Voices() == VoiceSim::Patched);
		CHECK_EQ(image.At(kPatchSite)[10], 0xD1); // `test eax, eax` is `shr eax, 1`
		CHECK_EQ(image.At(kPatchSite)[11], 0xE8);
		CHECK_EQ(image.At(kPatchSite)[9], 0xFF);  // and nothing around it
	}
	CHECK_EQ(image.At(kPatchSite)[10], 0x85); // the object going puts the game's bytes back
	CHECK_EQ(image.At(kPatchSite)[11], 0xC0);
	{
		BattleSound sound;
		HookSet hooks;
		sound.InstallInto(hooks, Table(false), withPattern, image.At(0)); // no voice component getter on this build
		CHECK(sound.Voices() == VoiceSim::Absent);
		CHECK_EQ(image.At(kPatchSite)[10], 0x85); // so the human test is left alone
	}
}

// The chain part of a voice's end: owner -> partner -> the partner's voice component -> the voice event, with the game's
// register conventions, the releases in its order, and the voice's next event cleared.
void TheVoiceChainRunsThroughTheGamesRegisterConventions() {
	FakeImage image(0);
	PutActor(image);
	ResetCounters();
	alignas(8) static std::uint8_t voice[0x200], ownerObject[0x40], partnerObject[0x200], partnerVoice[0x40];
	static void* vtable[0x100 / 4 + 1];
	std::memset(voice, 0, sizeof voice);
	std::memset(partnerObject, 0, sizeof partnerObject);
	vtable[0xA0 / 4] = image.At(kAnswer);
	*reinterpret_cast<void***>(partnerObject) = vtable;
	// owner: ecx the component, esi the out shared_ptr {object, counter}; clobbers esi and ebx as the game's code may.
	{
		Bytes owner = Asm({0x89, 0x0D}, Address(&g_ownerComponent), {0xC7, 0x06});
		Put32(owner, Address(ownerObject));
		const Bytes rest = {0xC7, 0x46, 0x04, 0x01, 0x00, 0x00, 0x00, 0xBE, 0xAD, 0xDE, 0x00, 0x00, 0xBB, 0xEF, 0xBE, 0x00, 0x00, 0xC3};
		owner.insert(owner.end(), rest.begin(), rest.end());
		PutCode(image, kOwner, owner);
	}
	{ // partner: esi the owner object, edi the out shared_ptr; clobbers edi and esi.
		Bytes partner = {0xC7, 0x07};
		Put32(partner, Address(partnerObject));
		const Bytes rest = {0xC7, 0x47, 0x04, 0x01, 0x00, 0x00, 0x00, 0xBF, 0x01, 0x00, 0x00, 0x00, 0xBE, 0x02, 0x00, 0x00, 0x00, 0xC3};
		partner.insert(partner.end(), rest.begin(), rest.end());
		PutCode(image, kPartner, partner);
	}
	{ // voice component: stdcall (out, &partner), ret 8
		Bytes component = {0x8B, 0x44, 0x24, 0x04, 0xC7, 0x00};
		Put32(component, Address(partnerVoice));
		const Bytes rest = {0xC7, 0x40, 0x04, 0x01, 0x00, 0x00, 0x00, 0xC2, 0x08, 0x00};
		component.insert(component.end(), rest.begin(), rest.end());
		PutCode(image, kVoiceComponent, component);
	}
	PutCode(image, kSharedRelease, Asm({0xFF, 0x05}, Address(&g_releases), {0xC3})); // eax the shared_ptr, counted
	{ // voice event: stdcall (component, event, flag), ret 0xC
		Bytes event = {0x8B, 0x44, 0x24, 0x08, 0xA3};
		Put32(event, Address(&g_lastEvent));
		const Bytes next = {0x8B, 0x44, 0x24, 0x04, 0xA3};
		event.insert(event.end(), next.begin(), next.end());
		Put32(event, Address(&g_lastComponent));
		const Bytes rest = {0xC2, 0x0C, 0x00};
		event.insert(event.end(), rest.begin(), rest.end());
		PutCode(image, kVoiceEvent, event);
	}
	PutCode(image, kAnswer, Asm({0x33, 0xC0, 0xC3})); // the partner's vf+0xA0: no
	BattleSound sound;
	HookSet hooks;
	GameSound game(hooks, sound, Table(true), Voices(), image.At(0));

	*reinterpret_cast<int*>(voice + 0x174) = 5;
	const std::uint32_t voiceAddress = static_cast<std::uint32_t>(Address(voice));
	ChainStep step = game.RunVoiceChain(voiceAddress);
	CHECK(step.partner == partnerVoice);
	CHECK_EQ(step.event, 5);
	CHECK_EQ(g_ownerComponent, voiceAddress);
	CHECK_EQ(g_lastEvent, 5u);
	CHECK_EQ(g_lastComponent, static_cast<unsigned>(Address(partnerVoice)));
	CHECK_EQ(g_releases, 3u);
	CHECK_EQ(*reinterpret_cast<int*>(voice + 0x174), -1); // the chain is spent
	step = game.RunVoiceChain(voiceAddress);
	CHECK(step.partner == nullptr);
	CHECK_EQ(g_releases, 3u); // nothing taken, nothing released

	// Event 3 plays only when the partner answers its vf+0xA0 or is clear of the flags 0x180 at +0x94.
	g_lastEvent = 0;
	*reinterpret_cast<int*>(voice + 0x174) = 3;
	*reinterpret_cast<unsigned*>(partnerObject + 0x94) = 0x180;
	step = game.RunVoiceChain(voiceAddress);
	CHECK(step.partner == partnerVoice);
	CHECK_EQ(g_lastEvent, 0u);                            // not played
	CHECK_EQ(*reinterpret_cast<int*>(voice + 0x174), -1); // and the chain is spent all the same
	*reinterpret_cast<int*>(voice + 0x174) = 3;
	*reinterpret_cast<unsigned*>(partnerObject + 0x94) = 0;
	game.RunVoiceChain(voiceAddress);
	CHECK_EQ(g_lastEvent, 3u);
	CHECK(game.RunVoiceChain(0).partner == nullptr); // no voice at all
}

// The cue sheet registry as the game lays it out (see CueLengthMs): sheet 0 is gone, sheet 1 has three cues.
void ACueLengthIsReadFromItsSheetsCueTable() {
	FakeImage image(0);
	PutActor(image);
	alignas(8) static std::uint8_t registry[128], counterDead[8], counterAlive[8], inner[64], acb[32], tables[400], table[64], rows[48];
	static std::uint8_t* innerHolder;
	static std::uint16_t columns[7];
	std::memset(registry, 0, sizeof registry);
	std::memset(rows, 0, sizeof rows);
	InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(registry + 40));
	static std::uint8_t entries[2 * 8];
	*reinterpret_cast<std::uint8_t**>(registry + 8) = entries;
	*reinterpret_cast<std::uint8_t**>(registry + 12) = entries + sizeof entries;
	*reinterpret_cast<LONG*>(counterAlive + 4) = 1;
	*reinterpret_cast<LONG*>(counterDead + 4) = 0;
	innerHolder = inner;
	*reinterpret_cast<std::uint8_t**>(entries) = reinterpret_cast<std::uint8_t*>(&innerHolder); // sheet 0: a dead weak_ptr
	*reinterpret_cast<std::uint8_t**>(entries + 4) = counterDead;
	*reinterpret_cast<std::uint8_t**>(entries + 8) = reinterpret_cast<std::uint8_t*>(&innerHolder);
	*reinterpret_cast<std::uint8_t**>(entries + 12) = counterAlive;
	*reinterpret_cast<std::uint8_t**>(inner + 28) = acb;
	*reinterpret_cast<std::uint8_t**>(acb + 0xC) = tables;
	std::uint8_t* reader = tables + 276;
	*reinterpret_cast<std::uint8_t**>(reader) = table;
	*reinterpret_cast<std::uint32_t*>(reader + 40) = 3; // rows
	*reinterpret_cast<std::uint16_t*>(table + 20) = 7;  // columns
	*reinterpret_cast<std::uint8_t**>(table + 4) = rows;
	*reinterpret_cast<std::uint32_t*>(table + 16) = 16; // row size
	for (std::uint16_t i = 0; i < 7; ++i) columns[i] = static_cast<std::uint16_t>(2 * i);
	*reinterpret_cast<std::uint16_t**>(table + 32) = columns;
	const std::uint8_t length1[4] = {0x00, 0x00, 0x09, 0x5C}; // 2396 ms, big-endian, in row 1's column 6 (+12)
	const std::uint8_t loop[4] = {0xFF, 0xFF, 0xFF, 0xFF};    // a looping cue
	std::memcpy(rows + 16 + 12, length1, 4);
	std::memcpy(rows + 32 + 12, loop, 4);
	*reinterpret_cast<std::uint8_t**>(image.At(kCueSheets)) = registry;

	BattleSound sound;
	HookSet hooks;
	GameSound game(hooks, sound, Table(true), Voices(), image.At(0));
	CHECK_EQ(game.CueLengthMs(1, 1), 2396u);
	CHECK_EQ(game.CueLengthMs(1, 0), 0u);  // a cue with no length
	CHECK_EQ(game.CueLengthMs(1, 2), 0u);  // a looping one
	CHECK_EQ(game.CueLengthMs(1, 3), 0u);  // past the table
	CHECK_EQ(game.CueLengthMs(0, 1), 0u);  // a sheet that is gone
	CHECK_EQ(game.CueLengthMs(2, 1), 0u);  // past the registry
	CHECK_EQ(game.CueLengthMs(-1, 1), 0u);
	CHECK_EQ(game.CueLengthMs(1, -1), 0u);
	GameSound without(hooks, sound, Table(false), SoundExtraAddresses{}, image.At(0)); // Steam: the sheets are not read
	CHECK_EQ(without.CueLengthMs(1, 1), 0u);
	CHECK(without.Voices() == VoiceSim::Absent);
	DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(registry + 40));
}

void AStartTimeIsWrittenToTheCriPlayerBehindTheActorsPlayer() {
	FakeImage image(0);
	PutActor(image);
	ResetCounters();
	PutCode(image, kCallbackStops, Asm({0x33, 0xC0, 0xC2, 0x08, 0x00}));             // thiscall (object, cri, position): 0
	PutCode(image, kCallbackRuns, Asm({0xB8, 0x01, 0x00, 0x00, 0x00, 0xC2, 0x08, 0x00})); // 1
	FakeActor actor;
	SoundExtraAddresses x = Callbacks();
	x.criStartMs = 0x48;
	BattleSound sound;
	HookSet hooks;
	GameSound game(hooks, sound, Table(false), x, image.At(0));
	const int* start = reinterpret_cast<const int*>(actor.cri + 0x48);
	CHECK(!game.SetStartMs(&actor, FakeActor::kHandle, 0)); // no start time was ever set: nothing to put back
	CHECK(game.SetStartMs(&actor, FakeActor::kHandle, 50));
	CHECK_EQ(*start, 50);
	CHECK(game.SetStartMs(&actor, FakeActor::kHandle, 0)); // now every later play sets its own
	CHECK_EQ(*start, 0);
	CHECK_EQ(game.TakeStartMisses(), 0u);
	CHECK(!game.SetStartMs(&actor, 5 | 0 << 8 | 8 << 16, 50)); // a handle whose serial is not the player's
	CHECK(!game.SetStartMs(&actor, 0, 50));
	CHECK_EQ(game.TakeStartMisses(), 2u);
	CHECK_EQ(game.TakeStartMisses(), 0u);

	CHECK(game.IsPlaying(&actor, FakeActor::kHandle));
	CHECK_EQ(game.Capacity(&actor, 4), std::size_t{4});
	CHECK_EQ(game.Capacity(&actor, 6), std::size_t{0});
	CHECK_EQ(game.Capacity(&actor, 13), std::size_t{0});
	CHECK(!game.PlayRefused(&actor));
	*reinterpret_cast<int*>(actor.bytes + 0x1F8) = 1;
	CHECK(game.PlayRefused(&actor));

	// Follow: the position, then the callback, which stops the sound when it answers 0.
	sfxt::net::Sound real;
	real.args.actor = &actor;
	real.handle = FakeActor::kHandle;
	real.position.set = true;
	real.callback = {static_cast<std::uint32_t>(Address(image.At(kCallbackRuns))), 7};
	CHECK(game.Follow(real) == FollowResult::Followed);
	CHECK_EQ(g_setPosition, 1u);
	real.callback.fn = static_cast<std::uint32_t>(Address(image.At(kCallbackStops)));
	CHECK(game.Follow(real) == FollowResult::CallbackStopped);
	CHECK_EQ(g_stop, 1u); // the sound was stopped through the Actor's own Stop
	*reinterpret_cast<int*>(actor.player + 0x38) = -1; // the player ended
	CHECK(!game.IsPlaying(&actor, FakeActor::kHandle));
	CHECK(game.Follow(real) == FollowResult::Ended);
}

} // namespace

int main() {
	WithoutTheCallbackColumnsTheActorsCallbacksAreLeftAlone();
	WithTheCallbackColumnsASubstitutedCallbackStaysWithItsStub();
	TheVoicePatchIsAppliedOnceFoundAndRevertedWithTheObject();
	TheVoiceChainRunsThroughTheGamesRegisterConventions();
	ACueLengthIsReadFromItsSheetsCueTable();
	AStartTimeIsWrittenToTheCriPlayerBehindTheActorsPlayer();
	std::puts("battle_sound_game_test: ok");
	return 0;
}
