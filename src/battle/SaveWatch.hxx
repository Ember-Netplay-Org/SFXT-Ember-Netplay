#pragma once

// A developer's view of a netplay battle's saves (lab builds: the reference record of lab/FrameRecord for a room's
// match, SFXT_LAB_FRAMES, so two copies' saves can be compared part by part with tools/refdiff.py; the coverage line and
// the present probe). GameBattle tells it the inputs each frame is fed and each save that succeeds; NetplayBattle tells it
// a session's Begin and End. Game thread only.

#include "netplay/BattleGame.hxx"
#include "netplay/SessionSeat.hxx"

namespace sfxt::battle {

class SaveWatch {
public:
	virtual ~SaveWatch() = default;
	// `seat`: who this copy is in the session (netplay::Label names it in the logs).
	virtual void Begin(unsigned battle, const netplay::Seat& seat) = 0;
	virtual void Fed(const netplay::FrameInputs& inputs) = 0;
	virtual void Saved(int slot, int frame) = 0;
	virtual void End() = 0;
};

} // namespace sfxt::battle
