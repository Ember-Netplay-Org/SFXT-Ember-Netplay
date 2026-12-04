#pragma once

// The game's frame end and the limiter it runs (docs/design/EMBER_ROLLBACK_CORE.md section 4.7; [IDA] S 0x577510 /
// C 0x577000, the limiter's wait S 0x56C380 / C 0x56BEF0): one owner of the frame-end hook for every mode of the process.
// Each frame end, on the game thread:
//   1. the overlay's fallback draw (game/D3D9Hooks FrameEnded: when Present stopped passing the device's hook);
//   2. the client's BeforeLimiter (a netplay battle pumps its network here);
//   3. the limiter's period for this frame, from the client: the game's own period lengthened or shortened for pacing,
//      written for this one frame and restored after it unless something else changed it meanwhile (a display change);
//   4. the game's frame end, whose limiter spins until one period after its last exit;
//   5. the client's LimiterDone with the game's period and the frame's measured length (none when the limiter did not
//      run: a lost device keeps its last exit).
// With no client the frame end is the game's own, after the fallback draw.
//
// Every frame's length at the limiter (one exit to the next: the cadence at which frames are shown) is kept, and every
// kSmoothFrames frames, in every mode of the process, one line says how even it was:
//   frames: N: interval p50 A, p99 B, max C ms; over 20 ms D, over 33 ms E; limiter skips F
// (skips: frames the limiter's lateness rule let through without waiting, +0x604).
//
// SFXT_LIMITER_SKEW_PPM=<n> (developer, rung R5 of EMBER_ROLLBACK_CORE.md section 7): the game's period as the client
// sees it is lengthened by n parts per million (negative: shortened), so this copy's clock runs slow (or fast) against
// the other's and the pacer has a real drift to repay. Read once, at the install.
//
// The limiter is the frame end's `this` - 0x5D8: +0x5F0 its last exit (QPC ticks), +0x5F8 its period (float seconds).
// Includes: Windows and Detours through HookSet.

#include <vector>

#include "BattleAddresses.hxx"
#include "HookSet.hxx"

namespace sfxt::game {

class FrameEndClient {
public:
	virtual ~FrameEndClient() = default;
	// The frame ends, before the limiter waits.
	virtual void BeforeLimiter() = 0;
	// The period to wait for this frame (ms), from the game's own and the time the frame has taken since the limiter's
	// last exit.
	virtual double LimiterPeriodMs(double periodMs, double elapsedMs) = 0;
	// The limiter ran: the game's own period and the frame's measured length (ms).
	virtual void LimiterDone(double periodMs, double frameMs) = 0;
};

// Null: the game's own frame end (after the fallback draw).
void SetFrameEndClient(FrameEndClient* client);

// The frame-end hook into `hooks`, for the exe loaded at `image`. Once per process.
void InstallFrameLimiter(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
// The game's period as the pacer and the limiter see it, times `factor` (1: as the game has it): a slow or fast clock for
// rung R5, a lab build's SFXT_LIMITER_SKEW_PPM. Before the first frame.
void SkewFrameLimiter(double factor);

// The smoothness line's arithmetic over one window of frame intervals (ms), for the log and its test.
struct Smoothness {
	double p50 = 0, p99 = 0, max = 0;
	int over20 = 0, over33 = 0;
};
Smoothness MeasureSmoothness(std::vector<float> intervals);

} // namespace sfxt::game
