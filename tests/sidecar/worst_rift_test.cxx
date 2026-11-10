// Pacing on the worst of N remote rifts (TEST_PLAN §3.5 SfxtPacingWorstRift): with 3 remote handles the pacer follows
// the one this machine is furthest ahead of, and it is reset when a member leaves. The pacer is Ember's
// PacingController in the sidecar's continuous configuration (Sidecar.cxx OpenSession).
#include "net/WorstRift.hxx"
#include "test_support.hxx"

#include <common/sf4e__PacingController.hxx>

#include <cmath>
#include <vector>

using namespace sfxt::net;

namespace {

sf4e::pacing::PacingController SidecarPacer() {
	sf4e::pacing::PacingController pacer;
	pacer.InitDefaults();
	pacer.continuous = true;
	pacer.riftGain = 2.0 / 120.0;
	return pacer;
}

bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }

void RiftIsThePacersMeasure() {
	CHECK(Near(RiftFrames({0, 1.0, 5.0}), 2.0));  // the peer is 4 frames more behind than we are: we are 2 ahead
	CHECK(Near(RiftFrames({0, 6.0, 2.0}), -2.0)); // we are 2 behind
}

void PicksTheLargestRift() {
	CHECK(!WorstRift({}));
	const std::vector<RiftSample> samples{{1, 0.0, 2.0}, {2, 0.0, 6.0}, {3, 1.0, 1.0}};
	CHECK_EQ(WorstRift(samples)->handle, 2);
	// All of them ahead of us: the least catch-up wins, so we run ahead of no one.
	const std::vector<RiftSample> behind{{1, 6.0, 0.0}, {2, 2.0, 0.0}, {3, 4.0, 0.0}};
	CHECK_EQ(WorstRift(behind)->handle, 2);
	// A tie keeps the first.
	const std::vector<RiftSample> tie{{5, 0.0, 2.0}, {6, 0.0, 2.0}};
	CHECK_EQ(WorstRift(tie)->handle, 5);
}

void PacerFollowsTheMostBehindOfThree() {
	// Handles 1-3: we are 0.5, 3 and 1 frames ahead. Fed the worst each tick, the pacer's average settles on 3 frames
	// and it slows this machine down (positive shift); fed the mild peer alone it would sit in the dead zone.
	sf4e::pacing::PacingController worst = SidecarPacer(), mild = SidecarPacer();
	WorstRiftTracker tracker;
	const std::vector<int> live{1, 2, 3};
	const std::vector<RiftSample> samples{{1, 0.0, 1.0}, {2, 0.0, 6.0}, {3, 0.0, 2.0}};
	for (int tick = 0; tick < 120; ++tick) {
		const WorstRiftTracker::Step step = tracker.Update(live, samples);
		CHECK(!step.resetPacer);
		CHECK(step.worst && step.worst->handle == 2);
		worst.OnRiftSample(step.worst->localFramesBehind, step.worst->remoteFramesBehind);
		mild.OnRiftSample(samples[0].localFramesBehind, samples[0].remoteFramesBehind);
	}
	CHECK(Near(worst.riftFramesEma, 3.0));
	CHECK(worst.NextShiftMs() > 0.0);
	CHECK(Near(mild.NextShiftMs(), 0.0));
}

void ResetsWhenAMemberLeaves() {
	sf4e::pacing::PacingController pacer = SidecarPacer();
	WorstRiftTracker tracker;
	std::vector<RiftSample> samples{{1, 0.0, 1.0}, {2, 0.0, 6.0}, {3, 0.0, 2.0}};
	for (int tick = 0; tick < 60; ++tick) {
		const auto step = tracker.Update({1, 2, 3}, samples);
		pacer.OnRiftSample(step.worst->localFramesBehind, step.worst->remoteFramesBehind);
	}
	CHECK(pacer.hasRift && pacer.riftFramesEma > 2.0);
	// Handle 2 (the worst) leaves: one reset, then the pacer follows handle 3.
	samples.erase(samples.begin() + 1);
	auto step = tracker.Update({3, 1}, samples);
	CHECK(step.resetPacer);
	if (step.resetPacer) pacer.Reset();
	CHECK(!pacer.hasRift);
	CHECK_EQ(step.worst->handle, 3);
	pacer.OnRiftSample(step.worst->localFramesBehind, step.worst->remoteFramesBehind);
	CHECK(Near(pacer.riftFramesEma, 1.0));
	step = tracker.Update({1, 3}, samples); // the same set in another order is no change
	CHECK(!step.resetPacer);
}

void FailedStatsAreNotALeave() {
	WorstRiftTracker tracker;
	tracker.Update({1, 2}, {{1, 0.0, 1.0}, {2, 0.0, 2.0}});
	// Handle 2's stats failed this tick, but it is still live.
	auto step = tracker.Update({1, 2}, {{1, 0.0, 1.0}});
	CHECK(!step.resetPacer);
	CHECK_EQ(step.worst->handle, 1);
	// No stats at all: no sample.
	step = tracker.Update({1, 2}, {});
	CHECK(!step.worst);
	// Samples for handles that are not live (a spectator, a gone member) are ignored.
	step = tracker.Update({1, 2}, {{1, 0.0, 1.0}, {7, 0.0, 9.0}});
	CHECK_EQ(step.worst->handle, 1);
}

void NewSessionIsNotAChange() {
	WorstRiftTracker tracker;
	CHECK(!tracker.Update({1, 2, 3}, {}).resetPacer); // the first update
	tracker.Reset();
	CHECK(!tracker.Update({1}, {}).resetPacer);
}

} // namespace

int main() {
	RiftIsThePacersMeasure();
	PicksTheLargestRift();
	PacerFollowsTheMostBehindOfThree();
	ResetsWhenAMemberLeaves();
	FailedStatsAreNotALeave();
	NewSessionIsNotAChange();
	return 0;
}
