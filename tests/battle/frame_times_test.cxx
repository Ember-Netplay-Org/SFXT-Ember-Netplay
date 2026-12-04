// FrameTimes (src/battle/FrameTimes.hxx): a frame within the budget logs nothing; a frame whose battle work passes the
// budget, or whose whole work passes the period, logs one hitch line naming its parts and how many updates, saves and
// loads it ran; the parts start over each frame; the lines stop at kHitchLines while the battle's end line counts all.

#include <string>
#include <vector>

#include "battle/FrameTimes.hxx"
#include "test_support.hxx"

using sfxt::battle::BattleStep;
using sfxt::battle::FrameTimes;

namespace {

bool Has(const std::string& line, const char* part) {
	return line.find(part) != std::string::npos;
}

} // namespace

int main() {
	std::vector<std::string> lines;
	FrameTimes times([&](std::string_view line) { lines.emplace_back(line); });
	times.Begin();

	// Within the budget: nothing.
	times.Timed(BattleStep::Update, 3.0);
	times.Stepped(4.0);
	times.FrameWorked(10, 16.7, 15.0);
	CHECK(lines.empty());

	// A rollback of two frames that costs 20 ms in the step: a hitch line with its parts.
	times.Timed(BattleStep::Hold, 0.2);
	times.Timed(BattleStep::RestoreMementos, 1.5);
	for (int i = 0; i < 3; ++i) times.Timed(BattleStep::Update, 5.0);
	for (int i = 0; i < 3; ++i) times.Timed(BattleStep::Mementos, 0.5);
	times.Timed(BattleStep::Hash, 0.3);
	times.Stepped(20.0);
	times.Polled(0.5);
	times.FrameWorked(11, 16.7, 24.0);
	CHECK_EQ(lines.size(), std::size_t{1});
	CHECK(Has(lines[0], "hitch: frame 11: work 24.0 ms (step 20.0, poll 0.5, outside the battle 3.5)"));
	CHECK(Has(lines[0], "update 3x 15.0"));
	CHECK(Has(lines[0], "save 3x 1.5"));
	CHECK(Has(lines[0], "load 1x 1.7"));
	CHECK(Has(lines[0], "hash 1x 0.3"));
	CHECK(Has(lines[0], "restore mementos 1.5"));
	CHECK(Has(lines[0], "; ggpo: idle 0.0, add 0.0, sync 0.0, advance 0.0 (save 0.0, load 0.0, replay 0.0)"));

	// A late frame whose battle work is small: a hitch outside the battle; the earlier frame's parts are gone.
	times.Stepped(2.0);
	times.FrameWorked(12, 16.7, 40.0);
	CHECK_EQ(lines.size(), std::size_t{2});
	CHECK(Has(lines[1], "outside the battle 38.0"));
	CHECK(Has(lines[1], "update 0x 0.0"));

	// The lines stop at the limit; the end line counts every hitch.
	for (unsigned i = 0; i < FrameTimes::kHitchLines + 5; ++i) {
		times.Stepped(13.0);
		times.FrameWorked(100 + static_cast<int>(i), 16.7, 13.0);
	}
	CHECK_EQ(lines.size(), std::size_t{FrameTimes::kHitchLines});
	times.LogBattle();
	CHECK(Has(lines.back(), "times: battle: 128 frames, 127 hitches (1 outside the battle's work), battle work p50 13.0, p99 13.0, "
	                        "max 20.5 ms; worst work 40.0 ms"));
	std::printf("frame_times_test: ok\n");
	return 0;
}
