#pragma once

// The battle flow's demo skips, answered by the frame GGPO plays instead of one machine's pads. Each demo scene's "is
// the skip button pressed" check asks the game's skip query (S 0xB96B60 / C 0xB91F40), which reads this machine's pad
// manager: a skip that reached one machine only would split the match. Two checks can fire in an Ember battle:
// - the intro demo's (Start; BattleAddresses.inc flow.introSkip). Ember's battles mask Start on every pad (MenuFlow: a
//   pause on one machine alone desynchronises netplay), so the players' skip travels as netplay's request
//   (netplay/IntroSkipPrompt.hxx: both machines' asks, decided by the frame's synced inputs) and reaches the check as
//   the frame's decision; the game's own answer stands whenever nothing decided.
// - the outro demo's (LK, the win quote's confirm; flow.outroSkip). LK is a fighting button and stays on the pads, and
//   the post-match prompt is answered with the same button, so on a frame GGPO plays the check answers "not pressed":
//   the outro runs its full length on both machines, or ends with the Restart a Rematch both chose posts (2026-12-07,
//   EMBER-196: one machine's LK ended its outro alone and the two diverged).
// Every other demo's check asks Start only, which the mask covers. Outside a frame (a battle nothing drives, as after
// its session closed) both checks keep the game's own answer.
//
// Each check is a step's thiscall with no arguments (`(**this)(this, &timeState)` through the step's getter, then a time
// state gate). The detours call it as the game does, so its side effects stay the game's, and answer on top of it.
// Game thread only. Includes: Windows and Detours through HookSet.

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

class DemoSkips {
	// The frame's answers; `played` false: no frame runs, the game answers.
	struct Frame {
		bool played = false;
		bool skipIntro = false;
	};

public:
	DemoSkips() = default;
	~DemoSkips();
	DemoSkips(const DemoSkips&) = delete;
	DemoSkips& operator=(const DemoSkips&) = delete;

	// The checks' detours, for the exe image at `image`. One owner per process: the detours reach it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// One simulated frame: while it runs, the intro's check answers `skipIntro` and the outro's answers "not pressed".
	// What was outside is put back when the frame ends, so a battle nothing drives never runs with a stale answer.
	class FrameScope {
	public:
		FrameScope(DemoSkips& skips, bool skipIntro);
		~FrameScope();
		FrameScope(const FrameScope&) = delete;
		FrameScope& operator=(const FrameScope&) = delete;

	private:
		DemoSkips& skips_;
		Frame outside_;
	};

private:
	using CheckFn = int(__thiscall*)(void* self);

	static DemoSkips* s_owner;
	static int __fastcall IntroDetour(void* self, void* edx);
	static int __fastcall OutroDetour(void* self, void* edx);

	void* intro_ = nullptr; // the trampolines once HookSet commits
	void* outro_ = nullptr;
	Frame frame_;
};

} // namespace sfxt::game
