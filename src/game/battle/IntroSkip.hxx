#pragma once

// The per-fight intro's skip, as the battle's own flow offers it: the intro demo's "is the skip button pressed"
// check (BattleAddresses.inc flow.introSkip, S 0xB973B0 / C 0xB92790) answered from the players' request instead of
// the raw pads. Ember's battles mask Start on every pad (MenuFlow: a pause on one machine alone desynchronises
// netplay), and the game's own check reads the local machine's pad manager, so its skip can never fire there; a skip
// that reached one machine only would split the match.
//
// The request is netplay's (netplay/IntroSkipPrompt.hxx: both machines' stamped asks, decided by the frame's synced
// inputs); it reaches the check as the frame's decision, and the game's own skip (offline battles, where Start is not
// masked) still runs when nothing decided. This class owns the detour and the frame's answer, nothing of the ask.
//
// The check is a step's thiscall with no arguments (`(**this)(this, &timeState)` through the step's getter, then the
// time state's +0x1F4 bit 0x10 gate). The detour calls it as the game does when nothing decided, so its side effects
// stay the game's; a decided frame returns 1 on top, which is the game's "skip pressed" answer. Game thread only.
// Includes: Windows and Detours through HookSet.

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

class IntroSkip {
public:
	IntroSkip() = default;
	~IntroSkip();
	IntroSkip(const IntroSkip&) = delete;
	IntroSkip& operator=(const IntroSkip&) = delete;

	// The check's detour, for the exe image at `image`. One owner per process: the detour reaches it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// One simulated frame: while it runs, the check answers `skipIntro`. The previous decision is put back when the
	// frame ends, so a battle nothing drives (an offline one) never runs with a stale one.
	class FrameScope {
	public:
		FrameScope(IntroSkip& intro, bool skipIntro);
		~FrameScope();
		FrameScope(const FrameScope&) = delete;
		FrameScope& operator=(const FrameScope&) = delete;

	private:
		IntroSkip& intro_;
		bool outside_;
	};

private:
	using CheckFn = int(__thiscall*)(void* self);

	static IntroSkip* s_owner;
	static int __fastcall CheckDetour(void* self, void* edx);

	void* original_ = nullptr; // the trampoline once HookSet commits
	bool skip_ = false;
};

} // namespace sfxt::game
