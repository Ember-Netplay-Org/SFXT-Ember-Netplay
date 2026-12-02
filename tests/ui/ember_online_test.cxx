// SF4 Ember's Online Play UI over SFxT's room (src/sfxt/ui/EmberOnline.cxx): the rules both ways, one machine's room as
// Ember's room board reads it (2, 3 and 4 members at a 1v1 table, four humans at a 2v2 table, a match running), the
// members of a room without its host's state, the public list, and what the shell's presses ask of the room and of
// the sidecar (host, join by code, public join and create, queue, watch, ready, the table's rules, leave).
#include "ui/EmberOnline.hxx"
#include "ui/Cursor.hxx"
#include "room/RoomProtocol.hxx"
#include "test_support.hxx"

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace sfxt;
namespace E = sf4e::room;
namespace np = sf4e::netplay;
using ember::Online;
using native::Effect;
using native::Inputs;
using sf4e::ui::ShellAction;

namespace {

const char* const kVersion = "1-0badf00d";

EmberNetMember Member(int seat, const char* name, int rttMs = 40) {
	EmberNetMember m{};
	m.seat = seat;
	m.gen = 1;
	m.up = 1;
	m.rttMs = rttMs;
	strncpy_s(m.name, name, _TRUNCATE);
	return m;
}

// Seat `self` among `names` (seat = index), or not seated with none.
Inputs Bridge(int self, const std::vector<const char*>& names) {
	Inputs in;
	in.version = kVersion;
	in.ticket = "7K3M0X1RT9PZ";
	for (std::size_t i = 0; i < names.size(); ++i) in.members.push_back(Member(static_cast<int>(i), names[i]));
	if (self >= 0) { in.seated = true; in.self = in.members[self]; }
	return in;
}

ShellAction Command(np::CommandKind kind, std::string invitation = {}) {
	ShellAction a;
	a.command.kind = kind;
	a.command.invitation = std::move(invitation);
	return a;
}
ShellAction RoomAsk(E::ActionKind kind) {
	ShellAction a = Command(np::CommandKind::RoomAction);
	a.roomAction.kind = kind;
	return a;
}
ShellAction Public(np::tournament::Command::Op op, std::string roomId = {}, std::uint64_t request = 7) {
	ShellAction a;
	a.tournament.op = op;
	a.tournament.bridgeId = ember::kService;
	a.tournament.roomId = std::move(roomId);
	a.tournament.request = request;
	return a;
}

// A host and its guests on an in-memory bridge (machine i at seat i), every line delivered in send order.
struct Room {
	std::map<int, room::Client> machines;
	std::vector<room::Peer> Peers() const {
		std::vector<room::Peer> peers;
		for (const auto& [seat, c] : machines) peers.push_back({seat, 1, true, 40, "seat" + std::to_string(seat)});
		return peers;
	}
	void Run() {
		for (auto& [seat, c] : machines) c.OnMembers(0, seat, Peers());
		for (bool moved = true; moved;) {
			moved = false;
			for (auto& [seat, c] : machines)
				for (const room::Send& s : c.TakeSends()) {
					moved = true;
					for (auto& [to, other] : machines)
						if (to != seat && (s.to < 0 || s.to == to)) CHECK(other.OnLine(seat, s.line));
				}
		}
	}
	room::Client& Host() { return machines.at(0); }
};
Room Members(int count) {
	Room r;
	const char* names[] = {"FRaccie", "Akira", "Kazuya", "Chun-Li"};
	r.machines.emplace(0, room::Client::Host(names[0], kVersion));
	for (int i = 1; i < count; ++i) r.machines.emplace(i, room::Client::Guest(names[i], kVersion));
	// A team each, so a 2v2 side never has one fighter twice (ember::Online's SeatPick does the same).
	const char* const points[] = {"RYU", "KAZ", "GKI", "NIN"};
	r.Run();
	for (auto& [seat, c] : r.machines) c.SetPick({{points[seat], 0, 0}, {"KEN", 0, 0}});
	r.Run();
	return r;
}

void RulesBothWays() {
	room::Rules r;
	r.rounds = 5;
	r.timer = 0;
	r.firstTo = 3;
	r.rotation = room::Rotation::LoserStays;
	r.mode = room::Mode::Pairs;
	const E::Rules t = ember::TableRules(r);
	CHECK(t.format == E::SetFormat::Ft3);
	CHECK(t.rotation == E::RotationMode::LoserStays);
	CHECK_EQ(int(t.roundCount), 5);
	CHECK_EQ(int(t.roundTime), 9999); // Ember's no time limit
	CHECK(t.teams && !t.editionSelect && !t.instantRematch);
	CHECK(t.Valid());
	CHECK(ember::RoomRules(t, room::Rules{}) == r);
	// What SFxT has no value for keeps the room's: no set length, 7 rounds, 300 s.
	E::Rules odd = t;
	odd.format = E::SetFormat::Unlimited;
	odd.roundCount = 7;
	odd.roundTime = 300;
	odd.teams = false;
	const room::Rules back = ember::RoomRules(odd, r);
	CHECK_EQ(back.firstTo, 3);
	CHECK_EQ(back.rounds, 5);
	CHECK_EQ(back.timer, 0);
	CHECK(back.mode == room::Mode::Singles);
}

void TwoThreeFourAtOneTable() {
	// Two: both seated, P1 the host.
	Room two = Members(2);
	E::Snapshot s = ember::SnapshotOf(*two.Host().Room(), 1);
	CHECK_EQ(s.members.size(), std::size_t(2));
	CHECK_EQ(s.localMember, E::MemberId(2));
	CHECK_EQ(s.host, E::MemberId(1));
	CHECK_EQ(int(s.tableCount), 1);
	CHECK_EQ(s.tables[0].p1, E::MemberId(1));
	CHECK_EQ(s.tables[0].p2, E::MemberId(2));
	CHECK(s.tables[0].queue.empty());
	CHECK(s.tables[0].phase == E::TablePhase::Waiting);
	CHECK(s.members[1].status == E::MemberStatus::Seated && s.members[1].table == 0 && s.members[1].seat == 1);
	CHECK_EQ(s.name, std::string("FRaccie's room"));
	// Three: the third queues (winner stays feeds the table from it).
	Room three = Members(3);
	three.machines.at(1).SetReady(true, 0);
	three.Run();
	s = ember::SnapshotOf(*three.Host().Room(), 2);
	CHECK_EQ(s.tables[0].queue.size(), std::size_t(1));
	CHECK_EQ(s.tables[0].queue[0], E::MemberId(3));
	CHECK(s.members[2].status == E::MemberStatus::Queued);
	CHECK(!s.tables[0].ready[0] && s.tables[0].ready[1]);
	CHECK(s.members[1].status == E::MemberStatus::Ready);
	// Four at a 1v1 table: two in the queue, in order; one who only watches leaves it.
	Room four = Members(4);
	four.machines.at(3).SetRole(room::Role::Watch);
	four.Run();
	s = ember::SnapshotOf(*four.Host().Room(), 0);
	CHECK_EQ(s.tables[0].queue.size(), std::size_t(1));
	CHECK(s.members[3].status == E::MemberStatus::Watching);
	CHECK_EQ(s.tables[0].spectators.size(), std::size_t(1));
	CHECK(s.tables[0].partners[0] == 0 && s.tables[0].partners[1] == 0);
}

void FourHumansAtTwoVersusTwo() {
	Room r = Members(4);
	room::Rules pairs = r.Host().Room()->rules;
	pairs.mode = room::Mode::Pairs;
	r.Host().SetRules(pairs);
	r.Run();
	E::Snapshot s = ember::SnapshotOf(*r.Host().Room(), 2);
	const E::Table& t = s.tables[0];
	CHECK(t.rules.teams);
	CHECK(t.queue.empty());
	// P1 and P3 against P2 and P4: P3 and P4 beside them as partners, on their side's seat.
	CHECK_EQ(t.p1, E::MemberId(1));
	CHECK_EQ(t.p2, E::MemberId(2));
	CHECK_EQ(t.partners[0], E::MemberId(3));
	CHECK_EQ(t.partners[1], E::MemberId(4));
	CHECK(s.members[2].table == 0 && s.members[2].seat == 0);
	CHECK(s.members[3].table == 0 && s.members[3].seat == 1);
	// A side is ready when both its players are.
	for (int seat : {0, 2, 1}) r.machines.at(seat).SetReady(true, 0);
	r.Run();
	s = ember::SnapshotOf(*r.Host().Room(), 0);
	CHECK(s.tables[0].ready[0] && !s.tables[0].ready[1]);
	CHECK(s.tables[0].phase == E::TablePhase::Waiting);
	r.machines.at(3).SetReady(true, 0);
	r.Run();
	CHECK(ember::SnapshotOf(*r.Host().Room(), 0).tables[0].phase == E::TablePhase::Ready);
	// Started, everyone fights: nobody watches.
	CHECK(r.Host().Start(1));
	r.Run();
	s = ember::SnapshotOf(*r.machines.at(1).Room(), 1);
	CHECK(s.tables[0].phase == E::TablePhase::Playing);
	CHECK(s.members[1].status == E::MemberStatus::Playing && s.members[3].status == E::MemberStatus::Playing);
	CHECK(s.tables[0].spectators.empty());
}

void MatchAndRotation() {
	Room r = Members(3);
	for (int seat : {0, 1}) r.machines.at(seat).SetReady(true, 0);
	r.Run();
	CHECK(r.Host().Start(5));
	r.Run();
	E::Snapshot s = ember::SnapshotOf(*r.machines.at(2).Room(), 2);
	CHECK(s.tables[0].phase == E::TablePhase::Playing);
	CHECK(s.members[2].status == E::MemberStatus::Queued);
	// The line watches the match.
	CHECK_EQ(s.tables[0].spectators.size(), std::size_t(1));
	CHECK_EQ(s.tables[0].spectators[0], E::MemberId(3));
	// P2 wins a first to 1: winner stays, P1 goes to the back, the third sits.
	r.machines.at(1).Report(r.Host().Room()->matches, room::Outcome::Side2);
	r.Run();
	s = ember::SnapshotOf(*r.Host().Room(), 0);
	CHECK(s.tables[0].phase == E::TablePhase::Waiting);
	const bool akiraStays = s.tables[0].p1 == 2 || s.tables[0].p2 == 2;
	CHECK(akiraStays);
	CHECK(s.tables[0].p1 == 3 || s.tables[0].p2 == 3);
	CHECK_EQ(s.tables[0].queue.size(), std::size_t(1));
	CHECK_EQ(s.tables[0].queue[0], E::MemberId(1));
	CHECK_EQ(s.tables[0].streakHolder, E::MemberId(2));
	CHECK_EQ(s.members[1].setsWon, std::uint16_t(1));
}

void PresenceAndPublicList() {
	const E::Snapshot p = ember::PresenceOf(Bridge(1, {"FRaccie", "Akira", "Kazuya"}), 0);
	CHECK_EQ(p.members.size(), std::size_t(3));
	CHECK(p.members[0].host && !p.members[1].host);
	CHECK_EQ(p.localMember, E::MemberId(2));
	CHECK(p.tables[0].p1 == 0 && p.tables[0].queue.empty());
	CHECK_EQ(p.name, std::string("FRaccie's room"));
	const std::vector<ui::ListedRoom> listed = {{"AAA", "Akira", kVersion, 1, 6}, {"BBB", "Old", "0-0", 2, 6}, {"CCC", "Full", kVersion, 6, 6}};
	const auto rooms = ember::PublicRoomsOf(listed, kVersion);
	CHECK_EQ(rooms.size(), std::size_t(3));
	CHECK(rooms[0].Joinable() && rooms[0].id == "AAA" && rooms[0].hostName == "Akira");
	CHECK(rooms[1].locked);
	CHECK(rooms[2].Full());
}

void HostThenLeave() {
	Online online;
	Inputs home = Bridge(-1, {});
	const auto& idle = online.View(home);
	CHECK(idle.session.room == np::RoomState::Idle);
	CHECK(idle.canOpenRoom && idle.canEditPreferences && idle.tableTeams);
	CHECK(idle.Hides("training") && idle.Hides("edition") && idle.Hides("ultra") && !idle.FighterSelect());
	CHECK(!idle.Hides("settings") && !idle.Hides("public-rooms") && !idle.Hides("ready") && !idle.Hides("options") && !idle.Hides("teams"));
	// BETA5: no controller rows whose bindings would be dropped; the prompts row (saved) stays.
	CHECK(idle.Hides("capture") && idle.Hides("keyboard") && idle.Hides("game-buttons") && idle.Hides("controllers"));
	CHECK(!idle.Hides("button-prompts") && !idle.Hides("controls"));
	// SF4 Ember's game options SFxT never reads are hidden; Faster display, which the sidecar reads at boot, stays.
	for (const char* id : {"background-play", "lower-input-lag", "lower-keyboard-lag", "borderless", "game-reads-pads"}) CHECK(idle.Hides(id));
	CHECK(!idle.Hides("faster-display"));
	ShellAction host = Command(np::CommandKind::HostRoom);
	host.preferences.tableRules.format = E::SetFormat::Ft2;
	auto fx = online.Carry(host, home);
	CHECK_EQ(fx.size(), std::size_t(1));
	CHECK(fx[0].kind == Effect::Kind::Host);
	CHECK(online.Client() && online.Client()->IsHost());
	CHECK_EQ(online.Client()->Room()->rules.firstTo, 2);
	// A second Create while in a room asks for nothing.
	CHECK(online.Carry(host, home).empty());
	// Seated with a guest: the room board's room, the code to share.
	Inputs in = Bridge(0, {"FRaccie", "Akira"});
	online.Pump(10, in);
	const auto& v = online.View(in);
	CHECK(v.session.room == np::RoomState::Joined && v.session.isHost);
	CHECK_EQ(v.invitation, std::string("7K3M0X1RT9PZ"));
	CHECK_EQ(v.shortInvitation, v.invitation);
	CHECK_EQ(v.room.localMember, E::MemberId(1));
	CHECK(v.room.roomEpoch != 0);
	CHECK_EQ(v.localSlot, 0);
	CHECK(v.canReady);
	CHECK(v.memberLatency.count(2) == 1 && v.memberLatency.at(2).rttMs == 40u);
	fx = online.Carry(Command(np::CommandKind::LeaveRoom), in);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::Leave);
	CHECK(!online.Client());
	CHECK(online.View(home).session.room == np::RoomState::Idle);
}

void JoinByCodeAndAsk() {
	Online online;
	Inputs home = Bridge(-1, {});
	auto fx = online.Carry(Command(np::CommandKind::JoinInvite, "QW3R7Y9P0ZXC"), home);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::Join && fx[0].text == "QW3R7Y9P0ZXC");
	CHECK(online.Client() && !online.Client()->IsHost());
	CHECK(online.View(home).session.room == np::RoomState::Opening);
	// Seated, the host's state not here yet: still opening; then the host answers its hello.
	room::Client host = room::Client::Host("Akira", kVersion);
	Inputs in = Bridge(1, {"Akira", "FRaccie"});
	std::vector<room::Peer> peers = {{0, 1, true, 40, "Akira"}, {1, 1, true, 40, "FRaccie"}};
	const auto exchange = [&] {
		for (int i = 0; i < 4; ++i) {
			host.OnMembers(20, 0, peers);
			online.Pump(20, in);
			for (const room::Send& s : online.TakeSends()) CHECK(host.OnLine(1, s.line));
			for (const room::Send& s : host.TakeSends()) CHECK(online.OnLine(0, s.line));
		}
	};
	CHECK(online.View(in).session.room == np::RoomState::Opening);
	exchange();
	const auto& v = online.View(in);
	CHECK(v.session.room == np::RoomState::Joined && !v.session.isHost);
	CHECK_EQ(v.room.tables[0].p2, E::MemberId(2));
	CHECK_EQ(v.invitation, std::string("QW3R-7Y9P-0ZXC")); // the joined code as the board shows it
	// Ready, then the host's table rules: 2v2 and first to 3.
	ShellAction ready = Command(np::CommandKind::Ready);
	ready.selectedDelay = 3;
	CHECK(online.Carry(ready, in).empty());
	exchange();
	CHECK(host.Room()->Find(1)->ready && host.Room()->Find(1)->delay == 3);
	CHECK(online.Carry(RoomAsk(E::ActionKind::Unready), in).empty());
	exchange();
	CHECK(!host.Room()->Find(1)->ready);
	// Leaving the queue only watches; queueing again plays.
	online.Carry(RoomAsk(E::ActionKind::Unqueue), in);
	exchange();
	CHECK(host.Room()->Find(1)->role == room::Role::Watch);
	CHECK(online.View(in).room.members[1].status == E::MemberStatus::Watching);
	online.Carry(RoomAsk(E::ActionKind::Queue), in);
	exchange();
	CHECK(host.Room()->Find(1)->role == room::Role::Play);
	// A guest's rules ask does nothing (the host's alone).
	ShellAction rules = RoomAsk(E::ActionKind::SetRules);
	rules.roomAction.rules = ember::TableRules(host.Room()->rules);
	rules.roomAction.rules.teams = true;
	online.Carry(rules, in);
	exchange();
	CHECK(host.Room()->rules.mode == room::Mode::Singles);
}

void HostRulesAndStart() {
	Online online;
	Inputs home = Bridge(-1, {});
	online.Carry(Command(np::CommandKind::HostRoom), home);
	Inputs in = Bridge(0, {"FRaccie", "Akira"});
	room::Client guest = room::Client::Guest("Akira", kVersion);
	std::vector<room::Peer> peers = {{0, 1, true, 40, "FRaccie"}, {1, 1, true, 40, "Akira"}};
	std::vector<room::Event> events;
	const auto exchange = [&] {
		for (int i = 0; i < 4; ++i) {
			guest.OnMembers(30, 1, peers);
			online.Pump(30, in);
			for (const room::Send& s : online.TakeSends()) CHECK(guest.OnLine(0, s.line));
			for (const room::Send& s : guest.TakeSends()) CHECK(online.OnLine(1, s.line));
			for (room::Event& e : online.TakeEvents()) events.push_back(std::move(e));
		}
	};
	exchange();
	ShellAction rules = RoomAsk(E::ActionKind::SetRules);
	rules.roomAction.rules = ember::TableRules(online.Client()->Room()->rules);
	rules.roomAction.rules.format = E::SetFormat::Ft3;
	rules.roomAction.rules.rotation = E::RotationMode::BothRotate;
	online.Carry(rules, in);
	exchange();
	CHECK_EQ(guest.Room()->rules.firstTo, 3);
	CHECK(guest.Room()->rules.rotation == room::Rotation::BothRotate);
	// BETA2-UI: the host leaves the line as any member does (Ember's Leave seat is an Unqueue) and only watches; Join
	// queue puts it back. The guest's copy of the room says the same.
	online.Carry(RoomAsk(E::ActionKind::Unqueue), in);
	exchange();
	CHECK(online.Client()->Room()->Find(room::kHostId)->role == room::Role::Watch);
	CHECK(guest.Room()->SeatOf(room::kHostId) < 0 && guest.Room()->Find(room::kHostId)->role == room::Role::Watch);
	CHECK(online.View(in).room.members[0].status == E::MemberStatus::Watching);
	CHECK(online.View(in).room.members[0].host);
	CHECK(online.Client()->IsHost());
	online.Carry(RoomAsk(E::ActionKind::Queue), in);
	exchange();
	CHECK(online.Client()->Room()->Find(room::kHostId)->role == room::Role::Play);
	CHECK_EQ(online.Client()->Room()->SeatOf(room::kHostId), 0);
	// Both ready: the host starts on its own, as Ember's tables do, and the match comes out for the netcode side.
	online.Carry(Command(np::CommandKind::Ready), in);
	guest.SetReady(true, 0);
	exchange();
	CHECK(online.Client()->Room()->phase == room::Phase::Playing);
	CHECK(std::any_of(events.begin(), events.end(), [](const room::Event& e) { return e.kind == room::Event::Kind::Start; }));
	const auto& v = online.View(in);
	CHECK(v.session.match == np::MatchState::Playing);
	CHECK(v.room.tables[0].phase == E::TablePhase::Playing);
	CHECK(!v.canReady);
}

// 2V2: the host starts only once every member up on the bridge is in the room (or has said nothing for kHelloWaitMs),
// so a member still saying hello watches the first match instead of being left out of it ("match 1 starts (2
// machines, 0 watching)" in a room of four). SFXT_ROOM_MODE's 2v2 table from the host's start.
void HostWaitsForArrivingMembers() {
	Online online;
	Inputs home = Bridge(-1, {});
	online.Carry(Command(np::CommandKind::HostRoom), home);
	Inputs in = Bridge(0, {"FRaccie", "Akira", "Late"});
	room::Client guest = room::Client::Guest("Akira", kVersion);
	room::Client late = room::Client::Guest("Late", kVersion);
	std::vector<room::Peer> peers = {{0, 1, true, 40, "FRaccie"}, {1, 1, true, 40, "Akira"}, {2, 1, true, 40, "Late"}};
	std::vector<room::Event> events;
	bool lateTalks = false;
	const auto exchange = [&](std::uint32_t now) {
		for (int i = 0; i < 4; ++i) {
			guest.OnMembers(now, 1, peers);
			if (lateTalks) late.OnMembers(now, 2, peers);
			online.Pump(now, in);
			for (const room::Send& s : online.TakeSends()) {
				if (s.to < 0 || s.to == 1) guest.OnLine(0, s.line);
				if (lateTalks && (s.to < 0 || s.to == 2)) late.OnLine(0, s.line);
			}
			for (const room::Send& s : guest.TakeSends()) online.OnLine(1, s.line);
			if (lateTalks)
				for (const room::Send& s : late.TakeSends()) online.OnLine(2, s.line);
			for (room::Event& e : online.TakeEvents()) events.push_back(std::move(e));
		}
	};
	exchange(1000);
	online.Carry(Command(np::CommandKind::Ready), in);
	guest.SetReady(true, 0);
	exchange(2000);
	// The table is full and ready, but seat 2 is up and not in the room yet: no start.
	CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
	exchange(5000);
	CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
	// It says hello: the host starts, and it watches.
	lateTalks = true;
	exchange(6000);
	const room::State* s = online.Client()->Room();
	CHECK(s->phase == room::Phase::Playing);
	CHECK((s->match->spectators == std::vector<int>{2}));

	// A member that never says hello (an Ember without the room lines) holds the start kHelloWaitMs at most.
	Online other;
	other.Carry(Command(np::CommandKind::HostRoom), home);
	room::Client akira = room::Client::Guest("Akira", kVersion);
	const auto talk = [&](std::uint32_t now) {
		for (int i = 0; i < 4; ++i) {
			akira.OnMembers(now, 1, peers);
			other.Pump(now, in);
			for (const room::Send& send : other.TakeSends())
				if (send.to < 0 || send.to == 1) akira.OnLine(0, send.line);
			for (const room::Send& send : akira.TakeSends()) other.OnLine(1, send.line);
		}
	};
	talk(1000); // seat 2 up since 1000
	other.Carry(Command(np::CommandKind::Ready), in);
	akira.SetReady(true, 0);
	talk(10999);
	CHECK(other.Client()->Room()->phase == room::Phase::Lobby);
	talk(11001);
	CHECK(other.Client()->Room()->phase == room::Phase::Playing);
	CHECK(other.Client()->Room()->match->spectators.empty());
}

// 2V2-FIX: a room that expects its members (SFXT_ROOM_MEMBERS, the e2e harness) starts its first match only once each
// expected seat is up and in the room: the challenger runs started "match 1 (1v1, 2 machines, 0 watching)" during
// boot, before seat 2 had even come up on the hub. A no-show holds the start kSettleWaitMs at most, then the match
// starts without it and the host says who is missing. Later matches do not wait again.
bool HasText(const std::vector<std::string>& notes, const std::string& part) {
	for (const std::string& n : notes)
		if (n.find(part) != std::string::npos) return true;
	return false;
}

// B2: a member on other game data is logged once, with what this machine knows: the host has the fingerprint its hello
// carried, and both name their own and its parts.
void RefusedSeatsAreLogged() {
	Online host;
	host.SetFingerprintParts("patch=E1;gameplay=53be8367");
	host.Carry(Command(np::CommandKind::HostRoom), Bridge(-1, {}));
	Inputs in = Bridge(0, {"FRaccie", "Akira"});
	room::Client guest = room::Client::Guest("Akira", "4-deadbeef");
	const std::vector<room::Peer> peers = {{0, 1, true, 40, "FRaccie"}, {1, 1, true, 40, "Akira"}};
	std::vector<std::string> notes;
	const auto exchange = [&](std::uint32_t now) {
		for (int i = 0; i < 4; ++i) {
			guest.OnMembers(now, 1, peers);
			host.Pump(now, in);
			for (const room::Send& s : host.TakeSends())
				if (s.to < 0 || s.to == 1) guest.OnLine(0, s.line);
			for (const room::Send& s : guest.TakeSends()) host.OnLine(1, s.line);
			for (std::string& n : host.TakeNotes()) notes.push_back(std::move(n));
		}
	};
	exchange(1000);
	exchange(2000);
	int told = 0;
	for (const std::string& n : notes)
		if (n.find("refused") != std::string::npos) {
			++told;
			CHECK(n == std::string("room: seat 1 (Akira) refused: different game data: theirs 4-deadbeef, this game's ") + kVersion +
			               " (patch=E1;gameplay=53be8367)");
		}
	CHECK(told == 1);
	CHECK(guest.Room() && !guest.Room()->Find(1)->compatible);
}

void HostWaitsForExpectedMembers() {
	for (const bool comes : {true, false}) {
		Online online;
		online.SetExpectedMembers(3);
		online.Carry(Command(np::CommandKind::HostRoom), Bridge(-1, {}));
		Inputs in = Bridge(0, {"FRaccie", "Akira"}); // seat 2 not on the bridge yet
		room::Client guest = room::Client::Guest("Akira", kVersion);
		room::Client late = room::Client::Guest("Late", kVersion);
		bool lateUp = false;
		std::vector<std::string> notes;
		const auto exchange = [&](std::uint32_t now) {
			std::vector<room::Peer> peers = {{0, 1, true, 40, "FRaccie"}, {1, 1, true, 40, "Akira"}};
			if (lateUp) peers.push_back({2, 1, true, 40, "Late"});
			for (int i = 0; i < 4; ++i) {
				guest.OnMembers(now, 1, peers);
				if (lateUp) late.OnMembers(now, 2, peers);
				online.Pump(now, in);
				for (const room::Send& s : online.TakeSends()) {
					if (s.to < 0 || s.to == 1) guest.OnLine(0, s.line);
					if (lateUp && (s.to < 0 || s.to == 2)) late.OnLine(0, s.line);
				}
				for (const room::Send& s : guest.TakeSends()) online.OnLine(1, s.line);
				if (lateUp)
					for (const room::Send& s : late.TakeSends()) online.OnLine(2, s.line);
				for (std::string& n : online.TakeNotes()) notes.push_back(std::move(n));
			}
		};
		exchange(1000);
		online.Carry(Command(np::CommandKind::Ready), in);
		guest.SetReady(true, 0);
		exchange(2000);
		// The table is full and ready, but the room expects seat 2, which is not even up: no start, well past the hello wait.
		CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
		exchange(1000 + room::kHelloWaitMs + 5000);
		CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
		CHECK(notes.empty());
		if (comes) {
			// It comes up and says hello: the first match starts, and it watches.
			lateUp = true;
			in = Bridge(0, {"FRaccie", "Akira", "Late"});
			exchange(30000);
			const room::State* s = online.Client()->Room();
			CHECK(s->phase == room::Phase::Playing);
			CHECK((s->match->spectators == std::vector<int>{2}));
			CHECK(HasText(notes, "room: settled: the 3 members the room expects are in it"));
			CHECK(!HasText(notes, "starting without"));
		} else {
			// A no-show: the start waits kSettleWaitMs from the room's first pump, then goes without it and says so.
			exchange(1000 + Online::kSettleWaitMs - 10);
			CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
			exchange(1001 + Online::kSettleWaitMs);
			const room::State* s = online.Client()->Room();
			CHECK(s->phase == room::Phase::Playing);
			CHECK(s->match->spectators.empty());
			CHECK(HasText(notes, "room: not settled after 60 s: starting without seat(s) 2 (expected 3 members"));
		}
	}
	// No expectation (a room the player made): the start is as before, nothing noted.
	Online plain;
	plain.Carry(Command(np::CommandKind::HostRoom), Bridge(-1, {}));
	Inputs in = Bridge(0, {"FRaccie", "Akira"});
	room::Client akira = room::Client::Guest("Akira", kVersion);
	const std::vector<room::Peer> peers = {{0, 1, true, 40, "FRaccie"}, {1, 1, true, 40, "Akira"}};
	const auto talk = [&](std::uint32_t now) {
		for (int i = 0; i < 4; ++i) {
			akira.OnMembers(now, 1, peers);
			plain.Pump(now, in);
			for (const room::Send& send : plain.TakeSends())
				if (send.to < 0 || send.to == 1) akira.OnLine(0, send.line);
			for (const room::Send& send : akira.TakeSends()) plain.OnLine(1, send.line);
		}
	};
	talk(1000);
	plain.Carry(Command(np::CommandKind::Ready), in);
	akira.SetReady(true, 0);
	talk(2000);
	CHECK(plain.Client()->Room()->phase == room::Phase::Playing);
	CHECK(plain.TakeNotes().empty());
}

void HostModeTwoVersusTwo() {	// A boot room (SFXT_ROOM=host, as the e2e harness's hub rooms) this machine hosts. A room the player creates takes
	// the Create panel's rules instead.
	Online boot(native::Origin::Host);
	boot.SetHostMode(room::Mode::Pairs);
	boot.Pump(10, Bridge(0, {"FRaccie"}));
	CHECK(boot.Client() && boot.Client()->IsHost());
	CHECK(boot.Client()->Room()->rules.mode == room::Mode::Pairs);
	// A guest's room is its host's.
	Online guest(native::Origin::Join, "QW3R7Y9P0ZXC");
	guest.SetHostMode(room::Mode::Pairs);
	guest.Pump(10, Bridge(1, {"Akira", "FRaccie"}));
	CHECK(guest.Client() && !guest.Client()->IsHost());
}

void PublicJoinAndCreate() {
	Online online;
	Inputs home = Bridge(-1, {});
	home.rooms = {{"AAA", "Akira", kVersion, 1, 6}, {"BBB", "Old", "0-0", 2, 6}};
	// Refresh asks the bridge for its list; the shell counts a refresh when the fetch ends.
	auto fx = online.Carry(Public(np::tournament::Command::Op::RoomList), home);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::List);
	home.listing = true;
	CHECK(online.View(home).publicRooms.loading);
	home.listing = false;
	const auto& listed = online.View(home).publicRooms;
	CHECK_EQ(listed.listed, std::uint64_t(1));
	CHECK_EQ(listed.bridge, std::string(ember::kService));
	CHECK_EQ(listed.rooms.size(), std::size_t(2));
	// A listed room's ticket is its code: the panel joins with it.
	CHECK(online.Carry(Public(np::tournament::Command::Op::RoomTicket, "AAA", 8), home).empty());
	const auto& answer = online.View(home).publicRooms;
	CHECK_EQ(answer.answered, std::uint64_t(8));
	CHECK(answer.failure.empty());
	CHECK_EQ(answer.admission.invitation, std::string("AAA"));
	// Another version's room is refused as locked.
	online.Carry(Public(np::tournament::Command::Op::RoomTicket, "BBB", 9), home);
	CHECK_EQ(online.View(home).publicRooms.failure, std::string("room_locked"));
	// Creating a public room: host, and the room is listed at once (RoomLink says the bridge's `!public` words once the
	// bridge seats this host); seated, it stays listed.
	online.Carry(Public(np::tournament::Command::Op::RoomCreate, {}, 10), home);
	CHECK_EQ(online.View(home).publicRooms.admission.invitation, std::string(ember::kCreatePublic));
	fx = online.Carry(Command(np::CommandKind::JoinInvite, ember::kCreatePublic), home);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::Host);
	CHECK(online.Client()->Room()->listed);
	online.Pump(40, Bridge(0, {"FRaccie"}));
	CHECK(online.Client()->Room()->listed);
}

// SFXT-ROOMS FIX: create public -> leave -> create public must re-send !public. The host's listing was gated by a
// process-static edge-detector in RoomLink that went stale across rooms, so the second public room never registered
// and never appeared in Public rooms (seen live 2026-11-16, worst on the Deck where a code is painful to type).
void PublicListReSentAfterRecreate() {
	Online online;
	Inputs home = Bridge(-1, {});
	const Inputs seated = Bridge(0, {"FRaccie"});
	// First public room: once hosting + listed + seated, !public carries the version and name.
	online.Carry(Public(np::tournament::Command::Op::RoomCreate, {}, 10), home);
	online.Carry(Command(np::CommandKind::JoinInvite, ember::kCreatePublic), home);
	CHECK(online.Client()->Room()->listed);
	online.Pump(10, seated);
	auto first = online.TakePublicListing(seated);
	CHECK(first.has_value());
	CHECK(first->rfind(std::string(kVersion) + " ", 0) == 0); // "<ver> <name>"
	CHECK_EQ(*first, std::string(kVersion) + " FRaccie");      // B3: the name the room shows (the bridge's), not Settings' "Player"
	CHECK(!online.TakePublicListing(seated).has_value());      // steady state: no repeat
	// Leave, then create a SECOND public room (the exact repro).
	online.Carry(Command(np::CommandKind::LeaveRoom), seated);
	CHECK(!online.Client());
	online.Carry(Public(np::tournament::Command::Op::RoomCreate, {}, 11), home);
	online.Carry(Command(np::CommandKind::JoinInvite, ember::kCreatePublic), home);
	CHECK(online.Client()->Room()->listed);
	online.Pump(20, seated);
	auto second = online.TakePublicListing(seated);
	CHECK(second.has_value()); // THE BUG: with the old static this was nullopt -> room never listed
	CHECK(second->rfind(std::string(kVersion) + " ", 0) == 0);
	// Going private sends the empty !public exactly once.
	online.Client()->SetListed(false);
	online.Pump(30, seated);
	auto unlist = online.TakePublicListing(seated);
	CHECK(unlist.has_value() && unlist->empty());
	CHECK(!online.TakePublicListing(seated).has_value());
}

// B165: Join never offers a dead code (nobody answered, or its room closed for this guest), warns once about a room
// this PC hosted, and a public pick that cannot be joined fetches the list again.
void DeadCodes() {
	using Kind = ui::NativeAction::Kind;
	Online online;
	Inputs home = Bridge(-1, {});
	home.rooms = {{"5VEPMZT8HFVW", "Akira", kVersion, 1, 4}};
	// A pick from the list (typed differently) whose host never answers: forgotten, the list once more.
	CHECK(online.Lifecycle({Kind::Join, "5vep-mzt8-hfvw"}, home).kind == Effect::Kind::Join);
	CHECK_EQ(online.LastRoom(), std::string("5vep-mzt8-hfvw"));
	Inputs failed = home;
	failed.netStatus = native::NetFaultWords(native::NetFault::HostUnreachable);
	failed.netFault = native::NetFaultOf(failed.netStatus);
	online.Pump(10, failed);
	CHECK(online.LastRoom().empty());
	CHECK(online.TakeListRefresh() && !online.TakeListRefresh());
	// The failed join left the room itself (Beta 14 two-PC: Back kept it open, public rows Unavailable, joins blocked
	// until Stop joining): nothing to leave, no room side, and a new join goes ahead at once.
	CHECK(online.TakeFailedJoin() && !online.TakeFailedJoin());
	CHECK(!online.Client());
	CHECK(online.Lifecycle({Kind::Leave}, failed).kind == Effect::Kind::None);
	// Any join fault, not only a dead code: the bridge stopped before the room. The code stays offered for a retry.
	CHECK(online.Lifecycle({Kind::Join, "MZT8HFVW5VEP"}, home).kind == Effect::Kind::Join);
	Inputs stopped = home;
	stopped.netStatus = native::NetFaultWords(native::NetFault::BridgeStopped);
	stopped.netFault = native::NetFaultOf(stopped.netStatus);
	online.Pump(15, stopped);
	CHECK(online.TakeFailedJoin() && !online.Client());
	CHECK_EQ(online.LastRoom(), std::string("MZT8HFVW5VEP"));
	CHECK(online.Lifecycle({Kind::Leave}, stopped).kind == Effect::Kind::None);
	// A typed code that is seated stays offered (and asks for no list) until its host leaves.
	CHECK(online.Lifecycle({Kind::Join, "QW3R7Y9P0ZXC"}, home).kind == Effect::Kind::Join);
	Inputs seated = Bridge(1, {"Akira", "FRaccie"});
	online.Pump(20, seated);
	online.TakeEvents();
	CHECK_EQ(online.LastRoom(), std::string("QW3R7Y9P0ZXC"));
	CHECK(!online.TakeListRefresh());
	seated.members[0].up = 0;
	online.Pump(30, seated);
	online.TakeEvents();
	CHECK(online.LastRoom().empty() && !online.ClosedWhy().empty());
	CHECK(online.Lifecycle({Kind::Leave}, seated).kind == Effect::Kind::Leave);
	// This PC hosts a room with a code; later a Join of that code warns once, the next Join goes ahead.
	CHECK(online.Lifecycle({Kind::Host}, home).kind == Effect::Kind::Host);
	Inputs hosting = Bridge(0, {"FRaccie"});
	// Its ticket first (TICKET), then the short code (CODE): one slot for the session, the code in it.
	hosting.ticket = "endpointabc123ticketlongerthanacode";
	online.Pump(35, hosting);
	CHECK(online.HostedRooms() == std::vector<std::string>{"endpointabc123ticketlongerthanacode"});
	hosting.ticket = "R6Q4-NSP0-RYZN";
	online.Pump(40, hosting);
	CHECK(online.HostedRooms() == std::vector<std::string>{"R6Q4-NSP0-RYZN"});
	CHECK(online.Lifecycle({Kind::Leave}, hosting).kind == Effect::Kind::Leave);
	CHECK(online.Lifecycle({Kind::Join, "r6q4nsp0ryzn"}, home).kind == Effect::Kind::None);
	CHECK_EQ(online.NativeView(home).status, std::string(native::kOwnRoomNotice));
	CHECK(online.Lifecycle({Kind::Join, "r6q4nsp0ryzn"}, home).kind == Effect::Kind::Join);
	CHECK(online.Lifecycle({Kind::Leave}, home).kind == Effect::Kind::Leave);
	// Saved and loaded with the settings; the newest kHostedKept only.
	Online later;
	later.SetHostedRooms({"A1", "B2", "C3", "D4", "E5"});
	CHECK(later.HostedRooms() == (std::vector<std::string>{"B2", "C3", "D4", "E5"}));
	CHECK(later.Lifecycle({Kind::Join, "e5"}, home).kind == Effect::Kind::None);
	// A new hosting session takes a slot of its own; a room that never gets a code keeps its ticket.
	CHECK(later.Lifecycle({Kind::Leave}, home).kind == Effect::Kind::None);
	CHECK(later.Lifecycle({Kind::Host}, home).kind == Effect::Kind::Host);
	Inputs local = Bridge(0, {"FRaccie"});
	local.ticket = "localonlyticket";
	later.Pump(50, local);
	CHECK(later.HostedRooms() == (std::vector<std::string>{"C3", "D4", "E5", "localonlyticket"}));
}

// Beta 14 two-PC: with SFXT_NAME=TESTPC the board and the shell showed Settings' "FRaccie" while the bridge and the
// game showed TESTPC. The fixed name wins everywhere: Settings' row, the room this machine opens, the public list.
void FixedNameWins() {
	CHECK_EQ(room::FixedPlayerName(" TESTPC"), std::string(" TESTPC")); // xlive's rule: not trimmed
	CHECK_EQ(room::FixedPlayerName("\x01"), std::string("Player"));
	Online online;
	sf4e::netplay::PlayerPreferences p = online.Preferences();
	p.displayName = "FRaccie";
	online.SetPreferences(p);
	online.SetFixedName("TESTPC");
	CHECK_EQ(online.Preferences().displayName, std::string("TESTPC"));
	ShellAction save = Command(np::CommandKind::SavePreferences);
	save.preferences = online.Preferences();
	save.preferences.displayName = "Edited";
	online.Carry(save, Bridge(-1, {}));
	CHECK_EQ(online.Preferences().displayName, std::string("TESTPC"));
	online.Carry(Public(np::tournament::Command::Op::RoomCreate, {}, 10), Bridge(-1, {}));
	online.Carry(Command(np::CommandKind::JoinInvite, ember::kCreatePublic), Bridge(-1, {}));
	CHECK(online.Client() && online.Client()->Room());
	CHECK_EQ(online.Client()->Room()->Find(room::kHostId)->name, std::string("TESTPC"));
}

void SettingsAndOtherAsks() {
	Online online;
	Inputs home = Bridge(-1, {});
	ShellAction save = Command(np::CommandKind::SavePreferences);
	save.preferences.displayName = "Kazuya";
	save.preferences.tvMode = true;
	CHECK(online.Carry(save, home).empty());
	CHECK_EQ(online.Preferences().displayName, std::string("Kazuya"));
	CHECK(online.View(home).preferences.tvMode);
	// The game's own (Training, replays, services) ask SFxT's room for nothing, whatever their command kind.
	ShellAction training = Command(np::CommandKind::HostRoom);
	training.training = sf4e::TrainingEntry::Room;
	CHECK(online.Carry(training, home).empty());
	CHECK(!online.Client());
	ShellAction service = Command(np::CommandKind::HostRoom);
	service.service = sf4e::platform::ServiceAction::CheckUpdates;
	CHECK(online.Carry(service, home).empty());
	CHECK(!online.Client());
	// Ember ID requests are answered at once by the stand-in service.
	ShellAction id;
	id.identity.op = np::IdentityOp::Status;
	id.identity.ticket = 3;
	online.Carry(id, home);
	CHECK_EQ(online.View(home).identityTicket, std::uint64_t(3));
	// Expiry: no room may be opened, and the shell says why.
	home.blocked = "This nightly has expired.";
	const auto& blocked = online.View(home);
	CHECK(!blocked.canOpenRoom);
	CHECK_EQ(blocked.error, std::string("This nightly has expired."));
}

// BETA2-UI: ImGui draws the cursor while an Ember screen is open and stops when it closes; closed, the backend may not
// touch the Windows cursor (the game's ShowCursor count and SetCursor stay its own). Other config flags are kept.
void CursorOverEmberScreens() {
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	ui::EmberCursor(io, false);
	CHECK(!io.MouseDrawCursor && (io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange));
	ui::EmberCursor(io, true);
	CHECK(io.MouseDrawCursor && !(io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange));
	ui::EmberCursor(io, true);
	CHECK(io.MouseDrawCursor);
	ui::EmberCursor(io, false);
	CHECK(!io.MouseDrawCursor && (io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange));
	CHECK(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
	ImGui::DestroyContext();
}

// BETA3: exactly one Ember screen, and the one shown owns the input and the cursor. The curtain covers only what FLOW
// drives (no input, no cursor); the room board (the overlay) takes the input, opaque over the game's lobby; with the
// overlay closed on the lobby screen nothing of Ember's shows (Beta 2 drew the inert curtain there: a second Ember
// screen that needed F10). The board opens by itself on each arrival at the lobby screen; the F9 menu takes the mouse.
void OneEmberScreen() {
	using ui::Screen;
	const auto walking = ui::EmberScreens(false, false, true, false);
	CHECK(walking.shown == Screen::Curtain && !walking.input && walking.opaque);
	const auto board = ui::EmberScreens(false, true, false, true);
	CHECK(board.shown == Screen::Room && board.input && board.opaque);
	const auto overCurtain = ui::EmberScreens(false, true, true, true); // never both: the overlay wins
	CHECK(overCurtain.shown == Screen::Room && overCurtain.input);
	const auto closed = ui::EmberScreens(false, false, false, true);
	CHECK(closed.shown == Screen::None && !closed.input);
	const auto offLobby = ui::EmberScreens(false, true, false, false);
	CHECK(offLobby.shown == Screen::Room && offLobby.input && !offLobby.opaque);
	const auto menu = ui::EmberScreens(true, false, false, false);
	CHECK(menu.shown == Screen::None && menu.input);
	CHECK(ui::OpensRoomBoard(false, true));
	CHECK(!ui::OpensRoomBoard(true, true));  // F10 closed it: it stays closed on the same lobby screen
	CHECK(!ui::OpensRoomBoard(true, false));
	// BETA5: the room's match leaving the lobby screen (select) closes it, as any battle does; F10 on the lobby keeps it.
	CHECK(ui::ClosesRoomBoard(true, false, false));
	CHECK(ui::ClosesRoomBoard(false, false, true));
	CHECK(!ui::ClosesRoomBoard(true, true, false));
	CHECK(!ui::ClosesRoomBoard(false, false, false)); // F10 opened it in the select: the player's own choice
	// The cursor follows the input: drawn over the board in fullscreen too (pixels in the back buffer), never over the curtain.
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	ui::EmberCursor(io, board.input);
	CHECK(io.MouseDrawCursor);
	ui::EmberCursor(io, walking.input);
	CHECK(!io.MouseDrawCursor);
	ImGui::DestroyContext();
}

// BETA3: a real room's match starts only once its fighters are on the game's lobby screen (Beta 2 started it while the
// guest was still joining over the relay, and its 4-minute clock ran out there). The board says whom it waits for;
// after kLobbyWaitMs it says they could not reach it, with one note and one problem; a late arrival still starts it.
void HostWaitsForTheGameLobby() {
	Online online;
	online.Carry(Command(np::CommandKind::HostRoom), Bridge(-1, {}));
	const Inputs in = Bridge(0, {"FRaccie", "batic"});
	room::Client guest = room::Client::Guest("batic", kVersion);
	std::array<bool, room::kMaxMembers> lobby{};
	lobby[0] = true; // the host is there, the guest is not
	std::vector<std::string> notes, problems;
	const auto exchange = [&](std::uint32_t now) {
		const std::vector<room::Peer> peers = {{0, 1, true, 300, "FRaccie"}, {1, 1, true, 300, "batic"}};
		for (int i = 0; i < 4; ++i) {
			guest.OnMembers(now, 1, peers);
			online.SetLobbySeats(lobby);
			online.Pump(now, in);
			for (const room::Send& s : online.TakeSends())
				if (s.to < 0 || s.to == 1) guest.OnLine(0, s.line);
			for (const room::Send& s : guest.TakeSends()) online.OnLine(1, s.line);
			for (std::string& n : online.TakeNotes()) notes.push_back(std::move(n));
			for (std::string& p : online.TakeProblems()) problems.push_back(std::move(p));
		}
	};
	exchange(1000);
	online.Carry(Command(np::CommandKind::Ready), in);
	guest.SetReady(true, 0);
	exchange(20000);
	CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
	CHECK(online.View(in).padHint.find("Waiting for batic to reach the game's lobby") == 0);
	CHECK(online.View(in).error.empty());
	CHECK(HasText(notes, "the match waits for batic"));
	exchange(20000 + Online::kLobbyWaitMs + 1000);
	CHECK(online.Client()->Room()->phase == room::Phase::Lobby);
	CHECK(online.View(in).error.find("batic has not reached the game's lobby") == 0);
	CHECK_EQ(problems.size(), std::size_t{1});
	exchange(20000 + 2 * Online::kLobbyWaitMs);
	CHECK_EQ(problems.size(), std::size_t{1}); // one report per wait
	lobby[1] = true;
	exchange(20000 + 2 * Online::kLobbyWaitMs + 1000);
	CHECK(online.Client()->Room()->phase == room::Phase::Playing);
	CHECK(online.View(in).error.empty() && online.View(in).padHint.empty());
	CHECK(HasText(notes, "every fighter is in the game's lobby"));
	// The sidecar's own status: the way to the lobby (neutral), a failure (an error line).
	online.SetStatus("Joining the host's game lobby...", "");
	CHECK(online.View(in).padHint == "Joining the host's game lobby...");
	online.SetStatus("", "Match 1 failed: no battle came within 4 minutes. Ready again to retry.");
	CHECK(online.View(in).error.find("Match 1 failed") == 0);
}
} // namespace

int main() {	RulesBothWays();
	TwoThreeFourAtOneTable();
	FourHumansAtTwoVersusTwo();
	MatchAndRotation();
	PresenceAndPublicList();
	HostThenLeave();
	JoinByCodeAndAsk();
	HostRulesAndStart();
	HostWaitsForArrivingMembers();
	HostWaitsForExpectedMembers();
	RefusedSeatsAreLogged();
	HostModeTwoVersusTwo();
	PublicJoinAndCreate();
	PublicListReSentAfterRecreate();
	DeadCodes();
	FixedNameWins();
	SettingsAndOtherAsks();
	CursorOverEmberScreens();
	OneEmberScreen();
	HostWaitsForTheGameLobby();
	std::puts("SfxtEmberOnline: all passed");
	return 0;
}
