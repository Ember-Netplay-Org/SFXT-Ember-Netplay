// FramePacer (src/netplay): rung R1 (e) of docs/design/EMBER_ROLLBACK_CORE.md
// section 7, two-way rift pacing on simulated time. Two machines run the
// game's fixed limiter (it waits until one period after its previous exit, the
// period shifted for one frame by the pacer); one starts three frames ahead.
// Both must pace: the one ahead lengthens frames, the one behind shortens
// them, and the rift falls under one frame within 40 simulated seconds and
// stays there. Plus the pacer's own rules: a stall holds the average, a
// session reset fences a shift in flight, shortening stops short of the deadline.

#include "netplay/FramePacer.hxx"

#include "test_support.hxx"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using sfxt::netplay::FramePacer;
using sfxt::netplay::PaceSample;

namespace {

constexpr double kPeriodMs = 1000.0 / 60.0;
constexpr double kWorkMs = 5.0;        // a frame's own work before the limiter waits
constexpr double kReportLagMs = 40.0;  // how old GGPO's view of the other machine's advantage is

PaceSample Measured(double localFramesBehind, double remoteFramesBehind)
{
	PaceSample sample;
	sample.kind = PaceSample::Kind::Measured;
	sample.rift = {localFramesBehind, remoteFramesBehind, 30};
	return sample;
}

// One simulated machine: its limiter's exits and its pacer.
struct Machine {
	FramePacer pacer;
	double lastExitMs = 0;
	std::vector<double> exits; // every frame's end, in order
	int startFrames = 0;

	int FramesAt(double t) const
	{
		return startFrames + static_cast<int>(std::upper_bound(exits.begin(), exits.end(), t) - exits.begin());
	}
	double NextSampleMs() const { return lastExitMs + kWorkMs; }

	// One outer frame: the tick samples, then the limiter waits out the
	// (shifted) period and reports.
	void Frame(const PaceSample& sample)
	{
		pacer.Sample(sample);
		const double period = pacer.LimiterPeriodMs(kPeriodMs, kWorkMs);
		const double frameMs = (std::max)(period, kWorkMs);
		pacer.LimiterDone(kPeriodMs, frameMs);
		lastExitMs += frameMs;
		exits.push_back(lastExitMs);
	}
};

// GGPO's pair as machine `self` reads it at `t`: how far it is behind the
// other now, and how far the other saw itself behind a report ago.
PaceSample Reading(const Machine& self, const Machine& other, double t)
{
	const double behind = other.FramesAt(t) - self.FramesAt(t);
	const double lagged = std::max(0.0, t - kReportLagMs);
	const double otherBehind = self.FramesAt(lagged) - other.FramesAt(lagged);
	return Measured(behind, otherBehind);
}

// R1 (e).
void ARiftOfThreeClosesFromBothSides()
{
	Machine ahead, behind;
	ahead.startFrames = 3;
	double convergedAtMs = -1, worstAfterMs = 0;
	while (std::min(ahead.NextSampleMs(), behind.NextSampleMs()) < 40000.0) {
		const bool aheadNext = ahead.NextSampleMs() <= behind.NextSampleMs();
		Machine& self = aheadNext ? ahead : behind;
		Machine& other = aheadNext ? behind : ahead;
		const double t = self.NextSampleMs();
		self.Frame(Reading(self, other, t));
		const double ema = std::max(std::fabs(ahead.pacer.Controller().riftFramesEma), std::fabs(behind.pacer.Controller().riftFramesEma));
		if (convergedAtMs < 0 && ema < 1.0) convergedAtMs = t;
		if (convergedAtMs >= 0) worstAfterMs = std::max(worstAfterMs, ema);
	}
	const auto& a = ahead.pacer.Controller();
	const auto& b = behind.pacer.Controller();
	const double finalRift = ahead.FramesAt(40000.0) - behind.FramesAt(40000.0);
	std::printf("rift +3: under 1 frame after %.1f s, worst after %.2f, final %.0f frames; ahead slowed %.1f ms sped up %.1f ms, "
		"behind slowed %.1f ms sped up %.1f ms\n", convergedAtMs / 1000.0, worstAfterMs, finalRift, a.msSlowedTotal,
		a.msSpedUpTotal, b.msSlowedTotal, b.msSpedUpTotal);
	CHECK(convergedAtMs >= 0 && convergedAtMs < 40000.0);
	CHECK(worstAfterMs < 1.5);
	CHECK(std::fabs(a.riftFramesEma) < 1.0 && std::fabs(b.riftFramesEma) < 1.0);
	CHECK(std::fabs(finalRift) <= 1.0);
	// Both signs: the machine ahead lengthened its frames, the one behind shortened its own.
	CHECK(a.msSlowedTotal > 0.0);
	CHECK(b.msSpedUpTotal > 0.0);
	CHECK(a.msSlowedTotal > a.msSpedUpTotal);
	CHECK(b.msSpedUpTotal > b.msSlowedTotal);
}

// A stall's readings are stale by several frames: the next 45 are not
// averaged in, and nothing is requested meanwhile.
void AStallHoldsTheAverage()
{
	FramePacer pacer;
	pacer.Sample(Measured(-2, 2));
	const auto samples = pacer.Controller().riftSamples;
	pacer.Sample(PaceSample{PaceSample::Kind::Stalled, {}});
	for (int i = 0; i < pacer.Controller().riftHoldTicks; ++i) pacer.Sample(Measured(-8, 8));
	CHECK_EQ(pacer.Controller().riftSamples, samples);
	CHECK_EQ(pacer.LimiterPeriodMs(kPeriodMs, kWorkMs), kPeriodMs);
	pacer.Sample(Measured(-8, 8));
	CHECK_EQ(pacer.Controller().riftSamples, samples + 1);
}

// A frame the limiter took its shift for before a session reset reports
// nothing into the new session's debt.
void AResetFencesAShiftInFlight()
{
	FramePacer pacer;
	for (int i = 0; i < 30; ++i) pacer.Sample(Measured(-6, 6)); // far ahead: lengthen
	const double shifted = pacer.LimiterPeriodMs(kPeriodMs, kWorkMs);
	CHECK(shifted > kPeriodMs);
	pacer.Reset();
	pacer.LimiterDone(kPeriodMs, shifted);
	pacer.Sample(PaceSample{});
	CHECK_EQ(pacer.Controller().msSlowedTotal, 0.0);
	CHECK_EQ(pacer.Controller().outstandingMs, 0.0);
}

// Shortening never pushes the deadline into time already spent (the engine's
// lateness catch-up would fire): it stops a quarter millisecond short.
void ShorteningStopsShortOfTheDeadline()
{
	FramePacer pacer;
	for (int i = 0; i < 30; ++i) pacer.Sample(Measured(6, -6)); // far behind: shorten
	const double late = 15.0;
	const double shifted = pacer.LimiterPeriodMs(kPeriodMs, late);
	CHECK(shifted < kPeriodMs);
	CHECK(shifted >= late + 0.25 - 1e-9);
	pacer.LimiterDone(kPeriodMs, shifted);
	pacer.Sample(PaceSample{});
	CHECK(pacer.Controller().msSpedUpTotal > 0.0);
	CHECK(pacer.Controller().msSpedUpTotal <= kPeriodMs - late);
}

// Without a frame to measure there is nothing to repay.
void AGatedFrameRequestsNothing()
{
	FramePacer pacer;
	pacer.Sample(PaceSample{});
	CHECK_EQ(pacer.LimiterPeriodMs(kPeriodMs, kWorkMs), kPeriodMs);
	CHECK_EQ(pacer.Controller().riftSamples, 0u);
}

} // namespace

int main()
{
	ARiftOfThreeClosesFromBothSides();
	AStallHoldsTheAverage();
	AResetFencesAShiftInFlight();
	ShorteningStopsShortOfTheDeadline();
	AGatedFrameRequestsNothing();
	std::printf("frame pacer: passed\n");
	return 0;
}
