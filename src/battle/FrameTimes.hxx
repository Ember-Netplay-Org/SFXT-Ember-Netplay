#pragma once

// Where a netplay battle's frame goes (docs/design/EMBER_ROLLBACK_CORE.md section 2.2's budget, X12, in the product: the
// lab's LabClock measures a synctest, this a room's match under real rollbacks). GameBattle times each of its steps
// (StepClock); NetplayBattle adds the session's whole Step (GGPO's calls, the replayed frames inside advance_frame, the
// sounds' and HUD's catch-up), the frame end's poll (ggpo_idle, which may replay frames too) and the frame's whole work
// as the limiter sees it before it waits. A frame whose battle work (step and poll) passes kBudgetMs, or whose whole work
// passes the period by kOverPeriodMs, is a hitch: one line names its parts,
//
//   hitch: frame F: work W ms (step S, poll P, outside the battle O); update Nx U, save Nx V, load Nx L, hash Nx H;
//          <every step of 0.1 ms or more>
//
// where "outside the battle" is the rest of the frame (the game's render, Ember's tick and overlay, the frame end's
// fallback draw). At most kHitchLines lines per battle; the battle's end line counts them all. Game thread only.

#include <array>
#include <cstddef>

#include "battle/GameBattle.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {

class FrameTimes final : public StepClock {
public:
	static constexpr double kBudgetMs = 12.0;     // the core's per-frame budget at depth 8 (R2)
	static constexpr double kOverPeriodMs = 4.0;  // a frame this far past the period is late whatever its cause
	static constexpr unsigned kHitchLines = 120;
	static constexpr std::size_t kSteps = static_cast<std::size_t>(BattleStep::AfterFrame) + 1;

	explicit FrameTimes(netplay::LogSink log) : log_(std::move(log)) {}

	// A battle starts: the counts start over.
	void Begin();
	// StepClock: one of GameBattle's steps.
	void Timed(BattleStep step, double ms) override;
	// The session's Step and the frame end's poll of this frame.
	void Stepped(double ms) { stepMs_ += ms; }
	void Polled(double ms) { pollMs_ += ms; }
	// The limiter is about to wait: the frame's whole work so far (since the limiter's last exit). Logs a hitch, then
	// starts the next frame's sums. `frame` is the session's frame.
	void FrameWorked(int frame, double periodMs, double workMs);
	// The battle's end line.
	void LogBattle() const;

private:
	struct Part {
		double ms = 0;
		unsigned count = 0;
	};

	netplay::LogSink log_;
	std::array<Part, kSteps> parts_{};
	double stepMs_ = 0, pollMs_ = 0;
	unsigned frames_ = 0, hitches_ = 0, outsideHitches_ = 0;
	double worstWorkMs_ = 0, worstBattleMs_ = 0;
};

} // namespace sfxt::battle
