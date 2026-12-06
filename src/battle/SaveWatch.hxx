#pragma once

// A developer's view of a netplay battle's saves (lab builds: the reference record of lab/FrameRecord for a room's
// match, SFXT_LAB_FRAMES, so two copies' saves can be compared part by part with tools/refdiff.py; the coverage line and
// the present probe). GameBattle tells it the inputs each frame is fed and each save that succeeds; NetplayBattle tells it
// a session's Begin and End. Game thread only.

#include "netplay/BattleGame.hxx"

#include <string>

namespace sfxt::battle {

// Who this copy is in the session: a fighter's GGPO player (0: P1) or a watcher, which has no side.
struct Seat {
	int side = 0;
	bool watching = false;
	// "P1", "P2" or "a watcher": how the lab's logs name this copy.
	std::string Label() const { return watching ? "a watcher" : "P" + std::to_string(side + 1); }
};

class SaveWatch {
public:
	virtual ~SaveWatch() = default;
	virtual void Begin(unsigned battle, const Seat& seat) = 0;
	virtual void Fed(const netplay::FrameInputs& inputs) = 0;
	virtual void Saved(int slot, int frame) = 0;
	virtual void End() = 0;
};

} // namespace sfxt::battle
