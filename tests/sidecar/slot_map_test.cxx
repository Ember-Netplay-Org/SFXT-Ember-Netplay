// The I8 battle plan: who fights in which GGPO player_num order, who hosts, who watches, when the plan is ready, and
// which masks make it invalid. Each case builds the plan on one member with the others' lines fed by hand.
#include "net/SlotMap.hxx"
#include "test_support.hxx"

#include <string>
#include <vector>

using namespace sfxt::net;

namespace {

std::vector<PlanMember> Up(std::initializer_list<int> seats) {
	std::vector<PlanMember> members;
	for (int seat : seats) members.push_back({seat, true});
	return members;
}

void CheckMachine(const BattlePlan& plan, size_t index, int seat, uint32_t mask) {
	CHECK(index < plan.machines.size());
	CHECK_EQ(plan.machines[index].seat, seat);
	CHECK_EQ(plan.machines[index].mask, mask);
	CHECK_EQ(plan.machines[index].playerNum, static_cast<int>(index) + 1);
}

void OneVersusOne() {
	// Seat 1 is self with slot 1; the room host (seat 0) has slot 0, so it is GGPO player 1.
	SlotMap map;
	map.Begin(1000, 1, 0b10, 0b11);
	CHECK(map.Poll(1000, Up({0, 1})).state == PlanState::Pending);
	map.OnLine(0, BattleSlotsLine{1, 0b01});
	const BattlePlan& plan = map.Poll(1001, Up({0, 1}));
	CHECK(plan.state == PlanState::Ready);
	CHECK_EQ(plan.machines.size(), size_t{2});
	CheckMachine(plan, 0, 0, 0b01);
	CheckMachine(plan, 1, 1, 0b10);
	CHECK_EQ(plan.ggpoHostSeat, 0);
	CHECK_EQ(plan.localPlayerNum, 2);
	CHECK(plan.spectators.empty());
	CHECK(plan.missing.empty());
	CHECK(plan.LogLines().empty());
	CHECK(plan.MachineMasks() == (std::vector<uint32_t>{0b01, 0b10}));
}

void HostOrderFollowsSlotsNotSeats() {
	// The machine with the lowest slot hosts GGPO even when it is not the room host (the trace had a host that only
	// watched).
	SlotMap map;
	map.Begin(0, 0, 0b10, 0b11);
	map.OnLine(4, BattleSlotsLine{9, 0b01});
	const BattlePlan& plan = map.Poll(0, Up({0, 4}));
	CHECK(plan.state == PlanState::Ready);
	CheckMachine(plan, 0, 4, 0b01);
	CheckMachine(plan, 1, 0, 0b10);
	CHECK_EQ(plan.ggpoHostSeat, 4);
	CHECK_EQ(plan.localPlayerNum, 2);
}

void ThreeMembersWithASpectator() {
	SlotMap map;
	map.Begin(0, 2, 0, 0b11); // self (seat 2) watches
	map.OnLine(0, BattleSlotsLine{1, 0b01});
	CHECK(map.Poll(10, Up({0, 1, 2})).state == PlanState::Pending);
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	const BattlePlan& plan = map.Poll(20, Up({0, 1, 2}));
	CHECK(plan.state == PlanState::Ready);
	CHECK_EQ(plan.machines.size(), size_t{2});
	CheckMachine(plan, 0, 0, 0b01);
	CheckMachine(plan, 1, 1, 0b10);
	CHECK(plan.spectators == std::vector<int>{2});
	CHECK_EQ(plan.localPlayerNum, 0);
	CHECK(plan.LocalSpectates());
}

// A team against a solo (LOBBY_HOOKS §11.1): the director has three slots (one Battle::Setting record a team member,
// one for the solo, who plays both of its characters on it), so the GGPO player set is the three machines, one slot
// each, whichever side the solo is on.
void TwoVersusOneOnThreeSlots() {
	for (const uint32_t soloMask : {0b001u, 0b100u}) {
		const uint32_t teamMasks[2] = {soloMask == 0b001u ? 0b010u : 0b001u, soloMask == 0b001u ? 0b100u : 0b010u};
		SlotMap map;
		map.Begin(0, 0, soloMask, 0b111); // self (seat 0) is the solo
		map.OnLine(1, BattleSlotsLine{1, teamMasks[0]});
		CHECK(map.Poll(10, Up({0, 1, 2})).state == PlanState::Pending);
		map.OnLine(2, BattleSlotsLine{1, teamMasks[1]});
		const BattlePlan& plan = map.Poll(20, Up({0, 1, 2}));
		CHECK(plan.state == PlanState::Ready);
		CHECK_EQ(plan.machines.size(), size_t{3});
		CHECK(plan.spectators.empty());
		uint32_t covered = 0;
		for (const PlanMachine& m : plan.machines) covered |= m.mask;
		CHECK_EQ(covered, 0b111u);
		CHECK(plan.LogLines().empty());
	}
}

void FourMachinesTwoVersusTwo() {
	SlotMap map;
	map.Begin(0, 0, 0b0100, 0xF);
	map.OnLine(1, BattleSlotsLine{3, 0b1000});
	map.OnLine(2, BattleSlotsLine{5, 0b0001});
	map.OnLine(3, BattleSlotsLine{1, 0b0010});
	const BattlePlan& plan = map.Poll(0, Up({0, 1, 2, 3}));
	CHECK(plan.state == PlanState::Ready);
	CHECK_EQ(plan.machines.size(), size_t{4});
	CheckMachine(plan, 0, 2, 0b0001);
	CheckMachine(plan, 1, 3, 0b0010);
	CheckMachine(plan, 2, 0, 0b0100);
	CheckMachine(plan, 3, 1, 0b1000);
	CHECK_EQ(plan.ggpoHostSeat, 2);
	CHECK_EQ(plan.localPlayerNum, 3);
}

void ThreeMachinesWithALocalPair() {
	// Self holds slots 1 and 3 (a pair on one PC); seats 1 and 2 hold one slot each; seat 5 watches.
	SlotMap map;
	map.Begin(0, 0, 0b1010, 0xF);
	map.OnLine(1, BattleSlotsLine{1, 0b0001});
	map.OnLine(2, BattleSlotsLine{1, 0b0100});
	map.OnLine(5, BattleSlotsLine{1, 0});
	const BattlePlan& plan = map.Poll(0, Up({0, 1, 2, 5}));
	CHECK(plan.state == PlanState::Ready);
	CHECK_EQ(plan.machines.size(), size_t{3});
	CheckMachine(plan, 0, 1, 0b0001);
	CheckMachine(plan, 1, 0, 0b1010);
	CheckMachine(plan, 2, 2, 0b0100);
	CHECK(plan.spectators == std::vector<int>{5});
	CHECK_EQ(plan.localPlayerNum, 2);
}

void OverlappingMasksAreInvalid() {
	SlotMap map;
	map.Begin(0, 0, 0b01, 0b11);
	map.OnLine(1, BattleSlotsLine{1, 0b11});
	const BattlePlan& plan = map.Poll(0, Up({0, 1}));
	CHECK(plan.state == PlanState::Invalid);
	CHECK_EQ(plan.invalidReason, std::string("seats 0 and 1 share slots 0x1"));
	CHECK(plan.LogLines() == std::vector<std::string>{"net: battle plan invalid seats 0 and 1 share slots 0x1"});
	CHECK(plan.machines.empty());
	CHECK_EQ(plan.ggpoHostSeat, -1);
}

void ThreeSlotMaskIsInvalid() {
	SlotMap map;
	map.Begin(0, 1, 0b0001, 0xF);
	map.OnLine(0, BattleSlotsLine{1, 0b1110});
	const BattlePlan& plan = map.Poll(0, Up({0, 1}));
	CHECK(plan.state == PlanState::Invalid);
	CHECK_EQ(plan.invalidReason, std::string("seat 0 mask 0xe has more than 2 slots"));
}

void UnionMustEqualTheHumans() {
	SlotMap map;
	map.Begin(0, 0, 0b0001, 0b0111); // the director has three human slots; nobody claims slot 2
	map.OnLine(1, BattleSlotsLine{1, 0b0010});
	const BattlePlan& plan = map.Poll(0, Up({0, 1}));
	CHECK(plan.state == PlanState::Invalid);
	CHECK_EQ(plan.invalidReason, std::string("slots 0x3 != humans 0x7"));
}

void SlotsOutsideTheDirectorAreInvalid() {
	SlotMap map;
	map.Begin(0, 0, 0b0001, 0b10001);
	CHECK(map.Poll(0, Up({0})).state == PlanState::Invalid);
	CHECK_EQ(map.Plan().invalidReason, std::string("humans 0x11 outside the 4 slots"));
	map.Begin(0, 0, 0b0001, 0b0011);
	map.OnLine(1, BattleSlotsLine{1, 0b100010});
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Invalid);
	CHECK_EQ(map.Plan().invalidReason, std::string("seat 1 mask 0x22 outside the 4 slots"));
}

void EveryoneWatchingIsInvalid() {
	SlotMap map;
	map.Begin(0, 0, 0, 0);
	map.OnLine(1, BattleSlotsLine{1, 0});
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Invalid);
	CHECK_EQ(map.Plan().invalidReason, std::string("no fighting machine"));
}

void MemberMissingByTheTimeout() {
	// Seat 2 never sends its bslots: the plan waits until 5 s after detection, then goes on without it.
	SlotMap map;
	const uint32_t start = 0xFFFFF000u; // near the timeGetTime wrap, so the timeout is checked across it
	map.Begin(start, 0, 0b01, 0b11);
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	CHECK(map.Poll(start + SlotMap::kReadyTimeoutMs - 1, Up({0, 1, 2})).state == PlanState::Pending);
	const BattlePlan& plan = map.Poll(start + SlotMap::kReadyTimeoutMs, Up({0, 1, 2}));
	CHECK(plan.state == PlanState::Ready);
	CHECK(plan.missing == std::vector<int>{2});
	CHECK(plan.spectators.empty());
	CHECK(plan.LogLines() == std::vector<std::string>{"net: member 2 missing from battle plan"});
	// The plan stays as decided: a late line does not change it.
	map.OnLine(2, BattleSlotsLine{1, 0});
	CHECK(map.Poll(start + SlotMap::kReadyTimeoutMs + 1, Up({0, 1, 2})).missing == std::vector<int>{2});
}

void MissingFighterMakesThePlanInvalid() {
	SlotMap map;
	map.Begin(0, 0, 0b01, 0b11);
	const BattlePlan& plan = map.Poll(SlotMap::kReadyTimeoutMs, Up({0, 1}));
	CHECK(plan.state == PlanState::Invalid);
	CHECK(plan.LogLines() == (std::vector<std::string>{"net: member 1 missing from battle plan",
	                                                   "net: battle plan invalid slots 0x1 != humans 0x3"}));
}

void DownMembersAreNotWaitedFor() {
	SlotMap map;
	map.Begin(0, 0, 0b01, 0b11);
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	std::vector<PlanMember> members = Up({0, 1});
	members.push_back({3, false});
	CHECK(map.Poll(0, members).state == PlanState::Ready);
	CHECK(map.Plan().missing.empty());
}

void StaleBslotsBeforeBendIgnored() {
	// Seat 1's bslots for its battle 4 was ended by its bend 4: it does not count for this plan.
	SlotMap map;
	map.OnLine(1, BattleSlotsLine{4, 0b10});
	map.OnLine(1, BattleEndLine{4});
	map.Begin(0, 0, 0b01, 0b11);
	CHECK(map.Poll(100, Up({0, 1})).state == PlanState::Pending);
	map.OnLine(1, BattleSlotsLine{5, 0b10});
	CHECK(map.Poll(200, Up({0, 1})).state == PlanState::Ready);
}

void PeerThatDetectedFirstCounts() {
	// A peer's bslots that came before this machine's own detection is current.
	SlotMap map;
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	map.Begin(0, 0, 0b01, 0b11);
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Ready);
}

void UsedBslotsDoNotReplayIntoTheNextBattle() {
	// Battle 1 is planned; seat 1 is slow to send its bend, and this machine begins the next battle first. Seat 1's old
	// bslots must not make the new plan ready.
	SlotMap map;
	map.Begin(0, 0, 0b01, 0b11);
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Ready);
	map.End();
	CHECK(map.Plan().state == PlanState::Idle);
	map.Begin(1000, 0, 0b10, 0b11);
	CHECK(map.Poll(1000, Up({0, 1})).state == PlanState::Pending);
	map.OnLine(1, BattleEndLine{1});
	map.OnLine(1, BattleSlotsLine{2, 0b01});
	const BattlePlan& plan = map.Poll(1001, Up({0, 1}));
	CHECK(plan.state == PlanState::Ready);
	CheckMachine(plan, 0, 1, 0b01); // the sides swapped
	CheckMachine(plan, 1, 0, 0b10);
}

void BattleCounterZeroCounts() {
	SlotMap map;
	map.OnLine(1, BattleSlotsLine{0, 0b10});
	map.Begin(0, 0, 0b01, 0b11);
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Ready);
	map.End();
	map.OnLine(1, BattleEndLine{0});
	map.OnLine(1, BattleSlotsLine{1, 0b10});
	map.Begin(0, 0, 0b01, 0b11);
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Ready);
}

void ForgottenSenderStartsClean() {
	// Seat 1 left after sending; a new member takes seat 1 and has said nothing yet.
	SlotMap map;
	map.OnLine(1, BattleSlotsLine{7, 0b10});
	map.ForgetSender(1);
	map.Begin(0, 0, 0b01, 0b11);
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Pending);
	map.OnLine(1, BattleSlotsLine{1, 0b10}); // its own counter starts low again
	CHECK(map.Poll(0, Up({0, 1})).state == PlanState::Ready);
}

void AloneIsReadyAtOnce() {
	SlotMap map;
	CHECK(map.Poll(0, Up({0})).state == PlanState::Idle);
	map.Begin(0, 0, 0b11, 0b11);
	const BattlePlan& plan = map.Poll(0, Up({0}));
	CHECK(plan.state == PlanState::Ready);
	CHECK_EQ(plan.machines.size(), size_t{1});
	CHECK_EQ(plan.localPlayerNum, 1);
}

void OutOfRangeSeatsIgnored() {
	SlotMap map;
	map.OnLine(-1, BattleSlotsLine{1, 0b10});
	map.OnLine(kMaxSeats, BattleSlotsLine{1, 0b10});
	map.ForgetSender(99);
	map.Begin(0, 0, 0b01, 0b01);
	std::vector<PlanMember> members = Up({0});
	members.push_back({kMaxSeats, true});
	CHECK(map.Poll(0, members).state == PlanState::Ready);
}

} // namespace

int main() {
	OneVersusOne();
	HostOrderFollowsSlotsNotSeats();
	ThreeMembersWithASpectator();
	FourMachinesTwoVersusTwo();
	TwoVersusOneOnThreeSlots();
	ThreeMachinesWithALocalPair();
	OverlappingMasksAreInvalid();
	ThreeSlotMaskIsInvalid();
	UnionMustEqualTheHumans();
	SlotsOutsideTheDirectorAreInvalid();
	EveryoneWatchingIsInvalid();
	MemberMissingByTheTimeout();
	MissingFighterMakesThePlanInvalid();
	DownMembersAreNotWaitedFor();
	StaleBslotsBeforeBendIgnored();
	PeerThatDetectedFirstCounts();
	UsedBslotsDoNotReplayIntoTheNextBattle();
	BattleCounterZeroCounts();
	ForgottenSenderStartsClean();
	AloneIsReadyAtOnce();
	OutOfRangeSeatsIgnored();
	return 0;
}
