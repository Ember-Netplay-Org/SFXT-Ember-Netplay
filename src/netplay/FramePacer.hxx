#pragma once

// Two-way rift pacing, as SF4 Ember paces (docs/design/EMBER_ROLLBACK_CORE.md
// section 4.7; SF4's GgpoPacing.cxx and LimitPacedFrame): both machines repay
// half the rift, the one ahead by lengthening its frames, the one behind by
// shortening them, a few milliseconds a frame through the game's own limiter.
// The simulation is never skipped or doubled, and nothing it reads depends on
// this wall-clock bookkeeping.
//
// Two sides, each on the thread that owns it:
// * the pacing tick: Sample once per outer battle frame, after the session's
//   Step (NetplayBattle). It books what the limiter applied since, then feeds
//   the controller one rift sample (or, on a prediction stall, holds the next
//   45 samples instead), and requests the next frame's shift;
// * the limiter (game/FrameLimiter): LimiterPeriodMs before its wait takes the
//   request and gives the period to wait for this frame; LimiterDone after it
//   reports what the frame really changed.
// FrameShiftMailbox carries the request one way and the applied shift back,
// and Reset (a session's start and close) moves its generation on, so a shift
// taken for one session never reports into the next one's debt.

#include "RollbackSession.hxx"

#include "FrameShiftMailbox.hxx"
#include "sf4e__PacingController.hxx"

namespace sfxt::netplay {

// One outer frame as the pacer sees it.
struct PaceSample {
	enum class Kind {
		Gated,    // no frame may advance (startup, a failure, no session): nothing to measure
		Stalled,  // the step hit GGPO's prediction barrier: the rift reading is stale
		Measured, // a frame advanced or could have: `rift` is GGPO's reading
	} kind = Kind::Gated;
	RollbackSession::Rift rift{};
};

// The controller's continuous-mode knobs (sf4e::pacing::PacingController). SFxT's own, measured at delay 0 on two
// copies (docs/design/EMBER_NETPLAY_RUNS.md, part 6): with SF4's dead zone (0.75 frames) and gain (1/120) the rift sat
// at +-0.5 frame, inside the dead zone, and one copy took every rollback (0:793 over two matches); a dead zone of 0.25
// and twice the gain brought the rift to within 0.07 of zero and the split to 626:795, with the same frame cadence.
struct PaceTuning {
	double deadZoneFrames = 0.25;
	double gain = 1.0 / 60.0;      // fraction of the excess rift repaid per sample, per side
	double smoothing = 1.0 / 15.0; // the rift EMA's weight per sample
};

class FramePacer {
public:
	FramePacer();

	// The knobs from now on (kept across Reset).
	void Tune(const PaceTuning& tuning);

	// A session starts or closes: the debt, the rift average and any shift in
	// flight are dropped.
	void Reset();

	// The pacing tick, once per outer frame.
	void Sample(const RollbackSession& session);
	void Sample(const PaceSample& sample);

	// The limiter, before it waits: the period to wait for this frame, from
	// the game's period and the time the frame has taken so far.
	double LimiterPeriodMs(double periodMs, double elapsedMs);
	// The limiter, after it waited: the game's own period and the frame's
	// measured length.
	void LimiterDone(double periodMs, double frameMs);

	const sf4e::pacing::PacingController& Controller() const { return controller_; }

private:
	sf4e::pacing::PacingController controller_{};
	sf4e::pacing::FrameShiftMailbox mailbox_;
	// What the limiter took for the frame it is limiting (limiter side only).
	sf4e::pacing::FrameShiftMailbox::Taken taken_{};
};

} // namespace sfxt::netplay
