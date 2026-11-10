// The room over its lines (src/sfxt/room/RoomClient.cxx): a host and guests on an in-memory bridge (every line
// delivered in send order, as I2 promises), from hello to a match's start on every machine, its result and the
// rotation, a member leaving, the host leaving, and other versions refused.
#include "room/RoomClient.hxx"
#include "room/RoomProtocol.hxx"
#include "test_support.hxx"

#include <map>
#include <string>
#include <vector>

using namespace sfxt::room;

namespace {

const char* const kData = "patch=sfxt-1;gameplay=0011;content=2233";

// The bridge's members and its LINE relay. Machine i sits at seat i.
struct Bridge {
	std::map<int, Client> machines;
	std::map<int, int> gens;
	std::map<int, bool> up;
	std::map<int, std::vector<Event>> events;
	std::uint32_t now = 0; // ms

	Client& operator[](int seat) { return machines.at(seat); }
	void Add(int seat, Client client) {
		machines.emplace(seat, std::move(client));
		gens[seat] = gens.count(seat) ? gens[seat] + 1 : 1;
		up[seat] = true;
	}
	void Drop(int seat) {
		up[seat] = false;
		machines.erase(seat);
	}
	std::vector<Peer> Peers() const {
		std::vector<Peer> peers;
		for (const auto& [seat, on] : up) peers.push_back({seat, gens.at(seat), on, seat * 10, "seat" + std::to_string(seat)});
		return peers;
	}
	// Members, then every line until none is left; then each machine's events.
	void Run() {
		for (auto& [seat, c] : machines) c.OnMembers(now, seat, Peers());
		for (bool moved = true; moved;) {
			moved = false;
			for (auto& [seat, c] : machines)
				for (const Send& s : c.TakeSends()) {
					moved = true;
					for (auto& [to, other] : machines)
						if (to != seat && (s.to < 0 || s.to == to)) CHECK(other.OnLine(seat, s.line));
				}
		}
		for (auto& [seat, c] : machines)
			for (Event& e : c.TakeEvents()) events[seat].push_back(std::move(e));
	}
	std::vector<Event> Take(int seat) { return std::exchange(events[seat], {}); }
};

void HelloToMatchToRotation() {
	Bridge b;
	b.Add(0, Client::Host("Host", kData));
	b.Add(1, Client::Guest("Akira", kData));
	b.Add(2, Client::Guest("Kansai Ryu", kData));
	b.Run();
	for (const int seat : {0, 1, 2}) {
		const State* s = b[seat].Room();
		CHECK(s);
		CHECK_EQ(s->members.size(), std::size_t(3));
		CHECK_EQ(s->table.seats[1], 1);
		CHECK_EQ(s->table.line.size(), std::size_t(1));
		CHECK_EQ(s->Find(2)->name, std::string("Kansai Ryu"));
	}
	CHECK_EQ(b[1].Self(), 1);
	// The guest's asks reach the host, and the host's state every guest.
	b[1].SetPick({{"GKI", 1, 2}, {"RYU", 0, 0}});
	b[1].SetReady(true, 3);
	b[0].SetReady(true, 0);
	b.Run();
	CHECK_EQ(b[2].Room()->Find(1)->pick.point.chara, std::string("GKI"));
	CHECK(b[2].Room()->Find(1)->ready);
	CHECK_EQ(b[2].Room()->Find(1)->delay, 3);
	CHECK(StartBlocker(*b[1].Room()) == Refusal::None);
	// Only the host starts; every machine hears the same match.
	CHECK(!b[1].Start(0));
	CHECK(b[0].Start(4));
	b.Run();
	std::vector<Match> started;
	for (const int seat : {0, 1, 2}) {
		const auto events = b.Take(seat);
		CHECK_EQ(events.size(), std::size_t(1));
		CHECK(events[0].kind == Event::Kind::Start);
		started.push_back(events[0].match);
	}
	for (const Match& m : started) {
		CHECK_EQ(m.id, started[0].id);
		CHECK_EQ(m.stage, started[0].stage);
		CHECK(m.machines == started[0].machines);
		CHECK_EQ(m.slots[2].fighter.chara, std::string("GKI"));
		CHECK(m.Watches(2));
	}
	// A spectator's delay may change mid-match; the guests' machines stay the host's (a fighter's is frozen).
	b[2].SetReady(false, 6);
	b.Run();
	CHECK_EQ(b[0].Room()->Find(2)->delay, 6);
	for (const int seat : {1, 2}) CHECK(b[seat].Room()->match->machines == b[0].Room()->match->machines);
	// A spectator's report is not the room's; a fighter's is, once.
	b[2].Report(started[0].id, Outcome::Side1);
	b.Run();
	CHECK(b[0].Room()->phase == Phase::Playing);
	b[1].Report(started[0].id, Outcome::Side2);
	b.Run();
	b[0].Report(started[0].id, Outcome::Side1); // late: the guest's came first
	b.Run();
	for (const int seat : {0, 1, 2}) {
		const auto events = b.Take(seat);
		CHECK_EQ(events.size(), std::size_t(1));
		CHECK(events[0].kind == Event::Kind::Result);
		CHECK(events[0].result == (Result{started[0].id, Outcome::Side2, {1}}));
		CHECK_EQ(b[seat].Room()->table.seats[0], 2); // winner stays: the host to the back, the line's front sits
		CHECK_EQ(b[seat].Room()->table.seats[1], 1);
	}
}

void MembersLeave() {
	Bridge b;
	b.Add(0, Client::Host("Host", kData));
	b.Add(1, Client::Guest("A", kData));
	b.Add(2, Client::Guest("B", kData));
	b.Run();
	b[0].SetReady(true, 0);
	b[1].SetReady(true, 0);
	b.Run();
	CHECK(b[0].Start(0));
	b.Run();
	b.Take(0), b.Take(1), b.Take(2);
	// A fighter's seat goes down mid-match: the host abandons the match, the others hear it.
	b.Drop(1);
	b.Run();
	CHECK(b[0].Room()->last->outcome == Outcome::Abandoned);
	CHECK_EQ(b[2].Room()->table.seats[1], 2);
	CHECK(b.Take(2)[0].kind == Event::Kind::Result);
	// A new member on the same seat is a new member (another generation).
	b.Add(1, Client::Guest("C", kData));
	b.Run();
	CHECK_EQ(b[0].Room()->Find(1)->name, std::string("C"));
	CHECK_EQ(b[0].Room()->PlaceOf(1), 0);
	// The host goes: every guest's room is over.
	b.Drop(0);
	b.Run();
	for (const int seat : {1, 2}) {
		CHECK_EQ(b[seat].Closed(), std::string("the host left"));
		const auto events = b.Take(seat);
		CHECK(!events.empty() && events.back().kind == Event::Kind::Closed);
	}
	// Nothing more is sent from a closed room.
	b[1].SetReady(true, 0);
	CHECK(b[1].TakeSends().empty());
}

void HelloBeforeTheMember() {
	// The host's sidecar can read a guest's hello before its next look at the members.
	Client host = Client::Host("Host", kData);
	CHECK(host.OnLine(3, wire::Format(wire::Hello{kData, "Early"})));
	CHECK(host.Room()->Find(3));
	host.OnMembers(0, 0, {{0, 1, true, -1, "Host"}, {3, 5, true, 20, "Early"}});
	CHECK(host.Room()->Find(3));
	host.OnMembers(0, 0, {{0, 1, true, -1, "Host"}, {3, 6, true, 20, "Other"}});
	CHECK(!host.Room()->Find(3));
	// Asks from a seat that never said hello change nothing.
	const std::uint32_t revision = host.Room()->revision;
	CHECK(host.OnLine(4, wire::Format(wire::ReadyAsk{true, 0})));
	CHECK_EQ(host.Room()->revision, revision);
}

void OtherVersions() {
	// A guest of another version: the host refuses it once, by its own version, and never lets it in.
	Client host = Client::Host("Host", kData);
	host.OnMembers(0, 0, {{0, 1, true, -1, "Host"}, {2, 1, true, 20, "Future"}});
	host.TakeSends();
	CHECK(host.OnLine(2, "room 2 hello abc Future"));
	CHECK(host.OnLine(2, "room 2 hello abc Future"));
	const auto sends = host.TakeSends();
	CHECK_EQ(sends.size(), std::size_t(1));
	CHECK(sends[0] == (Send{2, "room 1 refuse version"}));
	CHECK(host.Refused(2));
	CHECK(!host.Room()->Find(2));
	// Its seat going down forgets the refusal.
	host.OnMembers(0, 0, {{0, 1, true, -1, "Host"}, {2, 1, false, 20, "Future"}});
	CHECK(!host.Refused(2));
	// A guest whose host is of another version closes, saying so; its refusal does the same.
	for (const char* line : {"room 2 refuse version", "room 2 state rev=1"}) {
		Client guest = Client::Guest("Me", kData);
		guest.OnMembers(0, 1, {{0, 1, true, 10, "Host"}, {1, 1, true, -1, "Me"}});
		CHECK_EQ(guest.TakeSends().size(), std::size_t(1)); // the hello
		CHECK(guest.OnLine(0, line));
		CHECK_EQ(guest.Closed(), std::string("the host runs room version 2, this game 1: update both to the same Ember"));
		CHECK(guest.Room() == nullptr);
	}
	// Lines that are not the room's are left to the channel's other readers.
	Client guest = Client::Guest("Me", kData);
	CHECK(!guest.OnLine(0, "bslots 1 3"));
	CHECK(!host.OnLine(1, "lobby open"));
	// A guest reads only the host's lines, and only newer states.
	CHECK(guest.OnLine(2, wire::FormatState(host.Room() ? *host.Room() : State{})));
	CHECK(guest.Room() == nullptr);
}

void SeatComesBack() {
	// The guest's own seat flaps (a new generation) under the same host: the host lets the old member go, and the same
	// guest, still running, says hello again and is back.
	Bridge b;
	b.Add(0, Client::Host("Host", kData));
	b.Add(1, Client::Guest("Akira", kData));
	b.Run();
	CHECK(b[0].Room()->Find(1));
	++b.gens[1];
	b.Run();
	for (const int seat : {0, 1}) {
		CHECK(b[seat].Room()->Find(1));
		CHECK_EQ(b[seat].Room()->Find(1)->name, std::string("Akira"));
	}
	CHECK(b[1].Closed().empty());
	// Nothing changes, nothing is said.
	b.Run();
	b[1].OnMembers(b.now, 1, b.Peers());
	CHECK(b[1].TakeSends().empty());
}

void LostHello() {
	// The hello never reached the host: its next state, which does not list this guest, makes it say hello again; the
	// members coming round again do not.
	Client host = Client::Host("Host", kData);
	Client guest = Client::Guest("Akira", kData);
	const std::vector<Peer> peers = {{0, 1, true, 10, "Host"}, {1, 1, true, -1, "Akira"}};
	host.OnMembers(0, 0, peers);
	guest.OnMembers(0, 1, peers);
	CHECK_EQ(guest.TakeSends().size(), std::size_t(1)); // lost
	host.SetListed(true);
	for (const Send& s : host.TakeSends()) CHECK(guest.OnLine(0, s.line));
	CHECK(guest.Room() && !guest.Room()->Find(1));
	auto again = guest.TakeSends();
	CHECK_EQ(again.size(), std::size_t(1));
	guest.OnMembers(250, 1, peers);
	CHECK(guest.TakeSends().empty());
	CHECK(host.OnLine(1, again[0].line));
	for (const Send& s : host.TakeSends()) CHECK(guest.OnLine(0, s.line));
	CHECK(guest.Room()->Find(1));
	CHECK(guest.TakeSends().empty());
}

void SilentHost() {
	// A host whose sidecar has no room (an older Ember) never answers: after kHelloWaitMs the guest says so, and keeps
	// waiting (a slow host still lets it in).
	Client guest = Client::Guest("Akira", kData);
	const std::vector<Peer> peers = {{0, 1, true, 10, "Host"}, {1, 1, true, -1, "Akira"}};
	guest.OnMembers(1000, 1, peers);
	CHECK(!guest.HostSilent());
	guest.OnMembers(1000 + kHelloWaitMs - 1, 1, peers);
	CHECK(!guest.HostSilent());
	guest.OnMembers(1000 + kHelloWaitMs, 1, peers);
	CHECK(guest.HostSilent());
	CHECK(guest.Closed().empty());
	CHECK_EQ(guest.TakeSends().size(), std::size_t(1)); // one hello in all that time
	Client host = Client::Host("Host", kData);
	CHECK(host.OnLine(1, wire::Format(wire::Hello{kData, "Akira"})));
	for (const Send& s : host.TakeSends()) CHECK(guest.OnLine(0, s.line));
	CHECK(!guest.HostSilent());
	CHECK(guest.Room()->Find(1));
}

void SessionFails() {
	// A fighter's session cannot open: every machine hears why, and nothing of the set or the seats changes.
	Bridge b;
	b.Add(0, Client::Host("Host", kData));
	b.Add(1, Client::Guest("A", kData));
	b.Add(2, Client::Guest("B", kData));
	b.Run();
	b[0].SetReady(true, 0);
	b[1].SetReady(true, 0);
	b.Run();
	CHECK(b[0].Start(0));
	b.Run();
	const std::uint32_t id = b.Take(1)[0].match.id;
	b.Take(0), b.Take(2);
	b[1].Report(id, Outcome::Failed, "no route to P1");
	b.Run();
	for (const int seat : {0, 1, 2}) {
		const auto events = b.Take(seat);
		CHECK_EQ(events.size(), std::size_t(1));
		CHECK(events[0].result == (Result{id, Outcome::Failed, {}, "no route to P1"}));
		const State& s = *b[seat].Room();
		CHECK(s.phase == Phase::Lobby);
		CHECK_EQ(s.table.seats[0], 0);
		CHECK_EQ(s.table.seats[1], 1);
		CHECK(!s.Find(0)->ready && !s.Find(1)->ready);
	}
}

void DataMismatchStaysApart() {
	Bridge b;
	b.Add(0, Client::Host("Host", kData));
	b.Add(1, Client::Guest("Modded", "patch=other"));
	b.Run();
	const Member* m = b[1].Room()->Find(1);
	CHECK(m && !m->compatible);
	CHECK_EQ(b[1].Room()->table.seats[1], kNoMember);
}

} // namespace

int main() {
	HelloToMatchToRotation();
	MembersLeave();
	HelloBeforeTheMember();
	OtherVersions();
	SeatComesBack();
	LostHello();
	SilentHost();
	SessionFails();
	DataMismatchStaysApart();
	std::puts("room client: ok");
	return 0;
}
