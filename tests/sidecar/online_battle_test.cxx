// The online battle log (BUILD_PLAN SC3): the I10 lines in the exact form the e2e verdict parses (scripts/e2e/
// Verdict.psm1), and the director tracker on made-up samples: frames, stalls, native rollbacks, round lines and the
// checksum points.
#include <string>
#include <vector>

#include "OnlineBattleLog.hxx"
#include "test_support.hxx"

using namespace sfxt::online;

namespace {

bool Has(const std::vector<std::string>& lines, const std::string& line) {
	for (const auto& l : lines)
		if (l == line) return true;
	return false;
}

DirectorSample Fighting(uint32_t key, uint32_t frame) {
	DirectorSample d;
	d.online = 1;
	d.slots = 2;
	d.humans = 3;
	d.local = 1;
	d.remote = 2;
	d.key = key;
	d.frame = frame;
	d.confirmed = frame + 1; // every input of the frame is in
	d.mode = 2;
	d.fighting = 1;
	return d;
}

void Lines() {
	DirectorSample d = Fighting(0, 0);
	CHECK_EQ(DirectorSlotsLine(d), std::string("e2e: director slots 2 types 0,1,-1,-1 local 0x1 online 1 spectator 0"));
	d.slots = 4;
	d.local = 0xD; // slot 0 human, 2 and 3 computers
	CHECK_EQ(DirectorSlotsLine(d), std::string("e2e: director slots 4 types 0,1,2,2 local 0x1 online 1 spectator 0"));

	const Roles roles = BattleRoles({{1, true}, {0, true}, {2, false}}, 1, false);
	CHECK_EQ(roles.members, 2);
	CHECK_EQ(BattleStartLine(3, roles, 2, "native"),
	         std::string("e2e: battle 3 start: members 2 machines 0,1 spectators - delay 2 netcode native"));
	const Roles watching = BattleRoles({{0, true}, {1, true}, {2, true}}, 2, true);
	CHECK_EQ(BattleStartLine(1, watching, 1, "native"),
	         std::string("e2e: battle 1 start: members 3 machines 0,1 spectators 2 delay 1 netcode native"));
	const Roles seatless = BattleRoles({}, -1, false);
	CHECK_EQ(BattleStartLine(1, seatless, 1, "native"),
	         std::string("e2e: battle 1 start: members 0 machines - spectators - delay 1 netcode native"));

	CHECK_EQ(BattleOverLine(1, 3600, 2, 1), std::string("e2e: battle 1 over: frames 3600 rounds 2-1 winner 0"));
	CHECK_EQ(BattleOverLine(1, 10, 0, 2), std::string("e2e: battle 1 over: frames 10 rounds 0-2 winner 1"));
	CHECK_EQ(BattleOverLine(1, 10, 1, 1), std::string("e2e: battle 1 over: frames 10 rounds 1-1 winner -1"));

	BattleCounters c;
	c.rollbacks = 4;
	c.deepest = 3;
	c.replayed = 7;
	c.held = 2;
	c.finals = 30;
	c.slowestMs = 18.25;
	CHECK_EQ(BattleSummaryLine(2, c), std::string("e2e: battle 2 summary {\"rollbacks\":4,\"deepest\":3,\"replayed\":7,\"held\":2,"
	                                              "\"refused\":0,\"finals\":30,\"desync\":-1,\"slowest_ms\":18.2,\"ch3_inputs\":-1}"));
	GgpoTotals g;
	g.rollbacks = 12;
	g.deepest = 5;
	g.replayed = 40;
	g.held = 3;
	g.refused = 1;
	g.finals = 64;
	CHECK_EQ(GgpoSummaryLine(4, g, 9.0), std::string("e2e: battle 4 summary {\"rollbacks\":12,\"deepest\":5,\"replayed\":40,\"held\":3,"
	                                                 "\"refused\":1,\"finals\":64,\"desync\":-1,\"slowest_ms\":9.0,\"ch3_inputs\":-1}"));
	g.desync = 310;
	CHECK(GgpoSummaryLine(4, g, 9.0).find("\"desync\":310,") != std::string::npos);
	CHECK_EQ(BattleStartLine(4, roles, 3, "ggpo"),
	         std::string("e2e: battle 4 start: members 2 machines 0,1 spectators - delay 3 netcode ggpo"));
	CHECK_EQ(NativeChecksumLine(1, 120, 0xBEEF), std::string("net: native round 1 frame 120 checksum 0000beef"));
}

void Tracker() {
	BattleTracker t;
	std::vector<std::string> out;
	// Frames 0..20 of round 0, then a stall on frame 20, then the game rewinds 20 -> 17 and replays.
	for (uint32_t f = 0; f < 20; ++f) t.Step(Fighting(0, f), Fighting(0, f + 1), 1.0, out);
	CHECK_EQ(t.Counters().frames, 20);
	CHECK(t.ChecksumDue(Fighting(0, 20)));
	CHECK_EQ(t.Checksum(Fighting(0, 20), 0x1234), std::string("net: native round 0 frame 20 checksum 00001234"));
	CHECK(!t.ChecksumDue(Fighting(0, 20)));
	CHECK(!t.ChecksumDue(Fighting(0, 21)));
	t.Step(Fighting(0, 20), Fighting(0, 20), 5.0, out);
	CHECK_EQ(t.Counters().held, 1);
	t.Step(Fighting(0, 20), Fighting(0, 17), 2.0, out);
	CHECK_EQ(t.Counters().rollbacks, 1);
	CHECK_EQ(t.Counters().deepest, 3);
	CHECK_EQ(t.Counters().frames, 20);
	// A request raised and seen after the update counts once, with its frame count.
	DirectorSample raised = Fighting(0, 18);
	raised.rollbackRequest = 1;
	raised.rollbackCount = 5;
	t.Step(Fighting(0, 17), raised, 1.0, out);
	CHECK_EQ(t.Counters().rollbacks, 2);
	CHECK_EQ(t.Counters().deepest, 5);
	CHECK_EQ(t.Counters().replayed, 8);
	CHECK(Has(out, "input: round 0 rollback request 0 -> 1 at frame 18"));
	DirectorSample served = Fighting(0, 19);
	t.Step(raised, served, 1.0, out);
	CHECK_EQ(t.Counters().rollbacks, 2); // still raised before the update: no new edge
	CHECK_EQ(t.Counters().frames, 21);
	CHECK(Has(out, "input: round 0 rollback request 1 -> 0 at frame 19"));
	// Fight ends, the round resets: one line per transition, once per round, then the round's line.
	DirectorSample finish = Fighting(0, 20);
	finish.fighting = 0;
	finish.mode = 1;
	t.Step(served, finish, 1.0, out);
	t.Step(finish, finish, 1.0, out); // out of Fight a frame that does not move is no stall
	CHECK_EQ(t.Counters().held, 1);
	CHECK(Has(out, "input: round 0 mode 2 -> 1 at frame 20"));
	CHECK(Has(out, "input: round 0 fight 1 -> 0 at frame 20"));
	DirectorSample next = finish;
	next.key = 1;
	next.frame = 0;
	t.Step(finish, next, 1.0, out);
	CHECK(Has(out, "input: round 0 over: frames 23 held 1 rollbacks 2 deepest 5 back jumps 1"));
	t.Step(next, Fighting(1, 1), 1.0, out);
	t.Step(Fighting(1, 1), Fighting(1, 1), 1.0, out);
	size_t modeLines = 0;
	for (const auto& l : out) modeLines += l.find("input: round 1 mode") == 0;
	CHECK_EQ(modeLines, static_cast<size_t>(1));
	t.Finish(out);
	CHECK_EQ(out.back(), std::string("input: round 1 over: frames 1 held 1 rollbacks 0 deepest 0 back jumps 0"));
	CHECK_EQ(t.Counters().slowestMs, 5.0);
	CHECK(!t.ChecksumDue(Fighting(1, 0)));
	t.Checksum(Fighting(1, 30), 1);
	CHECK(t.ChecksumDue(Fighting(1, 20))); // a frame visited again after a later one was summed
}

// Mode 2 predicts past D+0x60: a frame at or past the confirmed frame gets no sum; mode 1 waits for its inputs, so
// D+0x60 does not gate it.
void PredictedFrames() {
	BattleTracker t;
	DirectorSample predicted = Fighting(0, 40);
	predicted.confirmed = 38;
	CHECK(!t.ChecksumDue(predicted));
	predicted.confirmed = 40;
	CHECK(!t.ChecksumDue(predicted));
	predicted.confirmed = 41;
	CHECK(t.ChecksumDue(predicted));
	DirectorSample lockstep = Fighting(0, 40);
	lockstep.mode = 1;
	lockstep.confirmed = 0;
	CHECK(t.ChecksumDue(lockstep));
}

// A fighter memento's component table: spans run to the next present component, the last to the memento's end, and a
// missing or misplaced entry gives none.
void ComponentSpans() {
	const uint32_t base = 0x1000, size = 0x28E0;
	uint32_t table[6] = {base + 0x1C10, base + 0x21C0, base + 0x25B0, base + 0x2610, base + 0x2640, base + 0x28D0};
	uint32_t b = 0, e = 0;
	CHECK(ComponentSpan(table, 6, 1, base, size, b, e));
	CHECK_EQ(b, 0x21C0u);
	CHECK_EQ(e, 0x25B0u);
	CHECK(ComponentSpan(table, 6, 5, base, size, b, e));
	CHECK_EQ(e, size);
	table[2] = 0; // the fighter lacks component 2: component 1 runs to component 3
	CHECK(ComponentSpan(table, 6, 1, base, size, b, e));
	CHECK_EQ(e, 0x2610u);
	CHECK(!ComponentSpan(table, 6, 2, base, size, b, e));
	CHECK(!ComponentSpan(table, 6, 6, base, size, b, e));
	CHECK(!ComponentSpan(table, 6, -1, base, size, b, e));
	table[3] = base + 0x2000; // out of order
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
	table[3] = base + 0x2610;
	table[1] = base + size + 4; // past the memento
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
	table[1] = base - 4; // before it
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
}

} // namespace

int main() {
	Lines();
	Tracker();
	PredictedFrames();
	ComponentSpans();
	std::puts("Online battle log passed");
	return 0;
}
