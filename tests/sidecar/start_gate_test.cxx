// The online battle's start gate (net/StartGate.hxx, SKEW): the second GGPO frame waits for every remote fighter's
// first input and one one-way trip, so fighters whose FIGHT came at different times step it together. The GGPO side of
// it (a real session, staggered starts, impaired links) is SfxtNetSessionStartSkew*.
#include "net/StartGate.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace sfxt::net;

namespace {

void BeforeTheFirstFrameNothingWaits() {
	StartGate gate;
	CHECK(gate.MayStep(0, false, -1)); // the first frame is never held: it sends the first input
	CHECK(!gate.Stepped());
	CHECK_EQ(gate.Held(), 0);
	gate.OnStepped(100);
	CHECK(gate.Stepped());
	CHECK(!gate.Open());
}

void WaitsForTheFirstInputsAndOneOneWayTrip() {
	StartGate gate;
	gate.OnStepped(1000);
	CHECK(!gate.MayStep(1010, false, 100)); // no remote input yet
	CHECK(!gate.MayStep(1040, true, 100));  // the inputs are in, 40 of the 50 ms one-way trip
	CHECK(gate.MayStep(1050, true, 100));
	CHECK(gate.Open());
	CHECK(gate.Opened() == StartGate::Why::Aligned);
	CHECK_EQ(gate.Held(), 2);
	CHECK_EQ(gate.OpenedAfterMs(), 50u);
	CHECK_EQ(gate.OneWayMsAtOpen(), 50u);
	// Open for the rest of the session, whatever GGPO says.
	CHECK(gate.MayStep(1060, false, 900));
	CHECK_EQ(gate.Held(), 2);
	// Later frames stepped do not move the start.
	gate.OnStepped(5000);
	CHECK_EQ(gate.OpenedAfterMs(), 50u);
}

void NoPingWaitsForTheInputsOnly() {
	StartGate gate;
	gate.OnStepped(0);
	CHECK(!gate.MayStep(5, false, -1));
	CHECK(gate.MayStep(6, true, -1));
	CHECK_EQ(gate.OneWayMsAtOpen(), 0u);
	CHECK_EQ(StartGate::OneWayMs(0), 0u);
	CHECK_EQ(StartGate::OneWayMs(-1), 0u);
	// A round trip past a second is a stall, not a route: the wait is capped.
	CHECK_EQ(StartGate::OneWayMs(5000), static_cast<uint32_t>(StartGate::kMaxPingMs / 2));
}

void TimesOutForAMemberStillLoading() {
	StartGate gate;
	gate.OnStepped(0xFFFFF000u); // the clock wraps during the wait
	CHECK(!gate.MayStep(0xFFFFF000u + StartGate::kTimeoutMs - 1, false, 60));
	CHECK(gate.MayStep(0xFFFFF000u + StartGate::kTimeoutMs, false, 60));
	CHECK(gate.Opened() == StartGate::Why::TimedOut);
	gate.Reset();
	CHECK(!gate.Stepped());
	CHECK(gate.MayStep(0, false, -1));
	CHECK_EQ(gate.Held(), 0);
}

// Two machines on one 60 Hz clock, their FIGHT `lateMs` apart, a one-way trip of `oneWayMs` both ways, polled once an
// update as the sidecar does. Each sends its first input with its first frame; the other has it a one-way trip later.
// Returns the largest frame-count gap from the update both have stepped a frame (the rift the gate leaves).
int TwoMachines(int lateMs, int oneWayMs, bool gated) {
	struct Machine {
		StartGate gate;
		int startMs = 0, frames = 0;
		std::vector<int> steppedAtMs; // when each frame was stepped (its input sent)
	};
	std::array<Machine, 2> m;
	m[1].startMs = lateMs;
	constexpr double kFrameMs = 1000.0 / 60.0;
	int worst = 0;
	for (int update = 0; update < 600; ++update) {
		const int now = static_cast<int>(update * kFrameMs);
		for (int i = 0; i < 2; ++i) {
			Machine& self = m[i];
			const Machine& other = m[1 - i];
			if (now < self.startMs) continue;
			// The other's newest frame whose input is here (sent a one-way trip ago or earlier), -1 none.
			const int othersIn = static_cast<int>(std::count_if(other.steppedAtMs.begin(), other.steppedAtMs.end(), [&](int at) { return at + oneWayMs <= now; })) - 1;
			const bool confirmed = othersIn >= 0;
			if (gated && !self.gate.MayStep(static_cast<uint32_t>(now), confirmed, 2 * oneWayMs)) continue;
			// GGPO's prediction limit: no more than 8 frames past the other's newest input in.
			if (self.frames - (othersIn + 1) >= 8) continue;
			self.steppedAtMs.push_back(now);
			++self.frames;
			self.gate.OnStepped(static_cast<uint32_t>(now));
		}
		if (m[0].frames > 0 && m[1].frames > 0) worst = (std::max)(worst, std::abs(m[0].frames - m[1].frames));
	}
	return worst;
}

void AlignsStaggeredStarts() {
	// The M3 two-PC cell: one machine's FIGHT ~400 ms before the other's, 50 ms one way. Without the gate the early one
	// runs into the prediction limit and stays ahead; with it both step together (one update of polling apart).
	CHECK(TwoMachines(400, 50, false) >= 3);
	for (int late : {0, 20, 50, 120, 400, 2000})
		for (int oneWay : {0, 25, 50, 100, 150})
			if (TwoMachines(late, oneWay, true) > 1) {
				std::fprintf(stderr, "late %d ms, one way %d ms: %d frames apart\n", late, oneWay, TwoMachines(late, oneWay, true));
				CHECK(false);
			}
}

} // namespace

int main() {
	BeforeTheFirstFrameNothingWaits();
	WaitsForTheFirstInputsAndOneOneWayTrip();
	NoPingWaitsForTheInputsOnly();
	TimesOutForAMemberStillLoading();
	AlignsStaggeredStarts();
	return 0;
}
