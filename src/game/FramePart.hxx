#pragma once

// Which part of its frame the game thread is in, for a hang watchdog on another thread (src/sfxt/HangWatch): the battle
// update (game/BattleDriver; under a room's match that is a rollback step), the frame end's netplay poll and the
// limiter's wait (game/FrameLimiter), Ember's tick (the runtime, the room client and the helper's I/O) and the overlay's
// draw (ember/EmberHost); anything else is the game's own code. Also how many frame ends the game has reached, so a
// thread stuck anywhere, not only inside an update, is seen. Every writer is the game thread; readers only read.
// And where the last frame's time went, part by part (each part's own time, a nested part's not counted twice): the
// limiter's line for a long frame (game/FrameLimiter). Includes: the standard library only.

#include <array>
#include <atomic>
#include <cstdint>

namespace sfxt::game {

enum class FramePart : std::uint8_t { Game, BattleUpdate, NetplayPoll, LimiterWait, EmberTick, OverlayDraw };
constexpr std::size_t kFrameParts = 6;
const char* Name(FramePart part);
// The short name a log line uses ("game", "battle", "poll", "limiter", "ember", "overlay").
const char* ShortName(FramePart part);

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

// One frame end reached (the limiter's hook, every frame): the frame's part times are kept as the last frame's.
void FrameEndReached();
// The milliseconds each part took in the frame that ended last (game thread).
const std::array<double, kFrameParts>& LastFrameParts();

} // namespace sfxt::game
