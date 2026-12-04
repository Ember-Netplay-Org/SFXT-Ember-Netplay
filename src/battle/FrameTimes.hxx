#pragma once

// Where a netplay battle's frame goes (docs/design/EMBER_ROLLBACK_CORE.md section 2.2's budget, X12, in the product: the
// lab's LabClock measures a synctest, this a room's match under real rollbacks). GameBattle times each of its steps
// (StepClock); NetplayBattle adds the session's whole Step (GGPO's calls, the replayed frames inside advance_frame, the
// sounds' and HUD's catch-up), the frame end's poll (ggpo_idle, which may replay frames too) and the frame's whole work
// as the limiter sees it before it waits. A frame whose battle work (step and poll) passes kBudgetMs, or whose whole work
// passes the period by kOverPeriodMs, is a hitch: one line names its parts,
//
//   hitch: frame F: work W ms (step S, poll P, outside the battle O); update Nx U, save Nx V, load Nx L, hash Nx H;
//          <every step of 0.1 ms or more>; ggpo: idle I, add A, sync Y, advance V (save, load, replay R)
//
// where "outside the battle" is the rest of the frame (the game's render, Ember's tick and overlay, the frame end's
// fallback draw) and the ggpo part is the session's GGPO calls as the library's rollback diagnostics time them (the
// advance includes its save, any rollback's load and replayed updates, and GGPO's own network poll). At most
// kHitchLines lines per battle. The battle's end line counts them all and gives the battle work's (step and poll)
// median, 99th percentile and maximum over every frame:
//
//   times: battle: N frames, H hitches (O outside the battle's work), battle work p50 A, p99 B, max C ms; worst work W ms;
//          rollback depths 1:a 2:b 3:c 4:d 5-6:e 7-8:f 9-12:g 13+:h
//
// (the depths are the diagnostics' replay bursts: the frames one GGPO call replayed).
// Game thread only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "sf4e__RollbackDiagnostics.hxx"

#include "battle/GameBattle.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {

class FrameTimes final : public StepClock {
public:
	static constexpr double kBudgetMs = 12.0;     // the core's per-frame budget at depth 8 (R2)
	static constexpr double kOverPeriodMs = 4.0;  // a frame this far past the period is late whatever its cause
	static constexpr unsigned kHitchLines = 120;
	static constexpr std::size_t kSteps = static_cast<std::size_t>(BattleStep::AfterFrame) + 1;

	// The library's rollback diagnostics are turned on for the GGPO calls' times.
	explicit FrameTimes(netplay::LogSink log);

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
	void LogBattle();

private:
	struct Part {
		double ms = 0;
		unsigned count = 0;
	};

	// The diagnostics' GGPO call totals when this frame began.
	struct Ggpo {
		double idle = 0, add = 0, sync = 0, advance = 0, save = 0, load = 0, replay = 0;
	};
	static Ggpo ReadGgpo();

	using Depths = std::array<std::uint32_t, sf4e::diag::RollbackDiagnostics::NUM_BURST_BUCKETS>;
	static Depths ReadDepths();

	netplay::LogSink log_;
	Ggpo ggpoAtStart_;
	Depths depthsAtStart_{};
	std::array<Part, kSteps> parts_{};
	double stepMs_ = 0, pollMs_ = 0;
	unsigned frames_ = 0, hitches_ = 0, outsideHitches_ = 0;
	double worstWorkMs_ = 0;
	std::vector<float> battleMs_; // every frame's battle work, for the percentiles (reserved at Begin)
};

} // namespace sfxt::battle
