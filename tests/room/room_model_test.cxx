// The room's model (src/sfxt/room/RoomModel.cxx): members, seats P1..P4, the line and its rotation, spectators, ready,
// picks, the host's rules, the start decision and the match it describes, results and members leaving mid-match.
#include "room/RoomModel.hxx"
#include "test_support.hxx"

#include <vector>

using namespace sfxt::room;

namespace {

const char* const kData = "patch=sfxt-1;gameplay=0011;content=2233";

std::vector<int> Seats(const State& s) { return {s.table.seats.begin(), s.table.seats.end()}; }

bool Same(const std::vector<int>& a, const std::vector<int>& b) { return a == b; }

// Host 0 and guests 1..n, all on the host's game data.
Authority Room(int guests) {
	Authority room("Host", kData);
	for (int id = 1; id <= guests; ++id) CHECK(room.Join(id, "Guest " + std::to_string(id), kData) == Refusal::None);
	return room;
}

void ReadySeats(Authority& room) {
	for (const int id : room.Now().table.seats)
		if (id != kNoMember) CHECK(room.SetReady(id, true, 0) == Refusal::None);
}

Pick Team(const char* point, const char* partner) { return {{point, 0, 0}, {partner, 0, 0}}; }

void HostAlone() {
	Authority room("  Host\x01 ", kData);
	const State& s = room.Now();
	CHECK_EQ(s.members.size(), std::size_t(1));
	CHECK_EQ(s.members[0].name, std::string("Host"));
	CHECK(Same(Seats(s), {0, kNoMember, kNoMember, kNoMember}));
	CHECK(s.table.line.empty());
	CHECK(room.StartBlocker() == Refusal::SeatsOpen);
	CHECK(!room.Start(0));
	CHECK(s.revision > 0);
}

void JoinFillsSeatsThenTheLine() {
	Authority room = Room(3);
	const State& s = room.Now();
	CHECK(Same(Seats(s), {0, 1, kNoMember, kNoMember}));
	CHECK(Same(s.table.line, {2, 3}));
	CHECK_EQ(s.PlaceOf(3), 1);
	CHECK_EQ(s.SeatOf(1), 1);
	CHECK(room.Join(2, "Again", kData) == Refusal::Taken);
	CHECK(room.Join(6, "Seventh", kData) == Refusal::NotMember);
	CHECK(room.Join(-1, "Nobody", kData) == Refusal::NotMember);
	// A blank name becomes "Player <seat + 1>"; a long one is cut to 15.
	CHECK(room.Join(4, "", kData) == Refusal::None);
	CHECK(room.Join(5, "A very long name indeed", kData) == Refusal::None);
	CHECK_EQ(s.Find(4)->name, std::string("Player 5"));
	CHECK_EQ(s.Find(5)->name, std::string("A very long nam"));
	// Members stay sorted by id whatever order they came in.
	Authority other("Host", kData);
	CHECK(other.Join(3, "c", kData) == Refusal::None);
	CHECK(other.Join(1, "a", kData) == Refusal::None);
	CHECK_EQ(other.Now().members[1].id, 1);
	CHECK_EQ(other.Now().members[2].id, 3);
	CHECK(Same(Seats(other.Now()), {0, 3, kNoMember, kNoMember}));
}

void ReadyAndStartSingles() {
	Authority room = Room(3);
	CHECK(room.SetReady(2, true, 0) == Refusal::NotSeated);
	CHECK(room.SetReady(1, true, kMaxDelay + 1) == Refusal::BadDelay);
	CHECK(room.SetReady(0, true, 0) == Refusal::None);
	CHECK(room.StartBlocker() == Refusal::NotReady);
	CHECK(room.SetReady(1, true, 3) == Refusal::None);
	CHECK(room.StartBlocker() == Refusal::None);
	const std::uint32_t before = room.Now().revision;
	const auto match = room.Start(12);
	CHECK(match.has_value());
	CHECK(room.Now().revision > before);
	CHECK_EQ(match->id, 1u);
	CHECK_EQ(match->stage, Stages()[12 % Stages().size()]);
	CHECK_EQ(match->slots[0].member, 0);
	CHECK_EQ(match->slots[0].fighter.chara, std::string("RYU"));
	CHECK_EQ(match->slots[1].fighter.chara, std::string("KEN"));
	CHECK_EQ(match->slots[2].member, 1);
	CHECK_EQ(match->slots[2].fighter.chara, std::string("KAZ"));
	CHECK_EQ(match->slots[3].fighter.chara, std::string("JIN"));
	CHECK_EQ(match->machines.size(), std::size_t(2));
	CHECK(match->machines[0] == (Machine{0, 0x3, 0}));
	CHECK(match->machines[1] == (Machine{1, 0xC, 3}));
	CHECK(Same(match->spectators, {2, 3}));
	CHECK(room.Now().phase == Phase::Playing);
	CHECK(room.StartBlocker() == Refusal::Playing);
	// A chosen stage is kept.
	Authority staged = Room(1);
	Rules rules;
	rules.stage = "MAD";
	CHECK(staged.SetRules(rules) == Refusal::None);
	ReadySeats(staged);
	const auto chosen = staged.Start(3);
	CHECK(chosen.has_value());
	CHECK_EQ(chosen->stage, std::string("MAD"));
}

void DuringTheMatch() {
	Authority room = Room(2);
	ReadySeats(room);
	const Match match = *room.Start(0);
	CHECK(room.SetPick(0, Team("GUY", "CDY")) == Refusal::Playing);
	CHECK(room.SetReady(1, false, 0) == Refusal::Playing);
	// A fighter may step out to watch: it keeps its seat until the match is over (and may change its mind).
	CHECK(room.SetRole(1, Role::Watch) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {0, 1, kNoMember, kNoMember}));
	CHECK(room.SetRole(1, Role::Play) == Refusal::None);
	CHECK(room.SetRules(Rules{}) == Refusal::Playing);
	// Those who watch keep changing their own.
	CHECK(room.SetPick(2, Team("GUY", "CDY")) == Refusal::None);
	// A member who comes during the match waits in line and watches the next one.
	CHECK(room.Join(3, "Late", kData) == Refusal::None);
	CHECK(Same(room.Now().table.line, {2, 3}));
	CHECK(!room.Now().match->Watches(3));
	CHECK(Same(Seats(room.Now()), {0, 1, kNoMember, kNoMember}));
	// Only a fighter of the running match reports it.
	CHECK(room.Report(2, match.id, Outcome::Side1) == Refusal::NotInMatch);
	CHECK(room.Report(0, match.id + 1, Outcome::Side1) == Refusal::OtherMatch);
	CHECK(room.Report(1, match.id, Outcome::Side2) == Refusal::None);
	// The second report of the same match is late: it changes nothing.
	CHECK(room.Report(0, match.id, Outcome::Side1) == Refusal::OtherMatch);
	CHECK(room.Now().last == (Result{match.id, Outcome::Side2, {1}}));
}

void WinnerStays() {
	Authority room = Room(3);
	ReadySeats(room);
	const Match match = *room.Start(0);
	CHECK(room.Report(0, match.id, Outcome::Side1) == Refusal::None);
	const State& s = room.Now();
	CHECK(s.phase == Phase::Lobby);
	CHECK(!s.match);
	CHECK(Same(Seats(s), {0, 2, kNoMember, kNoMember}));
	CHECK(Same(s.table.line, {3, 1}));
	CHECK_EQ(s.Find(0)->wins, 1);
	CHECK_EQ(s.Find(0)->streak, 1);
	CHECK_EQ(s.Find(1)->losses, 1);
	CHECK(!s.Find(0)->ready);
	CHECK_EQ(s.table.score[0], 0); // first to 1: the set is over
	// The streak runs on.
	ReadySeats(room);
	CHECK(room.Report(0, room.Start(0)->id, Outcome::Side1) == Refusal::None);
	CHECK_EQ(room.Now().Find(0)->streak, 2);
	CHECK(Same(Seats(room.Now()), {0, 3, kNoMember, kNoMember}));
	CHECK(Same(room.Now().table.line, {1, 2}));
	// With nobody waiting, the loser sits again.
	Authority two = Room(1);
	ReadySeats(two);
	CHECK(two.Report(1, two.Start(0)->id, Outcome::Side2) == Refusal::None);
	CHECK(Same(Seats(two.Now()), {0, 1, kNoMember, kNoMember}));
	CHECK(two.Now().table.line.empty());
}

void OtherRotations() {
	Rules rules;
	rules.rotation = Rotation::LoserStays;
	Authority loser = Room(3);
	CHECK(loser.SetRules(rules) == Refusal::None);
	ReadySeats(loser);
	CHECK(loser.Report(0, loser.Start(0)->id, Outcome::Side1) == Refusal::None);
	CHECK(Same(Seats(loser.Now()), {2, 1, kNoMember, kNoMember}));
	CHECK(Same(loser.Now().table.line, {3, 0}));
	rules.rotation = Rotation::BothRotate;
	Authority both = Room(3);
	CHECK(both.SetRules(rules) == Refusal::None);
	ReadySeats(both);
	CHECK(both.Report(1, both.Start(0)->id, Outcome::Side2) == Refusal::None);
	// Both go to the back, the winner first.
	CHECK(Same(Seats(both.Now()), {2, 3, kNoMember, kNoMember}));
	CHECK(Same(both.Now().table.line, {1, 0}));
}

void SetsAndDraws() {
	Authority room = Room(2);
	Rules rules;
	rules.firstTo = 2;
	CHECK(room.SetRules(rules) == Refusal::None);
	ReadySeats(room);
	CHECK(room.Report(0, room.Start(0)->id, Outcome::Side2) == Refusal::None);
	CHECK_EQ(room.Now().table.score[1], 1);
	CHECK(Same(Seats(room.Now()), {0, 1, kNoMember, kNoMember}));
	ReadySeats(room);
	CHECK(room.Report(0, room.Start(0)->id, Outcome::Draw) == Refusal::None);
	CHECK_EQ(room.Now().table.score[1], 1);
	CHECK(room.Now().last->outcome == Outcome::Draw);
	CHECK(Same(Seats(room.Now()), {0, 1, kNoMember, kNoMember}));
	ReadySeats(room);
	CHECK(room.Report(1, room.Start(0)->id, Outcome::Side2) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {2, 1, kNoMember, kNoMember}));
	CHECK_EQ(room.Now().table.score[1], 0);
	CHECK_EQ(room.Now().matches, 3u);
	// Another set length starts the set again; a stage change does not.
	ReadySeats(room);
	CHECK(room.Report(1, room.Start(0)->id, Outcome::Side1) == Refusal::None);
	CHECK_EQ(room.Now().table.score[0], 1);
	rules.stage = "UWZ";
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK_EQ(room.Now().table.score[0], 1);
	rules.firstTo = 3;
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK_EQ(room.Now().table.score[0], 0);
}

void SessionFails() {
	// The session of a set's second game cannot open: the set, the records, the streaks, the seats and the line stay;
	// the ready flags go, so the host's next start is a new choice; the match id stays used.
	Authority room = Room(3);
	Rules rules;
	rules.firstTo = 2;
	CHECK(room.SetRules(rules) == Refusal::None);
	ReadySeats(room);
	CHECK(room.Report(0, room.Start(0)->id, Outcome::Side1) == Refusal::None);
	ReadySeats(room);
	const Match match = *room.Start(0);
	const State before = room.Now();
	CHECK(room.Report(1, match.id, Outcome::Failed, "  no route\x01 to P1  ") == Refusal::None);
	const State& s = room.Now();
	CHECK(s.phase == Phase::Lobby && !s.match);
	CHECK(s.last == (Result{match.id, Outcome::Failed, {}, "no route to P1"}));
	CHECK(s.table.score == before.table.score);
	CHECK(Same(Seats(s), Seats(before)));
	CHECK(Same(s.table.line, before.table.line));
	CHECK_EQ(s.matches, match.id);
	for (const Member& m : s.members) {
		const Member& was = *before.Find(m.id);
		CHECK(m.wins == was.wins && m.losses == was.losses && m.streak == was.streak);
		CHECK(!m.ready);
	}
	CHECK(room.StartBlocker() == Refusal::NotReady);
	ReadySeats(room);
	CHECK_EQ(room.Start(0)->id, match.id + 1);
	// A reason is always kept, and never longer than the wire carries.
	CHECK_EQ(CleanWhy(""), std::string("the session did not open"));
	CHECK_EQ(CleanWhy(std::string(100, 'x')).size(), kMaxWhyBytes);
}

void LeavingMidMatch() {
	// A fighter leaves: the match is abandoned, the other keeps its seat, the line's front sits.
	Authority room = Room(3);
	ReadySeats(room);
	const Match match = *room.Start(0);
	room.Leave(1);
	const State& s = room.Now();
	CHECK(s.phase == Phase::Lobby);
	CHECK(s.last == (Result{match.id, Outcome::Abandoned, {}}));
	CHECK(Same(Seats(s), {0, 2, kNoMember, kNoMember}));
	CHECK(Same(s.table.line, {3}));
	CHECK(!s.Find(1));
	CHECK_EQ(s.Find(0)->wins, 0);
	// A spectator leaves: the match goes on without it.
	ReadySeats(room);
	const Match next = *room.Start(0);
	CHECK(Same(next.spectators, {3}));
	room.Leave(3);
	CHECK(room.Now().phase == Phase::Playing);
	CHECK(room.Now().match->spectators.empty());
	// Leaving twice, or a member never there, changes nothing.
	const std::uint32_t revision = room.Now().revision;
	room.Leave(3);
	room.Leave(5);
	CHECK_EQ(room.Now().revision, revision);
}

void WatchersAndMismatch() {
	Authority room = Room(3);
	CHECK(room.SetRole(1, Role::Watch) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {0, 2, kNoMember, kNoMember}));
	CHECK(Same(room.Now().table.line, {3}));
	CHECK(room.Join(4, "Other", "patch=sfxt-1;gameplay=ffff;content=2233") == Refusal::None);
	const Member* other = room.Now().Find(4);
	CHECK(!other->compatible);
	CHECK(room.Now().PlaceOf(4) < 0);
	CHECK(room.SetReady(4, false, 0) == Refusal::Differs);
	ReadySeats(room);
	const Match match = *room.Start(0);
	// Everyone but the fighters watches, apart from a member whose data differs (it would desync as a spectator).
	CHECK(Same(match.spectators, {1, 3}));
	CHECK(!match.Watches(4));
	CHECK(room.Report(2, match.id, Outcome::Side1) == Refusal::None);
	// Back to the line: at its end, then a seat when one opens.
	CHECK(room.SetRole(1, Role::Play) == Refusal::None);
	CHECK(Same(room.Now().table.line, {2, 1}));
	CHECK(Same(Seats(room.Now()), {0, 3, kNoMember, kNoMember}));
}

// BETA2-UI: the host steps out of the line like any member. In the lobby its seat goes to the line's front at once;
// stepping out while it fights applies after that match, even when it won (winner stays). The room keeps running
// matches among the others with the host as a spectator, and the host steps back in at the line's end.
void HostStepsOutAndBackIn() {
	Authority lobby = Room(2);
	CHECK(lobby.SetReady(0, true, 0) == Refusal::None);
	CHECK(lobby.SetRole(kHostId, Role::Watch) == Refusal::None);
	CHECK(Same(Seats(lobby.Now()), {2, 1, kNoMember, kNoMember}));
	CHECK(lobby.Now().table.line.empty());
	CHECK(!lobby.Now().Find(kHostId)->ready);
	ReadySeats(lobby);
	const Match watched = *lobby.Start(0);
	CHECK(!watched.Fights(kHostId) && watched.Watches(kHostId));
	CHECK(lobby.Report(1, watched.id, Outcome::Side2) == Refusal::None);
	CHECK(lobby.SetRole(kHostId, Role::Play) == Refusal::None);
	CHECK(Same(lobby.Now().table.line, {kHostId}));

	Authority room = Room(2);
	ReadySeats(room);
	const Match match = *room.Start(0);
	CHECK(room.SetRole(kHostId, Role::Watch) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {0, 1, kNoMember, kNoMember}));
	CHECK(Same(room.Now().table.line, {2}));
	CHECK(room.Now().match->Fights(kHostId));
	// It wins and would stay; it watches instead, and the line's front takes its seat.
	CHECK(room.Report(1, match.id, Outcome::Side1) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {2, 1, kNoMember, kNoMember}));
	CHECK(room.Now().table.line.empty());
	CHECK_EQ(room.Now().Find(kHostId)->wins, 1);
	ReadySeats(room);
	const Match next = *room.Start(0);
	CHECK(Same(next.spectators, {kHostId}));
	CHECK(room.Report(2, next.id, Outcome::Side1) == Refusal::None);
	// Back in: in the line, and seated when the next set's rotation opens a seat.
	CHECK(room.SetRole(kHostId, Role::Play) == Refusal::None);
	CHECK(Same(room.Now().table.line, {kHostId}));
	CHECK(Same(Seats(room.Now()), {2, 1, kNoMember, kNoMember}));
	ReadySeats(room);
	CHECK(room.Report(1, room.Start(0)->id, Outcome::Side1) == Refusal::None);
	CHECK(Same(Seats(room.Now()), {2, kHostId, kNoMember, kNoMember}));
	CHECK(Same(room.Now().table.line, {1}));
}

void PicksAreChecked() {
	Authority room = Room(1);
	CHECK(room.SetPick(1, Team("RYU", "RYU")) == Refusal::BadPick);
	CHECK(room.SetPick(1, Team("ryu", "KEN")) == Refusal::BadPick);
	CHECK(room.SetPick(1, Team("RYUU", "KEN")) == Refusal::BadPick);
	Pick far = Team("RYU", "KEN");
	far.point.costume = kCostumes;
	CHECK(room.SetPick(1, far) == Refusal::BadPick);
	far.point.costume = 0;
	far.partner.colour = kColours;
	CHECK(room.SetPick(1, far) == Refusal::BadPick);
	CHECK(room.SetPick(7, Team("RYU", "KEN")) == Refusal::NotMember);
	// A new pick takes the ready flag down: the others saw another team ready.
	CHECK(room.SetReady(1, true, 0) == Refusal::None);
	CHECK(room.SetPick(1, Team("GKI", "RYU")) == Refusal::None);
	CHECK(!room.Now().Find(1)->ready);
	CHECK_EQ(room.Now().Find(1)->pick.point.chara, std::string("GKI"));
}

void RulesAreChecked() {
	Rules r;
	CHECK(r.Valid());
	r.rounds = 2;
	CHECK(!r.Valid());
	r = {};
	r.timer = 45;
	CHECK(!r.Valid());
	r = {};
	r.stage = "XXX";
	CHECK(!r.Valid());
	r = {};
	r.firstTo = 0;
	CHECK(!r.Valid());
	r.firstTo = kMaxFirstTo + 1;
	CHECK(!r.Valid());
	Authority room = Room(1);
	CHECK(room.SetRules(r) == Refusal::BadRules);
	// New rules take everyone's ready flag down.
	ReadySeats(room);
	r = {};
	r.timer = 0;
	CHECK(room.SetRules(r) == Refusal::None);
	CHECK(room.StartBlocker() == Refusal::NotReady);
	CHECK_EQ(room.Now().rules.timer, 0);
}

void Pairs() {
	Authority room = Room(4);
	Rules rules;
	rules.mode = Mode::Pairs;
	CHECK(room.SetRules(rules) == Refusal::None);
	const State& s = room.Now();
	CHECK(Same(Seats(s), {0, 1, 2, 3}));
	CHECK(Same(s.table.line, {4}));
	ReadySeats(room);
	// P1 (0) and P3 (2) are side 1: one fighter twice is refused.
	CHECK(room.SetPick(2, Team("RYU", "GUY")) == Refusal::None);
	ReadySeats(room);
	CHECK(room.StartBlocker() == Refusal::SameFighter);
	CHECK(room.SetPick(2, Team("CMY", "GUY")) == Refusal::None);
	CHECK(room.SetPick(3, Team("NIN", "KIN")) == Refusal::None);
	ReadySeats(room);
	const Match match = *room.Start(0);
	// Slots: side 1 point P1, partner P3; side 2 point P2, partner P4. One slot per machine, by lowest slot.
	CHECK_EQ(match.slots[0].member, 0);
	CHECK_EQ(match.slots[1].member, 2);
	CHECK_EQ(match.slots[1].fighter.chara, std::string("CMY"));
	CHECK_EQ(match.slots[2].member, 1);
	CHECK_EQ(match.slots[3].member, 3);
	CHECK_EQ(match.slots[3].fighter.chara, std::string("NIN"));
	CHECK_EQ(match.machines.size(), std::size_t(4));
	CHECK(match.machines[0] == (Machine{0, 0x1, 0}));
	CHECK(match.machines[1] == (Machine{2, 0x2, 0}));
	CHECK(match.machines[2] == (Machine{1, 0x4, 0}));
	CHECK(match.machines[3] == (Machine{3, 0x8, 0}));
	CHECK(Same(match.spectators, {4}));
	CHECK_EQ(match.SideOf(2), 0);
	CHECK_EQ(match.SideOf(3), 1);
	// Side 2 wins, winners stay: P1 and P3 go to the back in seat order; the line's front takes P1.
	CHECK(room.Report(3, match.id, Outcome::Side2) == Refusal::None);
	CHECK(Same(Seats(s), {4, 1, 0, 3}));
	CHECK(Same(s.table.line, {2}));
	CHECK_EQ(s.Find(1)->wins, 1);
	CHECK_EQ(s.Find(3)->wins, 1);
	CHECK(s.last->winners == (std::vector<int>{1, 3}));
	// Back to 1v1: P3 and P4 stand at the front of the line, in seat order.
	rules.mode = Mode::Singles;
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK(Same(Seats(s), {4, 1, kNoMember, kNoMember}));
	CHECK(Same(s.table.line, {0, 3, 2}));
	// A 2v2 fighter leaving abandons the match; the line fills the seat.
	rules.mode = Mode::Pairs;
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK(Same(Seats(s), {4, 1, 0, 3}));
	ReadySeats(room);
	CHECK(room.SetPick(4, Team("ELN", "GUY")) == Refusal::None);
	ReadySeats(room);
	CHECK(room.Start(0).has_value());
	room.Leave(3);
	CHECK(s.last->outcome == Outcome::Abandoned);
	CHECK(Same(Seats(s), {4, 1, 0, 2}));
}

void Names() {
	CHECK_EQ(CleanName("  Ryu  main ", 0), std::string("Ryu  main"));
	CHECK_EQ(CleanName("\t\n", 2), std::string("Player 3"));
	CHECK_EQ(CleanName("Caf\xC3\xA9", 1), std::string("Caf"));
	// B3: the one name rule, as xlive's DisplayName: trimmed, printable ASCII, at most 15; "" when nothing is left.
	CHECK_EQ(PlayerName("  Ryu  main "), std::string("Ryu  main"));
	CHECK_EQ(PlayerName("\t \n"), std::string());
	CHECK_EQ(PlayerName("A twenty letter name"), std::string("A twenty letter"));
	CHECK_EQ(PlayerName(" \xC3\xA9" "Chun-Li\x7F "), std::string("Chun-Li"));
}

} // namespace

int main() {
	HostAlone();
	JoinFillsSeatsThenTheLine();
	ReadyAndStartSingles();
	DuringTheMatch();
	WinnerStays();
	OtherRotations();
	SetsAndDraws();
	SessionFails();
	LeavingMidMatch();
	WatchersAndMismatch();
	HostStepsOutAndBackIn();
	PicksAreChecked();
	RulesAreChecked();
	Pairs();
	Names();
	std::puts("room model: ok");
	return 0;
}
