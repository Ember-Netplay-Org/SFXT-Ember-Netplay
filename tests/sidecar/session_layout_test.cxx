// The GGPO session one machine opens for a battle plan (BUILD_PLAN I4, I8, D3): player_num order, LOCAL/REMOTE, the
// I4 ports, the host's spectators, a spectator's host endpoint, and every plan that has no session for this machine.
#include "net/SessionLayout.hxx"
#include "test_support.hxx"

#include <vector>

using namespace sfxt::net;

namespace {

constexpr int kBase = 17100; // instance 1 of the e2e layout (B = 17000 + 100n)

std::vector<PlanMember> Up(std::initializer_list<int> seats) {
	std::vector<PlanMember> members;
	for (int seat : seats) members.push_back({seat, true});
	return members;
}

// The plan as member `self` decides it, from the others' bslots.
BattlePlan PlanOn(int self, uint32_t humans, std::initializer_list<std::pair<int, uint32_t>> masks) {
	SlotMap map;
	uint32_t selfMask = 0;
	std::vector<PlanMember> members;
	for (const auto& [seat, mask] : masks) {
		members.push_back({seat, true});
		if (seat == self) selfMask = mask;
		else map.OnLine(seat, BattleSlotsLine{1, mask});
	}
	map.Begin(0, self, selfMask, humans);
	BattlePlan plan = map.Poll(0, members);
	CHECK(plan.state == PlanState::Ready);
	return plan;
}

void OneVersusOneGuest() {
	// Seat 1 has slot 1; seat 0 (slot 0) is player 1 and hosts GGPO.
	const SessionLayout l = LayoutSession(PlanOn(1, 0x3, {{0, 0x1}, {1, 0x2}}), 1, kBase);
	CHECK(l.role == SessionRole::Player);
	CHECK(l.error.empty());
	CHECK_EQ(l.numPlayers, 2);
	CHECK_EQ(l.inputBytes, 4);
	CHECK_EQ(l.localPort, kBase + 9);
	CHECK_EQ(l.players.size(), size_t{2});
	CHECK_EQ(l.players[0].playerNum, 1);
	CHECK_EQ(l.players[0].seat, 0);
	CHECK(!l.players[0].local);
	CHECK_EQ(l.players[0].port, kBase + 10 + 0);
	CHECK_EQ(l.players[1].playerNum, 2);
	CHECK(l.players[1].local);
	CHECK_EQ(l.players[1].port, 0);
	CHECK_EQ(l.localMask, 0x2u);
	CHECK(!l.IsHost());
	CHECK(l.spectators.empty());
	CHECK_EQ(l.hostSeat, 0);
	CHECK(l.machineMasks == (std::vector<uint32_t>{0x1, 0x2}));
	CHECK_EQ(l.SeatOfPlayer(1), 0);
	CHECK_EQ(l.SeatOfPlayer(2), 1);
	CHECK_EQ(l.SeatOfPlayer(3), -1);
}

void HostServesTheSpectators() {
	// Seat 3 fights on slot 0 (player 1, the GGPO host), seat 0 on slot 1; seats 1 and 4 watch.
	const BattlePlan plan = PlanOn(3, 0x3, {{0, 0x2}, {1, 0}, {3, 0x1}, {4, 0}});
	const SessionLayout host = LayoutSession(plan, 3, kBase);
	CHECK(host.role == SessionRole::Player);
	CHECK(host.IsHost());
	CHECK_EQ(host.players[0].seat, 3);
	CHECK(host.players[0].local);
	CHECK_EQ(host.players[1].seat, 0);
	CHECK_EQ(host.players[1].port, kBase + 10);
	CHECK_EQ(host.spectators.size(), size_t{2});
	CHECK_EQ(host.spectators[0].seat, 1);
	CHECK_EQ(host.spectators[0].port, kBase + 11);
	CHECK_EQ(host.spectators[1].seat, 4);
	CHECK_EQ(host.spectators[1].port, kBase + 14);
	// The other fighter adds no spectators: only player 1 serves them.
	const SessionLayout other = LayoutSession(PlanOn(0, 0x3, {{0, 0x2}, {1, 0}, {3, 0x1}, {4, 0}}), 0, kBase);
	CHECK(other.role == SessionRole::Player);
	CHECK(!other.IsHost());
	CHECK(other.spectators.empty());
}

void SpectatorReachesTheHost() {
	const SessionLayout l = LayoutSession(PlanOn(4, 0x3, {{0, 0x2}, {3, 0x1}, {4, 0}}), 4, kBase);
	CHECK(l.role == SessionRole::Spectator);
	CHECK_EQ(l.numPlayers, 2);
	CHECK_EQ(l.inputBytes, 4);
	CHECK_EQ(l.localPort, kBase + 9);
	CHECK_EQ(l.hostSeat, 3);
	CHECK_EQ(l.hostPort, kBase + 13);
	CHECK(l.players.empty());
	CHECK(l.spectators.empty());
	CHECK_EQ(l.localMask, 0u);
	CHECK(l.machineMasks == (std::vector<uint32_t>{0x1, 0x2}));
}

void FourMachinesTwoVersusTwo() {
	const BattlePlan plan = PlanOn(2, 0xF, {{0, 0x4}, {1, 0x8}, {2, 0x1}, {5, 0x2}});
	const SessionLayout l = LayoutSession(plan, 2, kBase);
	CHECK(l.role == SessionRole::Player);
	CHECK_EQ(l.numPlayers, 4);
	CHECK(l.IsHost());
	const int seats[] = {2, 5, 0, 1};
	for (int i = 0; i < 4; ++i) {
		CHECK_EQ(l.players[i].playerNum, i + 1);
		CHECK_EQ(l.players[i].seat, seats[i]);
		CHECK_EQ(l.players[i].local, seats[i] == 2);
		if (seats[i] != 2) CHECK_EQ(l.players[i].port, kBase + 10 + seats[i]);
	}
	CHECK(l.machineMasks == (std::vector<uint32_t>{0x1, 0x2, 0x4, 0x8}));
	// D3: 4 machines x 4 B is inside a spectator's 18-byte frame.
	CHECK(l.numPlayers * l.inputBytes <= kSpectatorFrameBytes);
}

void ThreeMachinesWithALocalPair() {
	const SessionLayout l = LayoutSession(PlanOn(1, 0xF, {{0, 0x3}, {1, 0x4}, {2, 0x8}}), 1, kBase);
	CHECK(l.role == SessionRole::Player);
	CHECK_EQ(l.numPlayers, 3);
	CHECK_EQ(l.players[0].seat, 0);
	CHECK_EQ(l.players[0].mask, 0x3u);
	CHECK_EQ(l.localMask, 0x4u);
	CHECK(l.players[1].local);
}

void NoSessionCases() {
	// Not decided yet.
	SlotMap map;
	map.Begin(0, 0, 0x1, 0x3);
	const BattlePlan pending = map.Poll(0, Up({0, 1}));
	CHECK(pending.state == PlanState::Pending);
	SessionLayout l = LayoutSession(pending, 0, kBase);
	CHECK(l.role == SessionRole::None);
	CHECK(!l.error.empty());
	// Invalid plans have no session.
	SlotMap bad;
	bad.OnLine(1, BattleSlotsLine{1, 0x1});
	bad.Begin(0, 0, 0x1, 0x3);
	CHECK(bad.Poll(0, Up({0, 1})).state == PlanState::Invalid);
	CHECK(LayoutSession(bad.Plan(), 0, kBase).role == SessionRole::None);
	// One fighting machine (a local pair against itself, a spectator watching).
	const BattlePlan alone = PlanOn(0, 0x3, {{0, 0x3}, {1, 0}});
	l = LayoutSession(alone, 0, kBase);
	CHECK(l.role == SessionRole::None);
	CHECK(l.error == "only one fighting machine");
	// No seat, a seat outside the plan, port bases whose I4 ports do not fit.
	const BattlePlan ok = PlanOn(0, 0x3, {{0, 0x1}, {1, 0x2}});
	CHECK(LayoutSession(ok, -1, kBase).role == SessionRole::None);
	CHECK(LayoutSession(ok, 3, kBase).error == "this seat is not in the plan");
	CHECK(LayoutSession(ok, 0, 0).role == SessionRole::None);
	CHECK(LayoutSession(ok, 0, 65535 - 15).role == SessionRole::Player);
	CHECK(LayoutSession(ok, 0, 65535 - 14).role == SessionRole::None);
}

void PortHelpers() {
	CHECK_EQ(GgpoLocalPort(17000), 17009);
	CHECK_EQ(RemoteEndpointPort(17000, 0), 17010);
	CHECK_EQ(RemoteEndpointPort(17000, 5), 17015);
	CHECK(ValidPortBase(17000));
	CHECK(!ValidPortBase(-5));
	// A spectator plays one frame an update, two once it is kSpectatorCatchUpFrames behind.
	CHECK_EQ(SpectatorFramesThisUpdate(0), 1);
	CHECK_EQ(SpectatorFramesThisUpdate(kSpectatorCatchUpFrames - 1), 1);
	CHECK_EQ(SpectatorFramesThisUpdate(kSpectatorCatchUpFrames), 2);
	CHECK_EQ(SpectatorFramesThisUpdate(500), 2);
}

} // namespace

int main() {
	OneVersusOneGuest();
	HostServesTheSpectators();
	SpectatorReachesTheHost();
	FourMachinesTwoVersusTwo();
	ThreeMachinesWithALocalPair();
	NoSessionCases();
	PortHelpers();
	std::puts("SfxtSessionLayout: ok");
	return 0;
}
