// The end of a GGPO online battle (BattleTeardown, I8 `bdone`): the result is decided at the first final frame that
// counts the match, every member stops stepping GGPO at that frame plus the final lag whatever it predicted before,
// and the session closes only once every other member has passed the result (or is gone, or, for a member GGPO no
// longer hears or never linked, the grace is over).
// BattleNet carries the lines between several machines over an in-memory bus, as EmberNet does.
#include "net/BattleNet.hxx"
#include "net/BattleTeardown.hxx"
#include "test_support.hxx"

#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace sfxt::net;
using Phase = BattleTeardown::Phase;
using CloseWhy = BattleTeardown::CloseWhy;

namespace {

const SumKey kKey{2, 7};

// Frames 0..last saved live (the count goes from `base` to base + 1 at `counted`), stepping at each frame first.
// Returns the stop, if any, and the frame it came at.
std::optional<BattleTeardown::Stop> PlayTo(BattleTeardown& t, uint32_t last, uint32_t counted, uint32_t base = 3, uint32_t from = 0) {
	for (uint32_t now = from; now <= last; ++now) {
		if (now > 0)
			if (auto stop = t.Step(now, 1000 + now)) return stop;
		t.Record(now, now >= counted ? base + 1 : base);
	}
	return std::nullopt;
}

void StopsAtTheFinalLagAfterTheCount() {
	BattleTeardown t;
	CHECK(t.State() == Phase::Off);
	t.Record(0, 3); // nothing before Begin
	CHECK(!t.Step(100, 0));
	t.Begin(kKey, 0, {0, 5});
	CHECK(t.State() == Phase::Stepping);
	CHECK_EQ(t.Members().size(), size_t{1}); // self is not waited for
	CHECK_EQ(t.Members()[0].seat, 5);
	const std::optional<BattleTeardown::Stop> stop = PlayTo(t, 400, 300);
	CHECK(stop.has_value());
	CHECK_EQ(stop->decided, 300u);
	CHECK_EQ(stop->frame, 300u + kFinalLag);
	CHECK(t.Finished());
	CHECK(t.DoneLine() == (BattleDoneLine{kKey, 312}));
	CHECK_EQ(FormatLine(t.DoneLine()), std::string("bdone 2.7 312"));
	CHECK(!t.Step(313, 0)); // once
	CHECK(!t.Step(400, 0));
}

void NoCountNoStop() {
	BattleTeardown t;
	t.Begin(kKey, 0, {1});
	CHECK(!PlayTo(t, 2000, 100000)); // the match is never counted (a battle left before its result)
	CHECK(t.State() == Phase::Stepping);
	BattleTeardown none;
	none.Begin(kKey, 0, {1});
	for (uint32_t now = 1; now < 500; ++now) CHECK(!none.Step(now, 0)); // nothing recorded (no team counters)
	CHECK(!none.PollClose(0)); // and no close: the session lives until its System is gone
}

// A count predicted early (a KO on a mispredicted input) is rolled back: the resim saves those frames again without
// it, and the stop comes from the count the confirmed frames have.
void PredictedCountRolledBackIsNotTheResult() {
	BattleTeardown a, b;
	a.Begin(kKey, 0, {1});
	b.Begin(kKey, 1, {0});
	// a predicts the KO at 200 and saves 200..205 counted, then rolls back to 198 and resaves them uncounted.
	CHECK(!PlayTo(a, 205, 200));
	for (uint32_t f = 198; f <= 205; ++f) a.Record(f, 3);
	// Both then play on with the real count at 260.
	const auto sa = PlayTo(a, 400, 260, 3, 206);
	const auto sb = PlayTo(b, 400, 260);
	CHECK(sa && sb);
	CHECK_EQ(sa->decided, 260u);
	CHECK_EQ(sb->decided, 260u);
	CHECK_EQ(sa->frame, sb->frame); // the same stop frame on every member
}

// A predicted count in a frame that a rollback no longer reaches is not taken back: final frames are not recorded.
void FinalFramesAreNotRewritten() {
	BattleTeardown t;
	t.Begin(kKey, 0, {1});
	CHECK(!PlayTo(t, 100, 100000));
	t.Record(50, 9); // a late re-save of a final frame: ignored
	CHECK(!t.Step(101, 0));
	CHECK(!PlayTo(t, 300, 100000, 3, 101));
}

// A step that comes late (several frames at once) still stops, at the frame it is at.
void ALateStepStopsWhereItIs() {
	BattleTeardown t;
	t.Begin(kKey, 0, {1});
	for (uint32_t f = 0; f < 200; ++f) t.Record(f, f >= 100 ? 1 : 0);
	const auto stop = t.Step(199, 0);
	CHECK(stop.has_value());
	CHECK_EQ(stop->decided, 100u);
	CHECK_EQ(stop->frame, 199u);
}

void ClosesWhenEveryOtherMemberIsDone() {
	BattleTeardown t;
	t.Begin(kKey, 0, {0, 3, 4}); // two machines and a spectator (4)
	CHECK(!t.PollClose(0));       // not before its own stop
	t.OnPeerDone(3, {kKey, 312}); // a member ahead of this one
	CHECK(PlayTo(t, 400, 300));
	CHECK(!t.PollClose(2000));
	CHECK(t.Waiting() == std::vector<int>{4});
	t.OnPeerDone(4, {{2, 6}, 312}); // the previous battle's: ignored
	t.OnPeerDone(1, {kKey, 312});   // not a member of the plan
	CHECK(!t.PollClose(2001));
	t.OnPeerDone(4, {kKey, 312});
	const std::optional<CloseWhy> why = t.PollClose(2002);
	CHECK(why && *why == CloseWhy::AllDone);
	CHECK(t.State() == Phase::Closed);
	CHECK(t.Finished());
	CHECK(!t.PollClose(2003)); // once
	CHECK_EQ(t.Members()[0].doneFrame, 312u);
}

void AGoneMemberIsNotWaitedFor() {
	BattleTeardown t;
	t.Begin(kKey, 1, {0, 1});
	CHECK(PlayTo(t, 400, 300));
	CHECK(!t.PollClose(5000));
	t.OnPeerGone(0); // GGPO lost it after the stop, or it left the room
	CHECK(t.PollClose(5001) == std::optional<CloseWhy>(CloseWhy::AllDone));
}

void GraceEndsTheWaitForASilentMember() {
	BattleTeardown t;
	t.Begin(kKey, 0, {1});
	// The stop at frame 312, at clock 1000 + 312 (PlayTo), near the clock's wrap is the same.
	const uint32_t start = 0xFFFFFF00u;
	for (uint32_t now = 0; now <= 320; ++now) {
		if (now > 0)
			if (t.Step(now, start + now)) break;
		t.Record(now, now >= 300 ? 1 : 0);
	}
	CHECK(t.State() == Phase::Finished);
	const uint32_t stoppedAt = start + 312;
	CHECK(!t.PollClose(stoppedAt + BattleTeardown::kGraceMs - 1));
	CHECK(t.PollClose(stoppedAt + BattleTeardown::kGraceMs) == std::optional<CloseWhy>(CloseWhy::Grace));
}

// Stopped at clock 1000 + 312 (PlayTo) with the result at 300, members as given, the ones listed linked.
BattleTeardown StoppedWith(std::vector<int> members, std::vector<int> linked) {
	BattleTeardown t;
	t.Begin(kKey, 0, members);
	for (int seat : linked) t.Link(seat);
	CHECK(PlayTo(t, 400, 300));
	return t;
}
constexpr uint32_t kStoppedAt = 1000 + 312;

// TEARDOWN2 (M3 two-PC cell 150-30-3): the host closed on the grace while the guest, which GGPO still heard, was behind
// it. A linked member GGPO hears is waited for past the grace, until it is done.
void ALinkedMemberStillHeardIsWaitedFor() {
	BattleTeardown t = StoppedWith({0, 1}, {1});
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kGraceMs));
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kGraceMs + 15000));
	CHECK_EQ(t.MembersText(), std::string("1 waiting"));
	t.OnPeerDone(1, {kKey, 312});
	CHECK(t.PollClose(kStoppedAt + 30000) == std::optional<CloseWhy>(CloseWhy::AllDone));
}

// A linked member that went quiet (GGPO's connection interrupted) gets the grace from then; heard again, it is waited
// for again. GGPO's disconnect (gone) normally comes first.
void ALinkedMemberQuietForTheGraceIsLetGo() {
	BattleTeardown t = StoppedWith({0, 1}, {1});
	const uint32_t quietAt = kStoppedAt + 20000;
	t.OnPeerQuiet(1, quietAt);
	CHECK_EQ(t.MembersText(), std::string("1 quiet"));
	CHECK(!t.PollClose(quietAt + BattleTeardown::kGraceMs - 1));
	t.OnPeerHeard(1); // resumed
	CHECK(!t.PollClose(quietAt + BattleTeardown::kGraceMs + 1));
	t.OnPeerQuiet(1, quietAt + 12000);
	t.OnPeerQuiet(1, quietAt + 13000); // the first silence counts
	CHECK(!t.PollClose(quietAt + 12000 + BattleTeardown::kGraceMs - 1));
	CHECK(t.PollClose(quietAt + 12000 + BattleTeardown::kGraceMs) == std::optional<CloseWhy>(CloseWhy::Grace));
}

// Quiet since before the stop: the grace still counts from the stop, never from earlier.
void QuietBeforeTheStopCountsFromTheStop() {
	BattleTeardown t;
	t.Begin(kKey, 0, {0, 1});
	t.Link(1);
	t.OnPeerQuiet(1, 500);
	CHECK(PlayTo(t, 400, 300));
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kGraceMs - 1));
	CHECK(t.PollClose(kStoppedAt + BattleTeardown::kGraceMs) == std::optional<CloseWhy>(CloseWhy::Grace));
}

// Quiet is only for a linked member (its silence is GGPO's to judge); one GGPO does not link this machine to keeps the
// grace from the stop. With one linked member heard, nothing closes.
void UnlinkedMembersKeepTheGraceFromTheStop() {
	BattleTeardown t = StoppedWith({0, 1, 4}, {1});
	t.OnPeerQuiet(4, kStoppedAt); // not linked: ignored
	CHECK_EQ(t.MembersText(), std::string("1 waiting, 4 waiting"));
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kGraceMs)); // 1 is heard
	t.OnPeerDone(1, {kKey, 312});
	CHECK(t.PollClose(kStoppedAt + BattleTeardown::kGraceMs) == std::optional<CloseWhy>(CloseWhy::Grace)); // 4 never heard
}

// TEARDOWN2 review (F-TD2-1): a spectator does not link its host (GGPO's spectator backend never says the host went
// quiet, so a linked host would hold the wait to kMaxWaitMs). Unlinked, the host closes on the grace from the stop.
void AnUnlinkedMemberClosesOnTheGraceFromTheStop() {
	BattleTeardown t = StoppedWith({0, 2}, {});
	t.OnPeerQuiet(2, kStoppedAt + 1000); // not linked: ignored
	t.OnPeerHeard(2);
	CHECK_EQ(t.MembersText(), std::string("2 waiting"));
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kGraceMs - 1));
	CHECK(t.PollClose(kStoppedAt + BattleTeardown::kGraceMs) == std::optional<CloseWhy>(CloseWhy::Grace));
}

// A member heard but never done is bounded too.
void TheLongestWaitIsBounded() {
	BattleTeardown t = StoppedWith({0, 1}, {1});
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kMaxWaitMs - 1));
	CHECK(t.PollClose(kStoppedAt + BattleTeardown::kMaxWaitMs) == std::optional<CloseWhy>(CloseWhy::Limit));
	CHECK(t.State() == Phase::Closed);
	CHECK(!t.PollClose(kStoppedAt + BattleTeardown::kMaxWaitMs + 1));
}

// A member behind another that stopped: AnyPeerDone (the sidecar logs a battle that ends before its own stop then).
void AnyPeerDoneOnceAnotherStopped() {
	BattleTeardown t;
	t.Begin(kKey, 0, {0, 1, 2});
	CHECK(!t.AnyPeerDone());
	t.OnPeerDone(2, {{2, 6}, 312}); // another battle's
	CHECK(!t.AnyPeerDone());
	t.OnPeerDone(2, {kKey, 312});
	CHECK(t.AnyPeerDone());
	t.End();
	CHECK(!t.AnyPeerDone());
}
// The members as the sidecar's teardown lines name them: seat@frame, seat gone, seat waiting, in plan order.
void MembersTextNamesEachMember() {
	BattleTeardown t;
	CHECK_EQ(t.MembersText(), std::string("none")); // no battle
	t.Begin(kKey, 0, {0});
	CHECK_EQ(t.MembersText(), std::string("none")); // only self
	t.Begin(kKey, 0, {3, 0, 1, 4});
	CHECK_EQ(t.MembersText(), std::string("3 waiting, 1 waiting, 4 waiting"));
	t.OnPeerDone(1, {kKey, 312});
	t.OnPeerGone(4);
	CHECK_EQ(t.MembersText(), std::string("3 waiting, 1@312, 4 gone"));
	t.OnPeerGone(1); // said bdone, then GGPO lost it: done is what counts
	t.OnPeerDone(3, {kKey, 0});
	CHECK_EQ(t.MembersText(), std::string("3@0, 1@312, 4 gone"));
	t.End();
	CHECK_EQ(t.MembersText(), std::string("none"));
}

void EndForgetsTheBattle() {
	BattleTeardown t;
	t.Begin(kKey, 0, {1});
	CHECK(PlayTo(t, 400, 300));
	t.End();
	CHECK(t.State() == Phase::Off);
	CHECK(!t.Finished());
	CHECK(!t.PollClose(0));
	t.OnPeerDone(1, {kKey, 312}); // after End: nothing
	CHECK(t.Members().empty());
}

// Two machines and a spectator over BattleNet: the plan starts the teardown on the key with the other members, bdone
// lines reach it, and a member that leaves the room counts as gone.
struct Bus {
	std::vector<int> seats;
	std::vector<BattleNet> nets;
	std::vector<std::deque<std::pair<int, std::string>>> inboxes;

	explicit Bus(std::vector<int> s) : seats(std::move(s)), nets(seats.size()), inboxes(seats.size()) {}
	void Send(size_t from, const std::string& line) {
		for (size_t to = 0; to < seats.size(); ++to)
			if (to != from) inboxes[to].emplace_back(seats[from], line);
	}
	void Deliver() {
		for (size_t i = 0; i < seats.size(); ++i)
			for (; !inboxes[i].empty(); inboxes[i].pop_front()) CHECK(nets[i].OnLine(inboxes[i].front().first, inboxes[i].front().second));
	}
	std::vector<NetMember> All() const {
		std::vector<NetMember> members;
		for (int seat : seats) members.push_back({seat, 1, true, 40});
		return members;
	}
};

void BattleNetCarriesTheDoneLines() {
	Bus bus({0, 2, 4});
	const uint32_t masks[] = {0x2, 0x1, 0};
	for (size_t i = 0; i < 3; ++i) bus.nets[i].OnMembers(0, bus.All());
	for (size_t i = 0; i < 3; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 5 + static_cast<uint32_t>(i), masks[i], 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 3; ++i) {
		CHECK(bus.nets[i].Poll(0).state == PlanState::Ready);
		const BattleTeardown& t = bus.nets[i].Teardown();
		CHECK(t.State() == Phase::Stepping);
		CHECK(t.Key() == (SumKey{2, 6})); // the GGPO host's (seat 2's) counter
		CHECK_EQ(t.Members().size(), size_t{2});
		for (const BattleTeardown::Member& m : t.Members()) CHECK(m.seat != bus.seats[i]);
	}
	// Every member reaches its stop (the spectator from the frames it plays); each says bdone.
	for (size_t i = 0; i < 3; ++i) {
		const auto stop = PlayTo(bus.nets[i].Teardown(), 500, 400);
		CHECK(stop && stop->frame == 412);
		bus.Send(i, FormatLine(bus.nets[i].Teardown().DoneLine()));
		// Until the others' lines come, each waits (stopped at clock 1000 + 412, PlayTo).
		CHECK(!bus.nets[i].Teardown().PollClose(1500));
	}
	bus.Deliver();
	for (size_t i = 0; i < 3; ++i) CHECK(bus.nets[i].Teardown().PollClose(0) == std::optional<CloseWhy>(CloseWhy::AllDone));
	// The next battle starts the teardown over.
	bus.Send(0, bus.nets[0].End());
	CHECK(bus.nets[0].Teardown().State() == Phase::Off);
}

void AMemberThatLeavesTheRoomIsGone() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	bus.Send(0, bus.nets[0].Begin(0, 0, 1, 0x1, 0x3));
	bus.Send(1, bus.nets[1].Begin(0, 1, 1, 0x2, 0x3));
	bus.Deliver();
	CHECK(bus.nets[0].Poll(0).state == PlanState::Ready);
	CHECK(PlayTo(bus.nets[0].Teardown(), 400, 300));
	CHECK(!bus.nets[0].Teardown().PollClose(1500)); // stopped at clock 1000 + 312 (PlayTo)
	bus.nets[0].OnMembers(100, {{0, 1, true, 40}}); // seat 1 is gone from the room
	CHECK(bus.nets[0].Teardown().PollClose(1501) == std::optional<CloseWhy>(CloseWhy::AllDone));
}

// TEARDOWN2 review (F-TD2-4): a peer's bend for this battle (its System is gone) makes it gone from the teardown; a bend
// for another battle number (an older one) changes nothing.
void ABendForThisBattleIsGone() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	bus.Send(0, bus.nets[0].Begin(0, 0, 3, 0x1, 0x3));
	bus.Send(1, bus.nets[1].Begin(0, 1, 9, 0x2, 0x3)); // seat 1's own counter: 9
	bus.Deliver();
	CHECK(bus.nets[0].Poll(0).state == PlanState::Ready);
	CHECK(PlayTo(bus.nets[0].Teardown(), 400, 300));
	CHECK(bus.nets[0].OnLine(1, FormatLine(BattleEndLine{8}))); // an older battle's bend
	CHECK(bus.nets[0].OnLine(1, FormatLine(BattleEndLine{3}))); // this machine's number, not seat 1's
	CHECK_EQ(bus.nets[0].Teardown().MembersText(), std::string("1 waiting"));
	CHECK(!bus.nets[0].Teardown().PollClose(1500)); // stopped at clock 1000 + 312 (PlayTo)
	bus.Send(1, bus.nets[1].End()); // bend 9
	bus.Deliver();
	CHECK_EQ(bus.nets[0].Teardown().MembersText(), std::string("1 gone"));
	CHECK(bus.nets[0].Teardown().PollClose(1501) == std::optional<CloseWhy>(CloseWhy::AllDone));
}

// The same bend before this machine's stop: the member is no longer waited for.
void ABendBeforeTheStopIsNotWaitedFor() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	bus.Send(0, bus.nets[0].Begin(0, 0, 3, 0x1, 0x3));
	bus.Send(1, bus.nets[1].Begin(0, 1, 9, 0x2, 0x3));
	bus.Deliver();
	CHECK(bus.nets[0].Poll(0).state == PlanState::Ready);
	bus.Send(1, bus.nets[1].End());
	bus.Deliver();
	CHECK(bus.nets[0].Teardown().Waiting().empty());
	CHECK(PlayTo(bus.nets[0].Teardown(), 400, 300));
	CHECK(bus.nets[0].Teardown().PollClose(1313) == std::optional<CloseWhy>(CloseWhy::AllDone));
}

} // namespace

int main() {
	StopsAtTheFinalLagAfterTheCount();
	NoCountNoStop();
	PredictedCountRolledBackIsNotTheResult();
	FinalFramesAreNotRewritten();
	ALateStepStopsWhereItIs();
	ClosesWhenEveryOtherMemberIsDone();
	AGoneMemberIsNotWaitedFor();
	GraceEndsTheWaitForASilentMember();
	ALinkedMemberStillHeardIsWaitedFor();
	ALinkedMemberQuietForTheGraceIsLetGo();
	QuietBeforeTheStopCountsFromTheStop();
	UnlinkedMembersKeepTheGraceFromTheStop();
	AnUnlinkedMemberClosesOnTheGraceFromTheStop();
	TheLongestWaitIsBounded();
	AnyPeerDoneOnceAnotherStopped();
	MembersTextNamesEachMember();
	EndForgetsTheBattle();
	BattleNetCarriesTheDoneLines();
	AMemberThatLeavesTheRoomIsGone();
	ABendForThisBattleIsGone();
	ABendBeforeTheStopIsNotWaitedFor();
	return 0;
}
