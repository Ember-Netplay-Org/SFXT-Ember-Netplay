#pragma once

// The battle flow's demo skips, answered by the frame GGPO plays instead of one machine's pads. Each demo scene's "is
// the skip button pressed" check asks the game's skip query (S 0xB96B60 / C 0xB91F40), which reads this machine's pad
// manager and can fall back to a separate local device query. A skip on one machine would split the match.
// - IntroDemo and FloorChangeDemo (Start). Only the synchronized press for the current scene counts, including on a
//   Restart. Recordings play their original decision. Neither check changes the stage or jumps the scene machine.
// - Result scenes and the outro do not take local skips (Start, or LK on the win quote). LK stays on the pads, and
//   the post-match prompt is answered with the same button, so on a frame GGPO plays the check answers "not pressed":
//   the outro runs its full length on both machines, or ends with the Restart a Rematch both chose posts (2026-12-07,
//   EMBER-196: one machine's LK ended its outro alone and the two diverged).
// Outside a frame (a battle nothing drives, as after its session closed) all checks keep the game's own answer.
//
// Each check is a step's thiscall with no arguments (`(**this)(this, &timeState)` through the step's getter, then a time
// state gate). The detours call it as the game does, so its side effects stay the game's, and answer on top of it.
// Game thread only. Includes: Windows and Detours through HookSet.

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

#include <array>

namespace sfxt::game {

class DemoSkips {
	// The frame's answers; `played` false: no frame runs, the game answers.
	struct Frame {
		bool played = false;
		bool skipScene = false;
	};

public:
	DemoSkips() = default;
	~DemoSkips();
	DemoSkips(const DemoSkips&) = delete;
	DemoSkips& operator=(const DemoSkips&) = delete;

	// The checks' detours, for the exe image at `image`. One owner per process: the detours reach it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// One simulated frame: only the intro and floor checks accept a synchronized skip.
	// What was outside is put back when the frame ends, so a battle nothing drives never runs with a stale answer.
	class FrameScope {
	public:
		FrameScope(DemoSkips& skips, bool skipScene);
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
	enum Check { Intro, Floor, RoundResult, MatchResult, Outro, OutroStart, Count };
	template <Check which> void Attach(HookSet& hooks, const void* image, const Code& code, const char* name);
	template <Check which> static int __fastcall Detour(void* self, void* edx);
	std::array<void*, Count> original_{}; // the trampolines once HookSet commits
	Frame frame_;
};

} // namespace sfxt::game
