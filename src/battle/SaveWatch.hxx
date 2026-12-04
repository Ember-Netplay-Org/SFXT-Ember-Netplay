#pragma once

// A developer's view of a netplay battle's saves (lab builds: the reference record of lab/FrameRecord for a room's
// match, SFXT_LAB_FRAMES, so two copies' saves can be compared part by part with tools/refdiff.py; the coverage line and
// the present probe). GameBattle tells it the inputs each frame is fed and each save that succeeds; NetplayBattle tells it
// a session's Begin and End. Game thread only.

#include "netplay/BattleGame.hxx"

namespace sfxt::battle {

class SaveWatch {
public:
	virtual ~SaveWatch() = default;
	// `localSlot`: the battle's input slot this copy plays (its side in a 1v1; EMBER_2V2.md's slot order in a 2v2).
	virtual void Begin(unsigned battle, int localSlot) = 0;
	virtual void Fed(const netplay::FrameInputs& inputs) = 0;
	virtual void Saved(int slot, int frame) = 0;
	virtual void End() = 0;
};

} // namespace sfxt::battle
