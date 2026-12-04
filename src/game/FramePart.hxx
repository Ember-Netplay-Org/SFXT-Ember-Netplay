#pragma once

// Which part of its frame the game thread is in, for a hang watchdog on another thread (src/sfxt/HangWatch): the battle
// update (game/BattleDriver; under a room's match that is a rollback step), the frame end's netplay poll and the
// limiter's wait (game/FrameLimiter), Ember's tick (the runtime, the room client and the helper's I/O) and the overlay's
// draw (ember/EmberHost); anything else is the game's own code. Also how many frame ends the game has reached, so a
// thread stuck anywhere, not only inside an update, is seen. Every writer is the game thread; readers only read.
// Includes: the standard library only.

#include <atomic>
#include <cstdint>

namespace sfxt::game {

enum class FramePart : std::uint8_t { Game, BattleUpdate, NetplayPoll, LimiterWait, EmberTick, OverlayDraw };
const char* Name(FramePart part);

struct FrameBeat {
	std::atomic<FramePart> part{FramePart::Game};
	std::atomic<long> frameEnds{0};
	std::atomic<unsigned long> thread{0}; // the game thread, from its first frame end
};
const FrameBeat& Frames();

// The game thread is in `part` until the scope ends (the part it was in comes back).
class InPart {
public:
	explicit InPart(FramePart part);
	~InPart();
	InPart(const InPart&) = delete;
	InPart& operator=(const InPart&) = delete;

private:
	FramePart before_;
};

// One frame end reached (the limiter's hook, every frame).
void FrameEndReached();

} // namespace sfxt::game
