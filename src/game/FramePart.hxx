#pragma once

// The game thread's heartbeat, for a hang watchdog on another thread (src/sfxt/HangWatch): which part of its frame the
// game thread is in now, how many battle updates have begun and how many frame ends it has reached (so a thread stuck
// anywhere, not only inside an update, is seen), and which thread it is. The parts: a battle update (game/BattleDriver;
// under a room's match a rollback step), the frame end's netplay poll and the limiter's wait (game/FrameLimiter), the
// overlay's present (ember/EmberHost Frame: the sidecar's frame work, with the Customize visit, Ember's start, Ember's tick
// (the runtime and the helper's I/O) and the overlay's draw as parts of their own); anything else is the game's own code. The game
// presents inside its frame end, after the netplay poll. Every writer is the game thread; readers only read the atomics.
//
// Also where each frame's time went, part by part, from one limiter exit to the next (each part's own time, a nested
// part's not counted twice): the limiter's line for a long frame (game/FrameLimiter). Includes: the standard library.

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace sfxt::game {

enum class FramePart : std::uint8_t {
	Game, BattleUpdate, NetplayPoll, LimiterWait, Present, Costumes, EmberStart, EmberTick, OverlayDraw, Count
};
constexpr std::size_t kFrameParts = static_cast<std::size_t>(FramePart::Count);
// What a hang line says of a part ("a battle update"), and the short name a frame line uses ("battle").
const char* Name(FramePart part);
const char* ShortName(FramePart part);

struct FrameBeat {
	std::atomic<FramePart> part{FramePart::Game};
	std::atomic<long> updates{0};         // battle updates begun (the battle driver's hook, driver or not)
	std::atomic<long> frameEnds{0};       // limiter exits
	std::atomic<unsigned long> thread{0}; // the game thread, from its first update or frame end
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

// A battle update begins (the battle driver's hook; its InPart follows).
void UpdateBegun();
// A frame end reached (the limiter's hook, after the limiter): the frame's part times are kept as the last frame's.
void FrameEndReached();
// The milliseconds each part took in the frame that ended last (game thread).
const std::array<double, kFrameParts>& LastFrameParts();
// One QueryPerformanceCounter tick in milliseconds.
double TickMs();

} // namespace sfxt::game
