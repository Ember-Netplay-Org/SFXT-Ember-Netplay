// The room's pairing of the game's Endless lobby (LobbyPairing.hxx, BUILD_PLAN 2V2): the `lobby player` line, the game's
// queue fill (C 0xBAD270) as plain code, the room host's matchup in 1v1 and 2v2 (the points alone until the lobby has
// their teams), its requeue when the lobby's matchup is not the room's, a 2v2 point's Form Team with the room's partner,
// the partner's Yes on the request box (never the pad's Confirm: its default is No), a point's OK on a refusal and its
// count, the Ready gate, a watcher's quiet, and
// SFXT_BOT_IDLE's battle list (net/BotIdle.hxx).
#include <cstdint>
#include <string>
#include <vector>

#include "LobbyPairing.hxx"
#include "net/BotIdle.hxx"
#include "test_support.hxx"

using namespace sfxt::lobby;

namespace {

bool HasNote(const std::vector<std::string>& notes, const std::string& part) {
	for (const std::string& n : notes)
		if (n.find(part) != std::string::npos) return true;
	return false;
}

// Players of seats 0..3 in the lobby's session.
constexpr uint32_t kP0 = 0x00010001, kP1 = 0x00020002, kP2 = 0x00030003, kP3 = 0x00040004;

QueueRecord Rec(uint32_t id, uint32_t partner = kNoPlayer) {
	QueueRecord r;
	r.id = id;
	r.partner = partner;
	r.phase = 1;
	return r;
}

// Seat `self` with every other seat's player said.
Pairing Seated(int self, int members = 4) {
	Pairing p;
	p.SetSelf(self);
	const uint32_t ids[] = {kP0, kP1, kP2, kP3};
	for (int seat = 0; seat < members; ++seat)
		if (seat != self) p.OnPlayer(seat, ids[seat]);
	p.TakeOwnChanged(ids[self]);
	p.TakeNotes();
	return p;
}

PairingView Lobby(uint32_t self, Matchup matchup, std::vector<QueueRecord> queue) {
	PairingView v;
	v.running = true;
	v.self = self;
	v.matchup = matchup;
	v.queue = std::move(queue);
	return v;
}

const Lineup kSingles{false, {0, -1, 2, -1}}; // P1 seat 0 against P2 seat 2 (seat 1 waits)
const Lineup kPairs{true, {0, 2, 1, 3}};      // P1 0 and P3 2 against P2 1 and P4 3

void Lines() {
	CHECK_EQ(LobbyPlayerLine(0x00ab12cd), std::string("lobby player 00ab12cd"));
	CHECK(LobbyPlayerOf("lobby player 00ab12cd") == 0x00ab12cdu);
	CHECK(LobbyPlayerOf("lobby player 7") == 7u);
	CHECK(LobbyPlayerOf("lobby player ABCDEF01") == 0xABCDEF01u);
	CHECK(!LobbyPlayerOf("lobby player "));
	CHECK(!LobbyPlayerOf("lobby player 123456789")); // more than 8 digits
	CHECK(!LobbyPlayerOf("lobby player 12g4"));
	CHECK(!LobbyPlayerOf("lobby player ffffffff")); // nobody
	CHECK(!LobbyPlayerOf("lobby here"));
	CHECK(!LobbyPlayerOf("lobby players 1"));
}

void GamesQueueFill() {
	// The first two units in queue order.
	CHECK(QueueFill({Rec(kP0), Rec(kP1), Rec(kP2)}) == (Matchup{kP0, kNoPlayer, kP1, kNoPlayer}));
	// A busy record is passed by.
	std::vector<QueueRecord> q = {Rec(kP0), Rec(kP1), Rec(kP2)};
	q[0].busy = 1;
	CHECK(QueueFill(q) == (Matchup{kP1, kNoPlayer, kP2, kNoPlayer}));
	// A team: its partner's record follows and is taken as read.
	CHECK(QueueFill({Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)}) == (Matchup{kP0, kP2, kP1, kNoPlayer}));
	CHECK(QueueFill({Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1, kP3), Rec(kP3, kP1)}) == (Matchup{kP0, kP2, kP1, kP3}));
	// One member: one side.
	CHECK(QueueFill({Rec(kP0)}) == (Matchup{kP0, kNoPlayer, kNoPlayer, kNoPlayer}));
	CHECK(QueueFill({}) == kNoMatchup);
	CHECK_EQ(DescribeMatchup(Matchup{kP0, kNoPlayer, kP1, kNoPlayer}), std::string("{00010001,-} vs {00020002,-}"));
}

void HostPairsTheRoomsNextPair() {
	Pairing host = Seated(0, 3);
	const std::vector<QueueRecord> queue = {Rec(kP0), Rec(kP1), Rec(kP2)};
	std::string why;
	CHECK(!host.Wanted(queue, &why));
	CHECK_EQ(why, std::string("the room runs no match"));
	host.SetLineup(kSingles);
	CHECK(HasNote(host.TakeNotes(), "the room's match is 1v1 seats 0 vs 2 (this machine pairs it)"));
	// Seat 1 waits in the line: the game's fill would pair 0 and 1, the room's is 0 and 2.
	CHECK(QueueFill(queue) == (Matchup{kP0, kNoPlayer, kP1, kNoPlayer}));
	CHECK(host.Wanted(queue) == (Matchup{kP0, kNoPlayer, kP2, kNoPlayer}));
	// The order of the queue does not matter: the room's P1 is side 1.
	CHECK(host.Wanted({Rec(kP2), Rec(kP1), Rec(kP0)}) == (Matchup{kP0, kNoPlayer, kP2, kNoPlayer}));
	// Not the room's host: the game's own fill stands.
	Pairing guest = Seated(1, 3);
	guest.SetLineup(kSingles);
	CHECK(!guest.Wanted(queue, &why));
	CHECK_EQ(why, std::string("not the room's host"));
	// A fighter that has not said its id, one not in the queue, one busy: the game's fill.
	Pairing early;
	early.SetSelf(0);
	early.TakeOwnChanged(kP0);
	early.SetLineup(kSingles);
	CHECK(!early.Wanted(queue, &why));
	CHECK_EQ(why, std::string("seat 2 has not said its player id"));
	CHECK(!host.Wanted({Rec(kP0), Rec(kP1)}, &why));
	CHECK(why.find("seat 2 (player 00030003) is not in the lobby's queue") != std::string::npos);
	std::vector<QueueRecord> busy = queue;
	busy[2].busy = 1;
	CHECK(!host.Wanted(busy, &why));
	CHECK(why.find("is busy in the lobby") != std::string::npos);
	// A member gone: its id is forgotten.
	host.OnMemberGone(2);
	CHECK(!host.Wanted(queue, &why));
	host.OnPlayer(2, kP2);
	CHECK(host.SeatOf(kP2) == 2 && host.IdOf(0) == kP0 && host.SeatOf(0x1234) == -1);
	// 1v1 is Ready at once (the pair the room's, the rest not Ready).
	CHECK(host.ReadyAllowed(Lobby(kP0, kNoMatchup, queue)));
}

void HostRequeuesWhenTheMatchupIsStale() {
	Pairing host = Seated(0, 3);
	host.SetLineup(kSingles);
	host.TakeNotes();
	const std::vector<QueueRecord> queue = {Rec(kP0), Rec(kP1), Rec(kP2)};
	// The lobby still has the game's pair (the room's match came after the last fill).
	PairingView v = Lobby(kP0, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, queue);
	CHECK(host.Frame(v, 1000).kind == PairingAction::Kind::None);
	CHECK(host.Frame(v, 3999).kind == PairingAction::Kind::None); // 2999 ms since the first look
	const PairingAction a = host.Frame(v, 4100);
	CHECK(a.kind == PairingAction::Kind::Requeue && a.id == kP1); // the first one outside the room's match
	CHECK(HasNote(host.TakeNotes(), "to the back of the queue, so the queue fill runs again"));
	CHECK(host.Frame(v, 9000).kind == PairingAction::Kind::None); // at most every 5 s
	CHECK(host.Frame(v, 9200).kind == PairingAction::Kind::Requeue);
	// The fill ran: the matchup is the room's, nothing more.
	v.matchup = Matchup{kP0, kNoPlayer, kP2, kNoPlayer};
	CHECK(host.Frame(v, 20000).kind == PairingAction::Kind::None);
	CHECK(HasNote(host.TakeNotes(), "the lobby's matchup is the room's {00010001,-} vs {00030003,-}"));
	// A team request running: no requeue under it.
	v.matchup = Matchup{kP0, kNoPlayer, kP1, kNoPlayer};
	v.queue[1].pending = kP2;
	for (uint32_t t = 30000; t < 50000; t += 1000) CHECK(host.Frame(v, t).kind == PairingAction::Kind::None);
	// The lobby not running, or no match: nothing.
	v.queue[1].pending = kNoPlayer;
	v.running = false;
	CHECK(host.Frame(v, 60000).kind == PairingAction::Kind::None);
	host.SetLineup(std::nullopt);
	v.running = true;
	CHECK(host.Frame(v, 70000).kind == PairingAction::Kind::None);
}

void TwoVersusTwoTeams() {
	// The host's matchup: the points alone, then each side's partner once their team is in the queue.
	Pairing host = Seated(0);
	host.SetLineup(kPairs);
	CHECK(HasNote(host.TakeNotes(), "2v2 seats 0+2 vs 1+3"));
	std::vector<QueueRecord> queue = {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)};
	CHECK(host.Wanted(queue) == (Matchup{kP0, kNoPlayer, kP1, kNoPlayer}));
	queue = {Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)};
	CHECK(host.Wanted(queue) == (Matchup{kP0, kP2, kP1, kNoPlayer}));
	queue = {Rec(kP1, kP3), Rec(kP3, kP1), Rec(kP0, kP2), Rec(kP2, kP0)};
	CHECK(host.Wanted(queue) == (Matchup{kP0, kP2, kP1, kP3})); // the room's sides, whatever the queue's order
	// A half team (only one record says it) is no team.
	queue = {Rec(kP0, kP2), Rec(kP2), Rec(kP1), Rec(kP3)};
	CHECK(host.Wanted(queue) == (Matchup{kP0, kNoPlayer, kP1, kNoPlayer}));

	// Seat 0 is side 1's point: Form Team with seat 2 once it is in the matchup alone.
	Pairing& point = host;
	queue = {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)};
	PairingView v = Lobby(kP0, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, queue);
	CHECK(!point.ReadyAllowed(v)); // not before the teams: the lobby would start the points alone
	PairingAction a = point.Frame(v, 1000);
	CHECK(a.kind == PairingAction::Kind::FormTeam && a.id == kP2);
	CHECK(HasNote(point.TakeNotes(), "Form Team with seat 2 (player 00030003), the room's partner"));
	// The request runs (the event's +0xB8 holds the target): nothing, and no second request.
	v.requestWith = kP2;
	v.queue[0].pending = kP2;
	CHECK(point.Frame(v, 2000).kind == PairingAction::Kind::None);
	// Refused: its box (handle 0x77) is up and idle, the request gone: OK, after the box settled.
	v.requestWith = kNoPlayer;
	v.queue[0].pending = kNoPlayer;
	v.requestBox = v.boxHandle = 0x77;
	v.boxTakesInput = true;
	CHECK(point.Frame(v, 3000).kind == PairingAction::Kind::None);
	a = point.Frame(v, 3600);
	CHECK(a.kind == PairingAction::Kind::Confirm && a.id == 0x77u);
	{
		const std::vector<std::string> notes = point.TakeNotes();
		CHECK(HasNote(notes, "the team request was refused (ID_DLG_NOB_0208, refusal 1): seat 2 (player 00030003)"));
		CHECK(HasNote(notes, "OK on the team box (handle 0x77, press 1): the request was not taken"));
		CHECK(!HasNote(notes, "FAILED"));
	}
	// The box gone: Form Team again, but not sooner than 5 s after the last.
	v.boxTakesInput = false;
	v.boxHandle = 0;
	CHECK(point.Frame(v, 5900).kind == PairingAction::Kind::None);
	a = point.Frame(v, 6100);
	CHECK(a.kind == PairingAction::Kind::FormTeam && a.id == kP2);
	// Taken: the team is in the queue. No more requests; the host's matchup gets the partner.
	v.queue = {Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)};
	v.requestBox = 0;
	CHECK(point.Frame(v, 20000).kind == PairingAction::Kind::None);
	CHECK(HasNote(point.TakeNotes(), "team with seat 2 (player 00030003) formed"));
	// Still the points' matchup on the lobby: the host requeues (its matchup is stale), no Form Team.
	CHECK(point.Frame(v, 24000).kind == PairingAction::Kind::Requeue);
	// The other side forms too: the lobby's matchup is both teams, so the four may be Ready (sides either way round).
	v.matchup = Matchup{kP0, kP2, kP1, kNoPlayer};
	CHECK(!point.ReadyAllowed(v));
	v.matchup = Matchup{kP1, kP3, kP2, kP0};
	CHECK(point.ReadyAllowed(v));
	CHECK(HasNote(point.TakeNotes(), "is the room's two teams: Ready"));
	v.matchup = Matchup{kP0, kP1, kP2, kP3}; // other teams: no Ready
	CHECK(!point.ReadyAllowed(v));

	// A point that is not in the matchup, or whose side is full already, or a partner already teamed: no Form Team.
	Pairing other = Seated(1);
	other.SetLineup(kPairs);
	PairingView w = Lobby(kP1, Matchup{kP0, kNoPlayer, kP2, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	CHECK(other.Frame(w, 1000).kind == PairingAction::Kind::None); // seat 1 not in the matchup
	w.matchup = Matchup{kP0, kNoPlayer, kP1, kP2};
	CHECK(other.Frame(w, 2000).kind == PairingAction::Kind::None); // its side has two
	w.matchup = Matchup{kP0, kNoPlayer, kP1, kNoPlayer};
	w.queue[3].partner = kP0;
	CHECK(other.Frame(w, 3000).kind == PairingAction::Kind::None); // seat 3 teamed with someone else
	w.queue[3].partner = kNoPlayer;
	w.queue[3].phase = 0;
	CHECK(other.Frame(w, 4000).kind == PairingAction::Kind::None); // seat 3 not in the lobby yet
	w.queue[3].phase = 1;
	a = other.Frame(w, 5000);
	CHECK(a.kind == PairingAction::Kind::FormTeam && a.id == kP3);
}

// The runs of 2026-11-10 (testpc-4-2v2, all four): every point's NOB_0207 was answered by a NOB_0208 (refused), because
// the partner pressed Confirm on NOB_0209, whose default button is No. A point says each refusal and, from the third,
// that the 2v2 cannot start; it keeps asking.
void PointSaysItsRequestIsRefused() {
	Pairing point = Seated(0);
	point.SetLineup(kPairs);
	point.TakeNotes();
	PairingView v = Lobby(kP0, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	uint32_t t = 1000;
	uint32_t handle = 0x10;
	for (int refusal = 1; refusal <= 4; ++refusal) {
		// Form Team (the host's matchup is the room's: no requeue in between).
		PairingAction a = point.Frame(v, t);
		CHECK(a.kind == PairingAction::Kind::FormTeam && a.id == kP2);
		// Refused: the refusal box up; the same box seen over several frames counts once.
		v.requestBox = v.boxHandle = handle;
		v.boxTakesInput = true;
		CHECK(point.Frame(v, t + 100).kind == PairingAction::Kind::None);
		CHECK(point.Frame(v, t + 700).kind == PairingAction::Kind::Confirm);
		CHECK(point.Frame(v, t + 800).kind == PairingAction::Kind::None);
		const std::vector<std::string> notes = point.TakeNotes();
		CHECK(HasNote(notes, "refusal " + std::to_string(refusal) + "): seat 2 (player 00030003) answered No (msg 9 with -1"));
		CHECK(HasNote(notes, "FAILED: seat 2 (player 00030003) refused the team 3 times") == (refusal == Pairing::kRefusalsFailed));
		// The box closed by the OK: asked again after 5 s.
		v.requestBox = v.boxHandle = 0;
		v.boxTakesInput = false;
		t += Pairing::kRequestEveryMs;
		handle += 2;
	}
	// The partner gone from the queue with its request: the refusal says it left.
	v.queue = {Rec(kP0), Rec(kP1), Rec(kP3)};
	CHECK(point.Frame(v, t).kind == PairingAction::Kind::None); // no partner record: no Form Team
	v.requestBox = v.boxHandle = handle;
	v.boxTakesInput = true;
	point.Frame(v, t + 100);
	CHECK(HasNote(point.TakeNotes(), "refusal 5): seat 2 (player 00030003) left the lobby (0xAA9D60)"));
	v.requestBox = v.boxHandle = 0;
	v.boxTakesInput = false;
	t += Pairing::kRequestEveryMs;
	// The team formed after all: no more requests, the count starts again with the next match.
	v.queue = {Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)};
	CHECK(point.Frame(v, t).kind != PairingAction::Kind::FormTeam);
	CHECK(HasNote(point.TakeNotes(), "team with seat 2 (player 00030003) formed"));
}

void PartnerAnswersYesToItsPointsRequest() {
	Pairing partner = Seated(2);
	partner.SetLineup(kPairs);
	partner.TakeNotes();
	PairingView v = Lobby(kP2, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	// Nothing until the room's point asks.
	CHECK(partner.Frame(v, 1000).kind == PairingAction::Kind::None);
	// Someone else asks: left to the player.
	v.requestWith = kP1;
	v.requestBox = v.boxHandle = 0x42;
	v.boxTakesInput = true;
	CHECK(partner.Frame(v, 2000).kind == PairingAction::Kind::None);
	CHECK(partner.Frame(v, 9000).kind == PairingAction::Kind::None);
	// The room's point asks: its box (default No), once idle for 500 ms, is answered Yes (never a Confirm, which would
	// take its default), again every 1.5 s while it stays up, three at most.
	v.requestWith = kP0;
	v.requestBox = v.boxHandle = 0x43;
	v.boxDefault = 1;
	CHECK(partner.Frame(v, 10000).kind == PairingAction::Kind::None);
	CHECK(partner.Frame(v, 10499).kind == PairingAction::Kind::None);
	PairingAction a = partner.Frame(v, 10600);
	CHECK(a.kind == PairingAction::Kind::Accept && a.id == 0x43u);
	CHECK(HasNote(partner.TakeNotes(),
	              "Yes on the team box (handle 0x43, try 1): the room's point (seat 0, player 00010001) asks for this team (the box's default: No)"));
	CHECK(partner.Frame(v, 11000).kind == PairingAction::Kind::None);
	CHECK(partner.Frame(v, 12200).kind == PairingAction::Kind::Accept);
	CHECK(partner.Frame(v, 13800).kind == PairingAction::Kind::Accept);
	CHECK(HasNote(partner.TakeNotes(), "the team box (handle 0x43) is still up after 3 tries: left to the player"));
	CHECK(partner.Frame(v, 15000).kind == PairingAction::Kind::None);
	// No Confirm at any time from a partner.
	for (uint32_t t = 15000; t < 20000; t += 100) CHECK(partner.Frame(v, t).kind != PairingAction::Kind::Confirm);
	// The box gone and no team 10 s after the first Yes: said once.
	v.requestWith = kNoPlayer;
	v.requestBox = v.boxHandle = 0;
	v.boxTakesInput = false;
	CHECK(partner.Frame(v, 20599).kind == PairingAction::Kind::None);
	CHECK(!HasNote(partner.TakeNotes(), "FAILED"));
	CHECK(partner.Frame(v, 20600).kind == PairingAction::Kind::None);
	CHECK(HasNote(partner.TakeNotes(), "FAILED: Yes to the room's point (seat 0, player 00010001) 10 s ago and still no team"));
	CHECK(partner.Frame(v, 30000).kind == PairingAction::Kind::None);
	CHECK(!HasNote(partner.TakeNotes(), "FAILED"));
	// The team in the queue: said once, nothing more.
	v.queue = {Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)};
	CHECK(partner.Frame(v, 31000).kind == PairingAction::Kind::None);
	CHECK(HasNote(partner.TakeNotes(), "team with seat 0 (player 00010001) formed"));
	v.queue = {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)};

	// A Yes that the lobby takes: the box goes, the team comes, no failure.
	Pairing quick = Seated(2);
	quick.SetLineup(kPairs);
	quick.TakeNotes();
	PairingView q = Lobby(kP2, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	q.requestWith = kP0;
	q.requestBox = q.boxHandle = 0x50;
	q.boxTakesInput = true;
	CHECK(quick.Frame(q, 1000).kind == PairingAction::Kind::None);
	CHECK(quick.Frame(q, 1600).kind == PairingAction::Kind::Accept);
	CHECK(HasNote(quick.TakeNotes(), "(the box's default: unread)"));
	q.requestWith = kNoPlayer;
	q.requestBox = q.boxHandle = 0;
	q.boxTakesInput = false;
	q.queue = {Rec(kP0, kP2), Rec(kP2, kP0), Rec(kP1), Rec(kP3)};
	for (uint32_t t = 2000; t < 30000; t += 1000) CHECK(quick.Frame(q, t).kind == PairingAction::Kind::None);
	const std::vector<std::string> notes = quick.TakeNotes();
	CHECK(HasNote(notes, "team with seat 0 (player 00010001) formed"));
	CHECK(!HasNote(notes, "FAILED"));
	v.requestWith = kP0;
	v.boxTakesInput = true;
	// Another box that does not read the pads, or a box with another handle: no press.
	v.requestBox = 0x44;
	v.boxHandle = 0x45;
	CHECK(partner.Frame(v, 30000).kind == PairingAction::Kind::None);
	v.boxHandle = 0x44;
	v.boxTakesInput = false;
	CHECK(partner.Frame(v, 31000).kind == PairingAction::Kind::None);
	// A partner never forms a team itself.
	v = Lobby(kP2, Matchup{kP2, kNoPlayer, kP1, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	for (uint32_t t = 40000; t < 60000; t += 1000) CHECK(partner.Frame(v, t).kind == PairingAction::Kind::None);
}

void WatcherDoesNothing() {
	Pairing watcher = Seated(3);
	watcher.SetLineup(kSingles); // 1v1 of seats 0 and 2: seat 3 watches
	PairingView v = Lobby(kP3, Matchup{kP0, kNoPlayer, kP1, kNoPlayer}, {Rec(kP0), Rec(kP1), Rec(kP2), Rec(kP3)});
	v.requestWith = kP0;
	v.requestBox = v.boxHandle = 9;
	v.boxTakesInput = true;
	for (uint32_t t = 1000; t < 30000; t += 500) CHECK(watcher.Frame(v, t).kind == PairingAction::Kind::None);
	CHECK(watcher.ReadyAllowed(v));
	// Its own id said once it is known, not again for the same one.
	Pairing fresh;
	fresh.SetSelf(3);
	CHECK(!fresh.TakeOwnChanged(kNoPlayer));
	CHECK(fresh.TakeOwnChanged(kP3));
	CHECK(!fresh.TakeOwnChanged(kP3));
	CHECK(fresh.IdOf(3) == kP3);
	// Its own seat's line is not taken from a peer.
	fresh.OnPlayer(3, kP0);
	CHECK(fresh.IdOf(3) == kP3);
	fresh.OnPlayer(7, kP0); // no such seat
	CHECK(fresh.SeatOf(kP0) == -1);
}

void BotIdleList() {
	using sfxt::net::BotIdles;
	CHECK(!BotIdles(nullptr, 1));
	CHECK(!BotIdles("", 1));
	CHECK(BotIdles("2", 2));
	CHECK(!BotIdles("2", 1));
	CHECK(!BotIdles("2", 12));
	CHECK(BotIdles("1,3", 3));
	CHECK(BotIdles(" 1 , 3 ", 1));
	CHECK(!BotIdles("1,x,3", 2));
	CHECK(BotIdles("x,3", 3));
	CHECK(!BotIdles("3", 0));
	CHECK(!BotIdles("-1", 1));
}

} // namespace

int main() {
	Lines();
	GamesQueueFill();
	HostPairsTheRoomsNextPair();
	HostRequeuesWhenTheMatchupIsStale();
	TwoVersusTwoTeams();
	PointSaysItsRequestIsRefused();
	PartnerAnswersYesToItsPointsRequest();
	WatcherDoesNothing();
	BotIdleList();
	std::puts("SfxtLobbyPairing: all passed");
	return 0;
}
