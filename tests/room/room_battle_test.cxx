// A room match as the game's online battle (src/sfxt/room/RoomBattle.cxx): rooms of two, three and four machines on
// an in-memory bridge (as room_client_test), each with its glue: the match is the battle plan (only its fighters press
// the game's Ready, once every member is in the lobby), the battle's result goes back to the room and its rotation
// picks the next pair (winner stays), a cancelled battle fails the match with its reason and the room stays, a member
// leaving mid-match ends it everywhere, and a battle that never comes fails it.
#include "room/RoomBattle.hxx"
#include "room/RoomClient.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace sfxt::room;

namespace {

const char* const kData = "patch=sfxt-1;gameplay=0011;content=2233";

struct Machine2 {
	Client client;
	RoomBattle glue;
};

// The bridge's members and its LINE relay; machine i sits at seat i, and the room's Start events reach its glue.
struct Room {
	std::map<int, Machine2> machines;
	std::map<int, bool> up;
	std::uint32_t now = 1000;

	explicit Room(int members) {
		machines.emplace(0, Machine2{Client::Host("Host", kData), {}});
		for (int seat = 1; seat < members; ++seat) machines.emplace(seat, Machine2{Client::Guest("G" + std::to_string(seat), kData), {}});
		for (auto& [seat, m] : machines) {
			up[seat] = true;
			m.glue.SetSelf(seat);
		}
		Run();
	}
	Client& operator[](int seat) { return machines.at(seat).client; }
	RoomBattle& Glue(int seat) { return machines.at(seat).glue; }
	void Drop(int seat) {
		up[seat] = false;
		machines.erase(seat);
		for (auto& [s, m] : machines) m.glue.OnMemberGone(seat);
	}
	std::vector<Peer> Peers() const {
		std::vector<Peer> peers;
		for (const auto& [seat, on] : up) peers.push_back({seat, 1, on, 20, "seat" + std::to_string(seat)});
		return peers;
	}
	// Members, every line until none is left, then the events into the glue and the room's running match.
	void Run() {
		for (auto& [seat, m] : machines) m.client.OnMembers(now, seat, Peers());
		for (bool moved = true; moved;) {
			moved = false;
			for (auto& [seat, m] : machines)
				for (const Send& s : m.client.TakeSends()) {
					moved = true;
					for (auto& [to, other] : machines)
						if (to != seat && (s.to < 0 || s.to == to)) CHECK(other.client.OnLine(seat, s.line));
				}
		}
		for (auto& [seat, m] : machines) {
			for (const Event& e : m.client.TakeEvents())
				if (e.kind == Event::Kind::Start) m.glue.OnMatch(e.match, now);
			if (const State* s = m.client.Room()) {
				std::vector<int> members;
				for (const Member& member : s->members)
					if (member.compatible) members.push_back(member.id);
				m.glue.OnRoom(s->phase == Phase::Playing && s->match ? &*s->match : nullptr, members);
			}
			m.glue.TakeNotes();
		}
	}
	// Every seated member Ready in the room; the host starts (as ember::Online's Pump does once the table is ready).
	void ReadyAndStart() {
		for (auto& [seat, m] : machines)
			if (m.client.Room() && m.client.Room()->SeatOf(seat) >= 0) m.client.SetReady(true, 0);
		Run();
		CHECK(machines.at(0).client.Start(7));
		Run();
	}
	// Every member walks into the game's lobby and says so (`lobby here`); the seats that pressed Ready.
	std::vector<int> AllInLobby() {
		for (auto& [seat, m] : machines)
			for (auto& [other, o] : machines)
				if (other != seat) o.glue.OnMemberLobby(seat, true);
		std::vector<int> readied;
		for (auto& [seat, m] : machines) {
			m.glue.OnLobby(true);
			if (m.glue.WantsReady()) readied.push_back(seat);
		}
		return readied;
	}
	// The battle every member plans (`plan` the game's slot owners), then its end; the fighters' reports to the room.
	void Battle(int number, const std::vector<PlannedMachine>& plan, int winner) {
		for (auto& [seat, m] : machines) m.glue.OnBattlePlan(number, plan);
		for (auto& [seat, m] : machines) m.glue.OnBattleOver(number, winner);
		ReportAll();
	}
	void ReportAll() {
		for (auto& [seat, m] : machines)
			if (const std::optional<BattleReport> r = m.glue.TakeReport()) m.client.Report(r->match, r->outcome, r->why);
		Run();
	}
	const State& Now() { return *machines.at(0).client.Room(); }
};

std::vector<int> Fighters(const Match& m) {
	std::vector<int> out;
	for (const Machine& machine : m.machines) out.push_back(machine.member);
	std::sort(out.begin(), out.end());
	return out;
}

void TwoMembersPlayTwoMatches() {
	Room r(2);
	r.ReadyAndStart();
	CHECK(r.Glue(0).Role() == BattleRole::Fighter);
	CHECK(r.Glue(1).Role() == BattleRole::Fighter);
	const std::vector<Fighter> picks = r.Glue(1).OwnPicks();
	CHECK_EQ(picks.size(), std::size_t(2));
	CHECK(picks[0] == r.Now().Find(1)->pick.point);
	CHECK(picks[1] == r.Now().Find(1)->pick.partner);
	CHECK(r.Glue(0).OwnPicks()[0] == r.Now().Find(0)->pick.point);
	// Seat 1 is still on its way: nobody presses Ready yet.
	r.Glue(0).OnLobby(true);
	CHECK(!r.Glue(0).WantsReady());
	CHECK((r.AllInLobby() == std::vector<int>{0, 1}));
	// The game put the room's P1 (seat 0) on its side 1: its side-0 win is seat 1's, the room's side 2.
	r.Battle(1, {{1, 0x1}, {0, 0x2}}, 0);
	CHECK(r.Now().last && r.Now().last->outcome == Outcome::Side2);
	CHECK((r.Now().last->winners == std::vector<int>{1}));
	CHECK(r.Now().phase == Phase::Lobby);
	// Two members: the loser goes to the back of an empty line and sits again.
	r.ReadyAndStart();
	CHECK(r.Glue(0).Current() && r.Glue(0).Current()->id == 2);
	CHECK((r.AllInLobby() == std::vector<int>{0, 1}));
	r.Battle(2, {{0, 0x1}, {1, 0x2}}, 0);
	CHECK(r.Now().last->outcome == Outcome::Side1);
	CHECK_EQ(r.Now().Find(0)->wins, 1);
	CHECK_EQ(r.Now().Find(1)->wins, 1);
}

void ThreeMembersWinnerStays() {
	Room r(3);
	r.ReadyAndStart();
	const Match first = *r.Glue(2).Current();
	CHECK((Fighters(first) == std::vector<int>{0, 1}));
	CHECK(r.Glue(2).Role() == BattleRole::Watcher);
	// The waiting member is in the match too: until it says it is in the lobby, nobody presses Ready.
	for (int seat : {0, 1}) {
		for (int other : {0, 1})
			if (other != seat) r.Glue(seat).OnMemberLobby(other, true);
		r.Glue(seat).OnLobby(true);
		CHECK(!r.Glue(seat).WantsReady());
		CHECK(!r.Glue(seat).AllInLobby());
	}
	// Only the fighters press it, never the watcher.
	CHECK((r.AllInLobby() == std::vector<int>{0, 1}));
	// Seat 1 wins (the game's side 1 is the room's P2): winner stays, the host goes to the line, seat 2 sits.
	r.Battle(1, {{0, 0x1}, {1, 0x2}}, 1);
	CHECK(r.Now().last->outcome == Outcome::Side2);
	CHECK_EQ(r.Now().table.seats[0], 2);
	CHECK_EQ(r.Now().table.seats[1], 1);
	r.ReadyAndStart();
	const Match second = *r.Glue(0).Current();
	CHECK_EQ(second.id, 2u);
	CHECK((Fighters(second) == std::vector<int>{1, 2}));
	CHECK(r.Glue(0).Role() == BattleRole::Watcher);
	CHECK((r.AllInLobby() == std::vector<int>{1, 2}));
	// Seat 2 wins on its P1 side: seat 1 goes to the line, the host sits again.
	r.Battle(2, {{2, 0x1}, {1, 0x2}}, 0);
	CHECK(r.Now().last->outcome == Outcome::Side1);
	CHECK((r.Now().last->winners == std::vector<int>{2}));
	CHECK_EQ(r.Now().table.seats[0], 2);
	CHECK_EQ(r.Now().table.seats[1], 0);
	r.ReadyAndStart();
	CHECK((Fighters(*r.Glue(1).Current()) == std::vector<int>{0, 2}));
}

void FourMembersRotateThroughTheLine() {
	Room r(4);
	std::vector<std::vector<int>> pairs;
	for (int match = 1; match <= 4; ++match) {
		r.ReadyAndStart();
		const Match m = *r.Glue(3).Current();
		pairs.push_back(Fighters(m));
		CHECK_EQ(m.spectators.size(), std::size_t(2));
		CHECK((r.AllInLobby() == Fighters(m)));
		// The room's P1 always wins (the game's side 0 here): it stays.
		const int p1 = m.slots[0].member, p2 = m.slots[2].member;
		r.Battle(match, {{p1, 0x1}, {p2, 0x2}}, 0);
		CHECK(r.Now().last->outcome == Outcome::Side1);
	}
	// Winner stays (seat 0 on P1), the challengers come in line order: 1, then 2, then 3, then 1 again.
	CHECK((pairs == std::vector<std::vector<int>>{{0, 1}, {0, 2}, {0, 3}, {0, 1}}));
}

void CancelGoesBackToTheRoom() {
	Room r(3);
	r.ReadyAndStart();
	r.AllInLobby();
	// No plan yet: the battle is cancelled (ROLLBACK-ONLY), every fighter fails it with the reason.
	for (int seat : {0, 1, 2}) r.Glue(seat).OnBattleCancelled(1, "the rollback session did not open");
	CHECK(!r.Glue(2).TakeReport()); // a watcher reports nothing
	r.ReportAll();
	CHECK(r.Now().last && r.Now().last->outcome == Outcome::Failed);
	CHECK_EQ(r.Now().last->why, std::string("the rollback session did not open"));
	// It counted for no one: the same pair sits, nobody is Ready, the next match is the same pair.
	CHECK_EQ(r.Now().table.seats[0], 0);
	CHECK_EQ(r.Now().table.seats[1], 1);
	CHECK(!r.Now().Find(0)->ready);
	CHECK_EQ(r.Now().Find(0)->wins + r.Now().Find(1)->wins, 0);
	CHECK(!r.Glue(0).Current());
	r.ReadyAndStart();
	CHECK((Fighters(*r.Glue(2).Current()) == std::vector<int>{0, 1}));
	CHECK_EQ(r.Glue(2).Current()->id, 2u);
	// A cancel of an older battle does not end the new match.
	r.AllInLobby();
	r.Glue(0).OnBattleCancelled(1, "late");
	CHECK(!r.Glue(0).TakeReport());
}

void OtherFightersFail() {
	Room r(3);
	r.ReadyAndStart();
	r.AllInLobby();
	// The game paired seat 0 with the waiting seat 2: not the room's match.
	for (int seat : {0, 1, 2}) r.Glue(seat).OnBattlePlan(1, {{0, 0x1}, {2, 0x2}});
	const std::optional<BattleReport> report = r.Glue(0).TakeReport();
	CHECK(report && report->outcome == Outcome::Failed && report->why == kWhyOtherFighters);
	CHECK(!r.Glue(2).TakeReport());
	r.Glue(0).OnBattleOver(1, 0); // its end reports nothing more
	CHECK(!r.Glue(0).TakeReport());
}

void MemberLeavesMidMatch() {
	Room r(3);
	r.ReadyAndStart();
	r.AllInLobby();
	for (int seat : {0, 1, 2}) r.Glue(seat).OnBattlePlan(1, {{0, 0x1}, {1, 0x2}});
	CHECK(r.Glue(0).InBattle());
	// Fighter 1's seat goes down mid-battle: the host abandons the match, every machine drops it, nobody reports.
	r.Drop(1);
	r.Run();
	CHECK(r.Now().last && r.Now().last->outcome == Outcome::Abandoned);
	CHECK(!r.Glue(0).Current());
	CHECK(!r.Glue(2).Current());
	r.Glue(0).OnBattleOver(1, 0);
	CHECK(!r.Glue(0).TakeReport());
	// The next match seats the line's front against the one who stayed, and the leaver is not waited for.
	r.ReadyAndStart();
	CHECK((Fighters(*r.Glue(2).Current()) == std::vector<int>{0, 2}));
	CHECK((r.AllInLobby() == std::vector<int>{0, 2}));
}

void WatcherLeavesBeforeTheReady() {
	Room r(3);
	r.ReadyAndStart();
	r.Glue(0).OnMemberLobby(1, true);
	r.Glue(0).OnLobby(true);
	CHECK(!r.Glue(0).WantsReady()); // seat 2 is not in the lobby yet
	r.Drop(2);
	r.Run();
	// The room keeps the match (a spectator gone is only left out of it): the fighters go on without it.
	CHECK(r.Now().phase == Phase::Playing);
	r.Glue(0).OnLobby(true);
	CHECK(r.Glue(0).WantsReady());
}

// A member who joins the room after its match began is not in the match, but it goes to the game's lobby too and the
// battle's plan waits for it: the fighters wait for it as well.
void LateMemberIsWaitedFor() {
	Room r(2);
	r.ReadyAndStart();
	r.machines.emplace(2, Machine2{Client::Guest("Late", kData), {}});
	r.up[2] = true;
	r.Glue(2).SetSelf(2);
	r.Run();
	CHECK(r.Now().Find(2));
	CHECK(!r.Glue(0).Current()->Watches(2));
	r.Glue(0).OnMemberLobby(1, true);
	r.Glue(0).OnLobby(true);
	CHECK(!r.Glue(0).WantsReady()); // the late member is not in the lobby yet
	r.Glue(0).OnMemberLobby(2, true);
	r.Glue(0).OnLobby(true);
	CHECK(r.Glue(0).WantsReady());
}

// A member that never says `lobby here` (a mixed build, I8): the match still fails at the same time, with the same
// why, and the log names the seat.
void NoBattleNamesTheMissingSeat() {
	Room r(2);
	r.ReadyAndStart();
	r.Glue(0).OnLobby(true);   // seat 1 never comes
	r.Glue(0).TakeNotes();
	r.Glue(0).Tick(r.now + RoomBattle::kBattleWaitMs - 1);
	CHECK(!r.Glue(0).TakeReport());
	r.Glue(0).Tick(r.now + RoomBattle::kBattleWaitMs);
	const std::optional<BattleReport> report = r.Glue(0).TakeReport();
	CHECK(report && report->outcome == Outcome::Failed && report->why == kWhyNoBattle);
	const std::vector<std::string> notes = r.Glue(0).TakeNotes();
	CHECK(std::any_of(notes.begin(), notes.end(), [](const std::string& n) { return n.find("not in the game's lobby: seat 1") != std::string::npos; }));
}

void NoBattleFails() {
	Room r(2);
	r.ReadyAndStart();
	r.AllInLobby();
	r.Glue(0).Tick(r.now + RoomBattle::kBattleWaitMs - 1);
	CHECK(!r.Glue(0).TakeReport());
	r.Glue(0).Tick(r.now + RoomBattle::kBattleWaitMs);
	r.Glue(1).Tick(r.now + RoomBattle::kBattleWaitMs);
	const std::optional<BattleReport> report = r.Glue(0).TakeReport();
	CHECK(report && report->outcome == Outcome::Failed && report->why == kWhyNoBattle);
	r.Glue(1).TakeReport();
	CHECK(r.Glue(0).Current());
	r.Glue(0).OnBattlePlan(1, {{0, 0x1}, {1, 0x2}}); // too late: it is over here
	CHECK(!r.Glue(0).InBattle());
}

// The Ready is wanted for as long as the fighter is on the lobby screen and its battle has not planned (the caller
// asks the game again every few seconds: the game takes it only once this machine leads its queue).
void ReadyHeldUntilTheBattle() {
	Room r(2);
	r.ReadyAndStart();
	CHECK((r.AllInLobby() == std::vector<int>{0, 1}));
	CHECK(r.Glue(0).WantsReady());
	CHECK(r.Glue(0).WantsReady());
	r.Glue(0).OnLobby(false); // off to the select: nothing to ask there
	CHECK(!r.Glue(0).WantsReady());
	r.Glue(0).OnLobby(true);
	CHECK(r.Glue(0).WantsReady());
	r.Glue(0).OnBattlePlan(1, {{0, 0x1}, {1, 0x2}});
	CHECK(!r.Glue(0).WantsReady());
	r.Glue(0).OnLobby(true);
	CHECK(!r.Glue(0).WantsReady());
}
// The game's slots to its sides (LOBBY_HOOKS §11.1): side 0 has one slot per id of its side in the battle's matchup,
// side 1 the rest. 1v1 (1,1), 2v2 (2,2), a team against a solo (2,1) or (1,2); without a matchup the slot count says it
// for two and four slots, and three slots are unknown.
void SlotSides() {
	constexpr std::uint32_t kNo = kNoLobbyPlayer;
	const std::array<std::uint32_t, 4> singles{10, kNo, 11, kNo}, pairs{10, 12, 11, 13};
	const std::array<std::uint32_t, 4> teamFirst{10, 12, 11, kNo}, soloFirst{10, kNo, 11, 13};
	// 1v1: slot 0 side 0, slot 1 side 1.
	CHECK_EQ(Side0Slots(0x3, &singles), 1);
	CHECK_EQ(Side0Slots(0x3, nullptr), 1);
	CHECK_EQ(SideOfSlot(0, 1), 0);
	CHECK_EQ(SideOfSlot(1, 1), 1);
	// 2v2: slots 0-1 side 0, 2-3 side 1.
	CHECK_EQ(Side0Slots(0xF, &pairs), 2);
	CHECK_EQ(Side0Slots(0xF, nullptr), 2);
	CHECK_EQ(SideOfSlot(1, 2), 0);
	CHECK_EQ(SideOfSlot(2, 2), 1);
	CHECK_EQ(SideOfSlot(3, 2), 1);
	// 2v1, the team on side 0: slots 0-1 side 0, slot 2 side 1 (the solo plays both its characters on it).
	CHECK_EQ(Side0Slots(0x7, &teamFirst), 2);
	CHECK_EQ(SideOfSlot(1, 2), 0);
	CHECK_EQ(SideOfSlot(2, 2), 1);
	// 1v2, the solo on side 0: slot 0 side 0, slots 1 and 2 side 1 (slot / 2 had slot 1 on side 0).
	CHECK_EQ(Side0Slots(0x7, &soloFirst), 1);
	CHECK_EQ(SideOfSlot(0, 1), 0);
	CHECK_EQ(SideOfSlot(1, 1), 1);
	CHECK_EQ(SideOfSlot(2, 1), 1);
	// Three slots and no matchup, or a matchup that does not count the slots (a stale one): unknown, or the count's.
	CHECK_EQ(Side0Slots(0x7, nullptr), 0);
	CHECK_EQ(Side0Slots(0x7, &singles), 0);
	CHECK_EQ(Side0Slots(0xF, &teamFirst), 2);
	CHECK_EQ(Side0Slots(0x3, &pairs), 1);
	// A four-slot plan: the room's P2 owns 0-1, its P1 2-3; the game's side 1 winning is the room's side 1.
	Room r(2);
	r.ReadyAndStart();
	r.AllInLobby();
	r.Battle(1, {{1, 0x3}, {0, 0xC}}, 1);
	CHECK(r.Now().last->outcome == Outcome::Side1);
}

// 2V2: four humans, P1 and P3 against P2 and P4. The game's lobby is paired as the room's slots (LobbySeatsOf), each
// machine plays one slot (the director's slots in the stage select's order, C 0xAA5240), the four fighters press Ready,
// the battle's winning side maps back to the room's team (both of its members win), the game's sides may be swapped,
// and a battle whose sides split the room's teams fails.
void TwoVersusTwo() {
	Room r(4);
	Rules rules = r.Now().rules;
	rules.mode = Mode::Pairs;
	r[0].SetRules(rules);
	r[3].SetPick({{"HUG", 0, 0}, {"ROL", 0, 0}}); // side 2's points differ (P2 seat 1 KAZ, P4 seat 3 HUG)
	r.Run();
	r.ReadyAndStart();
	const Match m = *r.Glue(2).Current();
	CHECK(m.rules.mode == Mode::Pairs);
	CHECK((LobbySeatsOf(m) == std::array<int, kSlots>{0, 2, 1, 3}));
	CHECK((Fighters(m) == std::vector<int>{0, 1, 2, 3}));
	CHECK(m.spectators.empty());
	CHECK_EQ(m.machines.size(), std::size_t(4));
	CHECK(m.machines[0].member == 0 && m.machines[0].mask == 0x1);
	CHECK(m.machines[1].member == 2 && m.machines[1].mask == 0x2);
	CHECK(m.machines[2].member == 1 && m.machines[2].mask == 0x4);
	CHECK(m.machines[3].member == 3 && m.machines[3].mask == 0x8);
	for (int seat = 0; seat < 4; ++seat) CHECK_EQ(r.Glue(seat).OwnPicks().size(), std::size_t(1)); // each plays its point
	CHECK(r.Glue(3).OwnPicks()[0].chara == "HUG");
	CHECK((r.AllInLobby() == std::vector<int>{0, 1, 2, 3}));
	// The room's slots are the game's: its side 1 (slots 2-3) wins, the room's P2 and P4 win.
	r.Battle(1, {{0, 0x1}, {2, 0x2}, {1, 0x4}, {3, 0x8}}, 1);
	CHECK(r.Now().last && r.Now().last->outcome == Outcome::Side2);
	CHECK((r.Now().last->winners == std::vector<int>{1, 3}));
	CHECK(r.Now().Find(3)->wins == 1 && r.Now().Find(2)->losses == 1);
	// Winner stays: P2 and P4 keep their seats, P1 and P3 go to the line and sit again (nobody else waits).
	CHECK_EQ(r.Now().table.seats[1], 1);
	CHECK_EQ(r.Now().table.seats[3], 3);
	r.ReadyAndStart();
	const Match second = *r.Glue(0).Current();
	CHECK_EQ(second.id, 2u);
	CHECK((LobbySeatsOf(second) == std::array<int, kSlots>{0, 2, 1, 3}));
	r.AllInLobby();
	// The game put the room's side 2 on its side 0 this time: its side 0 winning is the room's side 2 again.
	r.Battle(2, {{1, 0x1}, {3, 0x2}, {0, 0x4}, {2, 0x8}}, 0);
	CHECK(r.Now().last->outcome == Outcome::Side2);
	CHECK((r.Now().last->winners == std::vector<int>{1, 3}));
	// The game split the teams (P1 with P2 on one side): the match fails, it counts for no one.
	r.ReadyAndStart();
	r.AllInLobby();
	for (int seat = 0; seat < 4; ++seat) r.Glue(seat).OnBattlePlan(3, {{0, 0x1}, {1, 0x2}, {2, 0x4}, {3, 0x8}});
	const std::optional<BattleReport> split = r.Glue(0).TakeReport();
	CHECK(split && split->outcome == Outcome::Failed && split->why == kWhyOtherTeams);
	r.ReportAll();
	CHECK(r.Now().last->outcome == Outcome::Failed);
	CHECK_EQ(r.Now().Find(1)->wins, 2);
}

// A battle of three slots (a team against a solo, LOBBY_HOOKS §11.1) maps its winner by the matchup's sides: with the
// solo on side 0 (slot 0) the side-1 team owns slots 1 and 2, so side 0 winning is the solo's. The room plays 1v1
// here (seats 0 and 1 fight, seat 2 watches), so a plan with a third fighter is not the room's match: it fails, as
// does a three-slot plan whose sides nobody knows.
void ThreeSlotSides() {
	{
		Room r(3);
		r.ReadyAndStart();
		r.AllInLobby();
		// The room's P1 (seat 0) is the game's solo on side 0; P2 (seat 1) owns slot 1 of side 1 with seat 2 on slot 2.
		for (int seat = 0; seat < 3; ++seat) r.Glue(seat).OnBattlePlan(1, {{0, 0x1}, {1, 0x2}, {2, 0x4}}, 1);
		const std::optional<BattleReport> report = r.Glue(0).TakeReport();
		CHECK(report && report->outcome == Outcome::Failed && report->why == kWhyOtherFighters);
	}
	{
		// The room's own two fighters on a three-slot director (seat 1 plays slots 1 and 2: its team's two records),
		// the solo (seat 0) on side 0: side 0 winning is the room's side 1, side 1 the room's side 2.
		Room r(2);
		r.ReadyAndStart();
		r.AllInLobby();
		for (int seat = 0; seat < 2; ++seat) r.Glue(seat).OnBattlePlan(1, {{0, 0x1}, {1, 0x6}}, 1);
		CHECK(!r.Glue(0).TakeReport());
		for (int seat = 0; seat < 2; ++seat) r.Glue(seat).OnBattleOver(1, 1);
		r.ReportAll();
		CHECK(r.Now().last && r.Now().last->outcome == Outcome::Side2);
		// The same plan with the old slot / 2 would have put seat 1's slot 1 on side 0 and split it: no longer.
		r.ReadyAndStart();
		r.AllInLobby();
		for (int seat = 0; seat < 2; ++seat) r.Glue(seat).OnBattlePlan(2, {{1, 0x1}, {0, 0x6}}, 1);
		CHECK(!r.Glue(1).TakeReport());
		for (int seat = 0; seat < 2; ++seat) r.Glue(seat).OnBattleOver(2, 0);
		r.ReportAll();
		CHECK(r.Now().last && r.Now().last->outcome != Outcome::Failed);
	}
	{
		// Three slots, the sides unknown: the match fails with that reason rather than a guessed winner.
		Room r(2);
		r.ReadyAndStart();
		r.AllInLobby();
		for (int seat = 0; seat < 2; ++seat) r.Glue(seat).OnBattlePlan(1, {{0, 0x1}, {1, 0x6}});
		const std::optional<BattleReport> report = r.Glue(0).TakeReport();
		CHECK(report && report->outcome == Outcome::Failed && report->why == kWhySidesUnknown);
	}
}

void LobbySeatsOfSingles() {
	Room r(3);
	r.ReadyAndStart();
	const Match m = *r.Glue(2).Current();
	CHECK((LobbySeatsOf(m) == std::array<int, kSlots>{0, kNoMember, 1, kNoMember}));
}

void DrawAndUnknownSide() {
	Room r(2);
	r.ReadyAndStart();
	r.AllInLobby();
	r.Battle(1, {{0, 0x1}, {1, 0x2}}, -1);
	CHECK(r.Now().last->outcome == Outcome::Draw);
	r.ReadyAndStart();
	r.AllInLobby();
	r.Battle(2, {{0, 0x1}}, 1); // nobody owned the winning side in the plan
	CHECK(r.Now().last->outcome == Outcome::Failed); // the plan had other fighters than the match: failed first
}

} // namespace

int main() {
	TwoMembersPlayTwoMatches();
	ThreeMembersWinnerStays();
	FourMembersRotateThroughTheLine();
	CancelGoesBackToTheRoom();
	OtherFightersFail();
	MemberLeavesMidMatch();
	WatcherLeavesBeforeTheReady();
	NoBattleFails();
	NoBattleNamesTheMissingSeat();
	LateMemberIsWaitedFor();
	ReadyHeldUntilTheBattle();
	DrawAndUnknownSide();
	SlotSides();
	TwoVersusTwo();
	LobbySeatsOfSingles();
	ThreeSlotSides();
	std::puts("room battle: ok");
	return 0;
}
