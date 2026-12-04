#pragma once

// BattleSound's side in the game (BattleSoundGame.cxx): the Actor's hooks and everything that reads or calls the game's own
// memory, behind SoundGame. Private to the sound module; the header exists for BattleSound.cxx and the glue's test.

#include <cstdint>
#include <optional>

#include "../CodePatch.hxx"
#include "BattleSound.hxx"

namespace sfxt::game {

// The game's functor, as SetCallback takes it by value (0x489460's: 0xE318C0, release, clone, storage, invoke; the callee
// destroys it with release(storage)).
struct GameFunctor {
	std::uintptr_t vftable, release, clone;
	std::uint32_t* storage;
	std::uintptr_t invoke;
};

// The voice human test's bytes in the Community exe (BattleSoundGame.cxx says why it is patched), for the tests to plant.
inline constexpr short kVoiceHumanPattern[] = {0x74, 0x05, 0x8B, 0x40, 0x1C, 0xEB, 0x03, 0x83, 0xC8, 0xFF, 0x85, 0xC0, 0xC7,
                                               0x45, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 0x8B, 0x75, 0xEC, 0x0F, 0x94, 0xC3};

// A game shared_ptr {object, counter}.
struct GameShared {
	void* object;
	void* counter;
};

// The game's side of BattleSound. Hooks reach it through one static, set at construction: a detour has no context
// argument. The constructor adds the hooks to `hooks` and applies the voice patch; the object holds the hooks' trampolines,
// so it must outlive them (destroy the HookSet first). One per process.
class GameSound final : public SoundGame {
public:
	GameSound(HookSet& hooks, BattleSound& sound, const BattleAddresses& a, const void* image);
	~GameSound() override;

	std::uint32_t PlayReal(const net::SoundArgs& args) override;
	int StopReal(void* actor, std::uint32_t handle) override;
	// The Actor's own IsPlaying and Cue, for the detours of a handle that is not a stub's.
	int PlayingReal(void* actor, std::uint32_t handle);
	int CueReal(void* actor, std::uint32_t handle);
	bool PlayRefused(void* actor) const override;
	std::size_t Capacity(void* actor, int category) const override;
	bool IsPlaying(void* actor, std::uint32_t handle) const override;
	bool SetStartMs(void* actor, std::uint32_t handle, int ms) override;
	unsigned TakeStartMisses() override;
	std::uint32_t CueLengthMs(int sheet, int cue) const override;
	FollowResult Follow(const net::Sound& real) override;
	ChainStep RunVoiceChain(std::uint32_t voice) override;
	SoundCallbacks Callbacks() const override { return callbacks_; }
	VoiceSim Voices() const override;

private:
	static GameSound* s_owner;

	// The Actor's calls as the game's thiscalls (ecx the Actor, edx unused).
	BattleSound::CallerPath Callers(const void* stack) const;
	static constexpr std::size_t kStackWords = 192;          // how far up the stack the scan reads
	static std::uint32_t __fastcall PlayDetour(void* actor, void*, int category, int a, int b, int cue, int e);
	static int __fastcall StopDetour(void* actor, void*, std::uint32_t handle);
	static int __fastcall PlayingDetour(void* actor, void*, std::uint32_t handle);
	static int __fastcall CueDetour(void* actor, void*, std::uint32_t handle);
	static int __fastcall SetCallbackDetour(void* actor, void*, std::uint32_t handle, GameFunctor functor);
	static int __fastcall SetPositionDetour(void* actor, void*, std::uint32_t handle, const float* xyzw);
	static void __fastcall StopCategoriesDetour(int first, void* edx, void* actor, int last);
	static void __fastcall ActorDtorDetour(void* actor, void*);

	void AttachHooks(HookSet& hooks, const BattleAddresses& a);
	void ApplyVoicePatch(const void* image);

	BattleSound& sound_;

	const void* image_;          // the exe's loaded base, for callers' VAs

	std::uint32_t imageSize_;     // its PE image size
	// Each trampoline starts as the function's address and becomes the trampoline when the HookSet commits.
	void* play_ = nullptr;
	void* stop_ = nullptr;
	void* playing_ = nullptr;
	void* cue_ = nullptr;
	void* actorDtor_ = nullptr;
	void* setCallback_ = nullptr;
	void* setPosition_ = nullptr;
	void* stopCategories_ = nullptr;

	SoundCallbacks callbacks_;
	std::uintptr_t binderInvoke_ = 0;
	std::size_t criStartMs_ = 0;
	bool startTimesSet_ = false;
	unsigned startMisses_ = 0;

	// The voices: the cue sheet registry's variable and the voice chain's calls; all 0 on a build without them.
	std::uintptr_t cueSheets_ = 0, voiceEvent_ = 0, voiceOwner_ = 0, voicePartner_ = 0, voiceComponent_ = 0, sharedRelease_ = 0;
	std::optional<CodePatch> humanPatch_;
	bool humanPatched_ = false;
};

} // namespace sfxt::game
