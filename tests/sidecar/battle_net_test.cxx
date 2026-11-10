// One machine's I8 line protocol (BattleNet): bslots/bend out, the peers' lines into the plan and the sums, the sum
// key from the GGPO host's counter, a member that leaves or rejoins, and the round trips the delay takes. Several
// machines run their own BattleNet over a little in-memory line bus, as EmberNet carries the lines in send order.
#include "net/BattleNet.hxx"
#include "test_support.hxx"

#include <deque>
#include <string>
#include <utility>
#include <vector>

using namespace sfxt::net;

namespace {

std::vector<NetMember> Members(std::initializer_list<int> seats, int gen = 1, int rttMs = kUnknownRtt) {
	std::vector<NetMember> members;
	for (int seat : seats) members.push_back({seat, gen, true, rttMs});
	return members;
}

// Every machine's outgoing lines go to every other machine's inbox (EmberNet_SendLine(-1, ...)).
struct Bus {
	std::vector<int> seats;
	std::vector<BattleNet> nets;
	std::vector<std::deque<std::pair<int, std::string>>> inboxes;

	explicit Bus(std::vector<int> s) : seats(std::move(s)), nets(seats.size()), inboxes(seats.size()) {}
	void Send(size_t from, const std::string& line) {
		if (line.empty()) return;
		for (size_t to = 0; to < seats.size(); ++to)
			if (to != from) inboxes[to].emplace_back(seats[from], line);
	}
	void Deliver() {
		for (size_t i = 0; i < seats.size(); ++i)
			for (; !inboxes[i].empty(); inboxes[i].pop_front()) nets[i].OnLine(inboxes[i].front().first, inboxes[i].front().second);
	}
	std::vector<NetMember> All() const {
		std::vector<NetMember> members;
		for (int seat : seats) members.push_back({seat, 1, true, 40});
		return members;
	}
};

void TwoMachinesAgreeOnPlanAndKey() {
	// Seat 0 owns slot 1, seat 2 owns slot 0 (so seat 2 hosts GGPO); seat 0's battle counter is 5, seat 2's is 9.
	Bus bus({0, 2});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	bus.Send(0, bus.nets[0].Begin(0, 0, 5, 0x2, 0x3));
	CHECK(bus.nets[0].Poll(10).state == PlanState::Pending);
	CHECK(!bus.nets[0].TakeDecided(10));
	bus.Send(1, bus.nets[1].Begin(20, 2, 9, 0x1, 0x3));
	bus.Deliver();
	CHECK(bus.nets[1].Poll(30).state == PlanState::Ready);
	CHECK(!bus.nets[1].TakeDecided(30)); // ready, but its round trips are from before its battle began
	for (size_t i = 0; i < 2; ++i) {
		const BattlePlan& plan = bus.nets[i].Poll(30);
		CHECK(plan.state == PlanState::Ready);
		CHECK_EQ(plan.ggpoHostSeat, 2);
		CHECK(bus.nets[i].TakeDecided(20 + BattleNet::kFreshRttWaitMs));
		CHECK(!bus.nets[i].TakeDecided(20 + BattleNet::kFreshRttWaitMs)); // once
		// The key is the host's seat and the host's counter on both.
		CHECK(bus.nets[i].Key() == (SumKey{2, 9}));
	}
	CHECK(bus.nets[0].Begin(0, 0, 5, 0x2, 0x3) == "bslots 5 2"); // the line format (I8)
}

void SumsCrossAndMismatchIsReported() {
	Bus bus({0, 1, 3});
	for (size_t i = 0; i < 3; ++i) bus.nets[i].OnMembers(0, bus.All());
	const uint32_t masks[] = {0x1, 0x2, 0};
	for (size_t i = 0; i < 3; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 1, masks[i], 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 3; ++i) CHECK(bus.nets[i].Poll(0).state == PlanState::Ready);
	CHECK(bus.nets[2].Plan().LocalSpectates());
	// Every member records frame 10; the spectator's differs.
	for (size_t i = 0; i < 3; ++i) bus.nets[i].Sums().Record(10, i == 2 ? 0xBAD : 0x600D);
	for (size_t i = 0; i < 3; ++i)
		for (const std::string& line : bus.nets[i].FinalSums(22)) bus.Send(i, line);
	bus.Deliver();
	CHECK(bus.nets[0].Sums().TakeMismatch().has_value()); // seat 0 sees seat 3's sum differ
	const auto m = bus.nets[2].Sums().TakeMismatch();
	CHECK(m.has_value());
	CHECK_EQ(m->frame, 10u);
	CHECK_EQ(m->mine, 0xBADu);
	CHECK_EQ(m->theirs, 0x600Du);
	CHECK_EQ(bus.nets[1].Sums().Finals(), 1);
}

void EndSendsBendAndTheNextPlanIsFresh() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	for (size_t i = 0; i < 2; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 1, i ? 0x2 : 0x1, 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 2; ++i) CHECK(bus.nets[i].Poll(0).state == PlanState::Ready);
	CHECK(bus.nets[0].End() == "bend 1");
	CHECK(bus.nets[0].End().empty()); // once
	CHECK(!bus.nets[0].Active());
	CHECK(bus.nets[0].Plan().state == PlanState::Idle);
	bus.Send(1, bus.nets[1].End());
	bus.Deliver();
	// Battle 2: seat 0 detects it first; seat 1's battle-1 bslots does not count for it.
	bus.Send(0, bus.nets[0].Begin(1000, 0, 2, 0x1, 0x3));
	CHECK(bus.nets[0].Poll(1000).state == PlanState::Pending);
	CHECK(!bus.nets[0].Key());
	bus.Send(1, bus.nets[1].Begin(1100, 1, 2, 0x2, 0x3));
	bus.Deliver();
	CHECK(bus.nets[0].Poll(1200).state == PlanState::Ready);
	CHECK(bus.nets[0].Key() == (SumKey{0, 2}));
}

void LeaverIsForgottenAndPlanTimesOut() {
	BattleNet net;
	net.OnMembers(0, Members({0, 1, 2}));
	net.OnLine(1, "bslots 4 2");
	// Seat 1 leaves and its seat comes back with a new generation: its old bslots no longer counts.
	CHECK(net.OnMembers(10, Members({0, 2})) == std::vector<int>{1});
	CHECK(net.OnMembers(20, {{0, 1, true, -1}, {1, 2, true, -1}, {2, 1, true, -1}}).empty());
	net.OnLine(2, "bslots 1 0");
	net.Begin(100, 0, 1, 0x1, 0x3);
	CHECK(net.Poll(100).state == PlanState::Pending);
	CHECK(net.Poll(100 + SlotMap::kReadyTimeoutMs - 1).state == PlanState::Pending);
	const BattlePlan& plan = net.Poll(100 + SlotMap::kReadyTimeoutMs);
	CHECK(plan.Decided());
	CHECK(plan.missing == std::vector<int>{1});
	// Seat 0 alone covers 0x1, not the humans 0x3: invalid (a test failure line).
	CHECK(plan.state == PlanState::Invalid);
	CHECK(net.TakeDecided(100 + SlotMap::kReadyTimeoutMs)); // an invalid plan does not wait for round trips
	// A generation change of seat 2 is a new member too.
	CHECK(net.OnMembers(200, {{0, 1, true, -1}, {1, 2, true, -1}, {2, 3, true, -1}}) == std::vector<int>{2});
}

// An online battle runs on GGPO or not at all: a plan that cannot open a session cancels the battle for every member,
// whichever found it (PIVOT_SF4_STYLE.md; no fallback to the game's own netcode).
void InvalidPlanCancelsTheBattleForEveryMember() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	// Both claim slot 0: the masks overlap.
	for (size_t i = 0; i < 2; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 3, 0x1, 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 2; ++i) {
		const BattlePlan& plan = bus.nets[i].Poll(0);
		CHECK(plan.state == PlanState::Invalid);
		CHECK(bus.nets[i].TakeDecided(0));
		CHECK(PlanCancelReason(plan) == CancelReason::PlanInvalid);
	}
	CHECK(!bus.nets[1].Cancelled());
	const std::string line = bus.nets[0].Cancel(CancelReason::PlanInvalid);
	CHECK_EQ(line, std::string("bcancel 3 plan"));
	CHECK(bus.nets[0].Cancelled() == (BattleNet::Cancellation{0, CancelReason::PlanInvalid}));
	CHECK(bus.nets[0].Cancel(CancelReason::SessionFailed).empty()); // once: the first reason stays
	CHECK(bus.nets[0].Cancelled() == (BattleNet::Cancellation{0, CancelReason::PlanInvalid}));
	bus.Send(0, line);
	bus.Deliver();
	// Seat 1 hears it: its battle is cancelled by seat 0, even before it decided anything itself.
	CHECK(bus.nets[1].Cancelled() == (BattleNet::Cancellation{0, CancelReason::PlanInvalid}));
	CHECK(bus.nets[1].Cancel(CancelReason::PlanInvalid).empty());
}

void AFighterWithoutRollbackCancelsTheBattle() {
	// Seat 2 fights (its humans are in D+0x4C) but sends no bslots: an older build, or one without rollback.
	BattleNet net;
	net.OnMembers(0, Members({0, 1, 2}));
	net.OnLine(1, "bslots 1 2");
	net.Begin(0, 0, 1, 0x1, 0x7);
	CHECK(net.Poll(SlotMap::kReadyTimeoutMs - 1).state == PlanState::Pending);
	const BattlePlan& plan = net.Poll(SlotMap::kReadyTimeoutMs);
	CHECK(plan.state == PlanState::Invalid);
	CHECK(plan.missing == std::vector<int>{2});
	CHECK(PlanCancelReason(plan) == CancelReason::MemberMissing);
	CHECK_EQ(net.Cancel(*PlanCancelReason(plan)), std::string("bcancel 1 member"));
}

void ASessionThatDoesNotOpenCancelsTheOthersToo() {
	Bus bus({0, 1, 2});
	for (size_t i = 0; i < 3; ++i) bus.nets[i].OnMembers(0, bus.All());
	const uint32_t masks[] = {0x1, 0x2, 0};
	for (size_t i = 0; i < 3; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 7, masks[i], 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 3; ++i) {
		CHECK(bus.nets[i].Poll(0).state == PlanState::Ready);
		CHECK(!PlanCancelReason(bus.nets[i].Plan())); // a ready plan opens its session
	}
	// Seat 1's GGPO refuses to start: the others, whose sessions opened, end the battle too.
	bus.Send(1, bus.nets[1].Cancel(CancelReason::SessionFailed));
	bus.Deliver();
	CHECK(bus.nets[0].Cancelled() == (BattleNet::Cancellation{1, CancelReason::SessionFailed}));
	CHECK(bus.nets[2].Cancelled() == (BattleNet::Cancellation{1, CancelReason::SessionFailed})); // the spectator too
}

void ACancelEndsWithItsBattle() {
	Bus bus({0, 1});
	for (size_t i = 0; i < 2; ++i) bus.nets[i].OnMembers(0, bus.All());
	for (size_t i = 0; i < 2; ++i) bus.Send(i, bus.nets[i].Begin(0, bus.seats[i], 1, i ? 0x2 : 0x1, 0x3));
	bus.Deliver();
	bus.Send(0, bus.nets[0].Cancel(CancelReason::NoLayout));
	bus.Deliver();
	CHECK(bus.nets[1].Cancelled().has_value());
	// Back in the lobby: both Systems are gone, both say bend.
	for (size_t i = 0; i < 2; ++i) bus.Send(i, bus.nets[i].End());
	bus.Deliver();
	CHECK(!bus.nets[0].Cancelled()); // no battle on
	CHECK(bus.nets[0].Cancel(CancelReason::NoLayout).empty());
	// The next battle: seat 1 detects it before seat 0's new bslots came; seat 0's old cancel is gone with its bend.
	bus.Send(1, bus.nets[1].Begin(1000, 1, 2, 0x2, 0x3));
	CHECK(!bus.nets[1].Cancelled());
	bus.Send(0, bus.nets[0].Begin(1100, 0, 2, 0x1, 0x3));
	bus.Deliver();
	for (size_t i = 0; i < 2; ++i) {
		CHECK(bus.nets[i].Poll(1200).state == PlanState::Ready);
		CHECK(!bus.nets[i].Cancelled());
	}
}

void ACancelForAnOlderBattleDoesNotCount() {
	BattleNet net;
	net.OnMembers(0, Members({0, 1}));
	net.OnLine(1, "bslots 4 2");
	net.OnLine(1, "bcancel 3 session"); // its battle 3, not the one of its newest bslots
	net.Begin(0, 0, 1, 0x1, 0x3);
	CHECK(!net.Cancelled());
	net.OnLine(1, "bcancel 4 session");
	CHECK(net.Cancelled() == (BattleNet::Cancellation{1, CancelReason::SessionFailed}));
	// A member that leaves takes its cancel with it.
	net.OnMembers(10, Members({0}));
	CHECK(!net.Cancelled());
}

void EveryReasonHasItsWords() {
	for (CancelReason why : kCancelReasons) CHECK(std::string(CancelNotice(why)).size() > 10);
}

void UnknownLinesAreLeftAlone() {	BattleNet net;
	CHECK(!net.OnLine(1, "chat hello"));
	CHECK(!net.OnLine(1, "bslots x 1"));
	CHECK(!net.OnLine(9, "bslots 1 1")); // no such seat
	CHECK(net.OnLine(1, "bend 3"));
	CHECK(net.OnLine(1, "sum 0.1 10 0000abcd"));
	CHECK(net.OnLine(1, "bcancel 3 plan"));
}

void PingsFeedTheDelay() {
	BattleNet net;
	net.SetSelf(0);
	// One sample a second per member, unknown round trips and self skipped.
	for (uint32_t t = 0; t < 5000; t += 250) net.OnMembers(t, {{0, 1, true, 0}, {1, 1, true, 120}, {2, 1, true, kUnknownRtt}});
	CHECK_EQ(net.Pings(1).size(), size_t{5});
	CHECK(net.Pings(0).empty());
	CHECK(net.Pings(2).empty());
	CHECK(net.Pings(7).empty());
	for (uint32_t t = 5000; t < 40000; t += 1000) net.OnMembers(t, {{0, 1, true, 0}, {1, 1, true, 30}, {2, 1, true, 200}});
	CHECK_EQ(net.Pings(1).size(), kMedianPings); // the newest 16
	CHECK_EQ(net.Pings(1)[0] + 0, 30); // a copy: Pings returns a temporary
	// The plan: seats 0 and 1 fight, 2 watches; the delay takes only the fighter's pings.
	net.OnLine(1, "bslots 1 2");
	net.OnLine(2, "bslots 1 0");
	net.Begin(40000, 0, 1, 0x1, 0x3);
	CHECK(net.Poll(40000).state == PlanState::Ready);
	const std::vector<std::vector<int>> pings = net.FighterPings();
	CHECK_EQ(pings.size(), size_t{1});
	const DelayChoice d = ChooseDelay({std::nullopt, 0, pings});
	CHECK(d.source == DelayChoice::Source::Auto);
	CHECK_EQ(d.frames, AutoDelayForRttMs(30));
	// A member that leaves takes its pings with it.
	net.OnMembers(41000, {{0, 1, true, 0}, {2, 1, true, 200}});
	CHECK(net.Pings(1).empty());
}


// M3 round 2 (2026-11-09): the QUIC hops on a LAN are 0-1 ms, so the MEMBER rtt said 1 ms while the bridges delayed
// GGPO by 150 ms each way. The bridge's probed round trip is the MEMBER rtt now, and the battle takes the samples since
// it began.
void BattleDelayTakesTheRoundTripsSinceItBegan() {
	BattleNet net;
	net.SetSelf(0);
	const auto members = [](int rtt) { return std::vector<NetMember>{{0, 1, true, 0}, {1, 1, true, rtt}}; };
	// The lobby: one sample a second.
	for (uint32_t t = 0; t < 10000; t += 250) net.OnMembers(t, members(2));
	CHECK_EQ(net.Pings(1).size(), size_t{10});

	// The battle begins; the impairment did too (150 ms + 0..30 each way). Until a round trip sampled since then
	// arrives, the session waits (up to kFreshRttWaitMs).
	net.OnLine(1, "bslots 1 2");
	net.Begin(20000, 0, 1, 0x1, 0x3);
	CHECK(net.Poll(20000).state == PlanState::Ready);
	CHECK(!net.FighterRttsFresh(20000));
	CHECK(!net.FighterRttsFresh(20000 + BattleNet::kFreshRttWaitMs - 1));
	CHECK(!net.TakeDecided(20000));
	CHECK_EQ(net.WorstFighterRttMs().value_or(-1), 2);
	net.OnMembers(20700, members(331));
	CHECK(net.FighterRttsFresh(20700));
	CHECK(net.TakeDecided(20700));
	const std::vector<std::vector<int>> pings = net.FighterPings();
	CHECK(pings == (std::vector<std::vector<int>>{{331}})); // the lobby's 2 ms are not this battle's
	const DelayChoice d = ChooseDelay({std::nullopt, 0, pings});
	CHECK(d.source == DelayChoice::Source::Auto);
	CHECK_EQ(d.worstMedianMs.value_or(-1), 331);
	CHECK_EQ(d.frames, kAutoDelayMax); // clamp(1 + (331 + 16) / 34, 2, 4)
	CHECK_EQ(net.WorstFighterRttMs().value_or(-1), 331);
	// The next samples join the median.
	net.OnMembers(21700, members(300));
	net.OnMembers(22700, members(312));
	CHECK_EQ(ChooseDelay({std::nullopt, 0, net.FighterPings()}).worstMedianMs.value_or(-1), 312);
	CHECK_EQ(net.WorstFighterRttMs().value_or(-1), 312);
}

// No round trip since the battle began within the wait: the session opens on the newest ones it has.
void NoFreshRoundTripFallsBackToTheLobbys() {
	BattleNet net;
	net.SetSelf(1);
	const auto members = [](int gen0, int rtt0) {
		return std::vector<NetMember>{{0, gen0, true, rtt0}, {1, 1, true, 0}, {2, 1, true, kUnknownRtt}};
	};
	net.OnMembers(100, members(1, 60));
	net.OnMembers(1100, members(1, 64));
	net.OnLine(0, "bslots 3 1");
	net.OnLine(2, "bslots 3 0"); // a spectator: not waited on, not in the delay
	net.Begin(5000, 1, 3, 0x2, 0x3);
	CHECK(net.Poll(5000).state == PlanState::Ready);
	CHECK(!net.FighterRttsFresh(5000));
	CHECK(net.FighterRttsFresh(5000 + BattleNet::kFreshRttWaitMs));
	CHECK(!net.TakeDecided(5000 + BattleNet::kFreshRttWaitMs - 1));
	CHECK(net.TakeDecided(5000 + BattleNet::kFreshRttWaitMs));
	CHECK(net.FighterPings() == (std::vector<std::vector<int>>{{60, 64}}));
	CHECK_EQ(ChooseDelay({std::nullopt, 0, net.FighterPings()}).frames, AutoDelayForRttMs(64));
	// A fighter that never had a round trip is not waited for.
	BattleNet blind;
	blind.SetSelf(0);
	blind.OnMembers(0, {{0, 1, true, 0}, {1, 1, true, kUnknownRtt}});
	blind.OnLine(1, "bslots 1 2");
	blind.Begin(100, 0, 1, 0x1, 0x3);
	CHECK(blind.Poll(100).state == PlanState::Ready);
	CHECK(blind.FighterRttsFresh(100));
	CHECK(blind.TakeDecided(100));
	CHECK(!blind.WorstFighterRttMs());
	CHECK(ChooseDelay({std::nullopt, 0, blind.FighterPings()}).source == DelayChoice::Source::NoPing);
	// A member that comes back with a new generation starts over: its old round trips go.
	net.OnMembers(9000, members(2, 70));
	CHECK(net.Pings(0) == std::vector<int>{70});
}

} // namespace

int main() {
	TwoMachinesAgreeOnPlanAndKey();
	SumsCrossAndMismatchIsReported();
	EndSendsBendAndTheNextPlanIsFresh();
	LeaverIsForgottenAndPlanTimesOut();
	InvalidPlanCancelsTheBattleForEveryMember();
	AFighterWithoutRollbackCancelsTheBattle();
	ASessionThatDoesNotOpenCancelsTheOthersToo();
	ACancelEndsWithItsBattle();
	ACancelForAnOlderBattleDoesNotCount();
	EveryReasonHasItsWords();
	UnknownLinesAreLeftAlone();
	PingsFeedTheDelay();
	BattleDelayTakesTheRoundTripsSinceItBegan();
	NoFreshRoundTripFallsBackToTheLobbys();
	std::puts("SfxtBattleNet: ok");
	return 0;
}
