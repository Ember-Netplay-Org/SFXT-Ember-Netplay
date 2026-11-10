// The input delay for 2-4 machines (TEST_PLAN §3.5, D20): SFxT's formula over the worst fighter's median round trip,
// 2..4 frames, the room choice, and the SFXT_DELAY override.
#include "net/DelayChoice.hxx"
#include "test_support.hxx"

#include <vector>

using namespace sfxt::net;

namespace {

void FormulaMatchesTheSidecar() {
	// clamp(1 + (median + 16) / 34, 2, 4), as Sidecar.cxx computed it for 1v1.
	CHECK_EQ(AutoDelayForRttMs(0), 2);
	CHECK_EQ(AutoDelayForRttMs(51), 2);  // 1 + 67/34 = 2
	CHECK_EQ(AutoDelayForRttMs(52), 3);  // 1 + 68/34 = 3
	CHECK_EQ(AutoDelayForRttMs(85), 3);
	CHECK_EQ(AutoDelayForRttMs(86), 4);
	CHECK_EQ(AutoDelayForRttMs(500), 4); // the cap; rollback covers the rest
	CHECK_EQ(AutoDelayForRttMs(-5), 2);
	for (int rtt = 0; rtt < 400; ++rtt) {
		const int legacy = std::clamp(1 + (rtt + 16) / 34, 2, 4);
		CHECK_EQ(AutoDelayForRttMs(rtt), legacy);
	}
}

void MedianIsTheUpperOneOfTheNewest() {
	CHECK(!MedianPingMs({}));
	CHECK_EQ(*MedianPingMs({40}), 40);
	CHECK_EQ(*MedianPingMs({10, 30}), 30); // sorted[size / 2]
	CHECK_EQ(*MedianPingMs({90, 10, 50}), 50);
	// Only the newest 16 count: 4 old spikes, then 16 calm pings.
	std::vector<int> pings{900, 900, 900, 900};
	for (int i = 0; i < 16; ++i) pings.push_back(20);
	CHECK_EQ(*MedianPingMs(pings), 20);
}

void TwoMachinesUseTheirLink() {
	DelayInputs in;
	in.pings = {{60, 62, 58}};
	const DelayChoice c = ChooseDelay(in);
	CHECK_EQ(c.frames, 3);
	CHECK(c.source == DelayChoice::Source::Auto);
	CHECK_EQ(c.worstMedianMs.value_or(-1), 60);
}

void FourMachinesUseTheWorstLink() {
	DelayInputs in;
	in.pings = {{20, 22, 21}, {120, 118, 125}, {40, 41, 39}};
	const DelayChoice c = ChooseDelay(in);
	CHECK_EQ(c.worstMedianMs.value_or(-1), 120);
	CHECK_EQ(c.frames, 4);
	in.pings = {{20}, {30}, {10}};
	CHECK_EQ(ChooseDelay(in).frames, 2);
}

void PeersWithoutPingsAreSkipped() {
	DelayInputs in;
	in.pings = {{}, {70}, {}};
	const DelayChoice c = ChooseDelay(in);
	CHECK_EQ(c.worstMedianMs.value_or(-1), 70);
	CHECK_EQ(c.frames, 3);
	in.pings = {{}, {}};
	const DelayChoice none = ChooseDelay(in);
	CHECK_EQ(none.frames, kDelayBeforeAnyPing);
	CHECK(none.source == DelayChoice::Source::NoPing);
	CHECK(!none.worstMedianMs);
	CHECK_EQ(ChooseDelay({}).frames, 2);
}

void RoomChoiceBeatsAuto() {
	DelayInputs in;
	in.roomChoice = 1;
	in.pings = {{200}};
	const DelayChoice c = ChooseDelay(in);
	CHECK_EQ(c.frames, 1);
	CHECK(c.source == DelayChoice::Source::Room);
}

void OverrideBeatsEverything() {
	DelayInputs in;
	in.override = ParseDelayOverride("0");
	in.roomChoice = 3;
	in.pings = {{200}};
	const DelayChoice c = ChooseDelay(in);
	CHECK_EQ(c.frames, 0);
	CHECK(c.source == DelayChoice::Source::Override);
}

void OverrideParsing() {
	CHECK(!ParseDelayOverride(nullptr));
	CHECK(!ParseDelayOverride(""));
	CHECK(!ParseDelayOverride("x"));
	CHECK(!ParseDelayOverride("3x"));
	CHECK(!ParseDelayOverride("-1"));
	CHECK(!ParseDelayOverride(" 3"));
	CHECK(!ParseDelayOverride("9"));
	CHECK_EQ(ParseDelayOverride("0").value_or(-1), 0);
	CHECK_EQ(ParseDelayOverride("4").value_or(-1), 4);
	CHECK_EQ(ParseDelayOverride("8").value_or(-1), kMaxDelayOverride);
}

} // namespace

int main() {
	FormulaMatchesTheSidecar();
	MedianIsTheUpperOneOfTheNewest();
	TwoMachinesUseTheirLink();
	FourMachinesUseTheWorstLink();
	PeersWithoutPingsAreSkipped();
	RoomChoiceBeatsAuto();
	OverrideBeatsEverything();
	OverrideParsing();
	return 0;
}
