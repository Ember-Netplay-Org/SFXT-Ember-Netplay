// The room screen's view of the room (src/sfxt/room/RoomPresenter.cxx): home, joining, the table, the members with
// their pings and where they are, what this player may do, the status line, and what each action asks.
#include "room/RoomPresenter.hxx"
#include "room/RoomProtocol.hxx"
#include "test_support.hxx"

#include <string>
#include <vector>

using namespace sfxt;
using namespace sfxt::room;
using ui::PingBand;
using ui::TableAction;
using ui::TableStage;

namespace {

const char* const kData = "patch=sfxt-1;gameplay=0011;content=2233";

std::vector<Peer> Peers(std::vector<Peer> peers) { return peers; }

// A host with guests at seats 1.. that said hello (their lines delivered by hand).
Client HostWith(const std::vector<std::pair<int, const char*>>& guests, const char* data = kData) {
	Client host = Client::Host("Host", kData);
	std::vector<Peer> peers = {{0, 1, true, kRttUnknown, "Host"}};
	for (const auto& [seat, name] : guests) peers.push_back({seat, 1, true, 20 + 50 * seat, name});
	host.OnMembers(0, 0, peers);
	for (const auto& [seat, name] : guests) host.OnLine(seat, wire::Format(wire::Hello{seat == 4 ? data : kData, name}));
	host.TakeSends();
	return host;
}

void Home() {
	Around around;
	ui::TableView v = Present(nullptr, around);
	CHECK(v.stage == TableStage::Home);
	CHECK(v.canOpen);
	CHECK(!v.alert);
	around.blocked = "This test build expired";
	v = Present(nullptr, around);
	CHECK(!v.canOpen);
	CHECK(v.alert);
	CHECK_EQ(v.status, std::string("This test build expired"));
	CHECK(Carry(nullptr, {TableAction::Kind::Host}, around, 0).kind == Effect::Kind::None);
	CHECK(Carry(nullptr, {TableAction::Kind::Join, "CODE"}, around, 0).kind == Effect::Kind::None);
	around.blocked.clear();
	CHECK(Carry(nullptr, {TableAction::Kind::Host}, around, 0).kind == Effect::Kind::Host);
	const Effect join = Carry(nullptr, {TableAction::Kind::Join, "CODE"}, around, 0);
	CHECK(join.kind == Effect::Kind::Join);
	CHECK_EQ(join.text, std::string("CODE"));
	CHECK(Carry(nullptr, {TableAction::Kind::Join, ""}, around, 0).kind == Effect::Kind::None);
	around.opening = true;
	around.netStatus = "connecting";
	CHECK(Present(nullptr, around).stage == TableStage::Joining);
	around.opening = false;
	around.closed = "the host left";
	CHECK_EQ(Present(nullptr, around).status, std::string("The room closed: the host left."));
}

void GuestJoining() {
	Client guest = Client::Guest("Me", kData);
	Around around;
	around.netStatus = "connected";
	ui::TableView v = Present(&guest, around);
	CHECK(v.stage == TableStage::Joining);
	CHECK_EQ(v.status, std::string("Joining the room (connected)"));
	// A host whose Ember has no room never answers the hello: after a while the guest is told, and still waits.
	const std::vector<Peer> peers = {{0, 1, true, 10, "Host"}, {1, 1, true, kRttUnknown, "Me"}};
	guest.OnMembers(0, 1, peers);
	CHECK_EQ(Present(&guest, around).status, std::string("Joining the room (connected)"));
	guest.OnMembers(kHelloWaitMs, 1, peers);
	v = Present(&guest, around);
	CHECK(v.stage == TableStage::Joining && v.alert);
	CHECK_EQ(v.status, std::string("No answer from the host's room: its Ember may be older; update both."));
	// Closed: home again, saying why.
	guest.OnLine(0, "room 2 refuse version");
	v = Present(&guest, around);
	CHECK(v.stage == TableStage::Home);
	CHECK(v.alert);
}

void TheTable() {
	Client host = HostWith({{1, "Akira"}, {2, "Kansai Ryu"}, {3, "Far"}, {4, "Modded"}}, "patch=other");
	host.OnMembers(0, 0, Peers({{0, 1, true, kRttUnknown, "Host"}, {1, 1, true, 38, "Akira"}, {2, 1, true, 112, "Kansai Ryu"},
	                         {3, 1, true, kRttUnknown, "Far"}, {4, 1, true, 64, "Modded"}, {5, 1, true, 201, "Future"}}));
	host.OnLine(5, "room 2 hello abc Future");
	Around around;
	around.code = "7K3M0X1RT9PZ";
	ui::TableView v = Present(&host, around);
	CHECK(v.stage == TableStage::Lobby);
	CHECK(v.isHost);
	CHECK_EQ(v.seat, 0);
	CHECK(v.seats[0].self);
	CHECK_EQ(v.seats[1].name, std::string("Akira"));
	CHECK(v.seats[1].ping == PingBand::Good);
	CHECK(!v.seats[2].open);
	CHECK_EQ(v.line.size(), std::size_t(2));
	CHECK_EQ(v.members.size(), std::size_t(6));
	CHECK(v.members[0].host && v.members[0].self && v.members[0].ping == PingBand::None);
	CHECK_EQ(v.members[1].where, std::string("P2"));
	CHECK_EQ(v.members[2].where, std::string("Line #1"));
	CHECK(v.members[2].ping == PingBand::Fair);
	CHECK(v.members[3].ping == PingBand::Measuring);
	CHECK_EQ(v.members[4].where, std::string("Different game data"));
	CHECK(v.members[4].alert);
	CHECK_EQ(v.members[5].where, std::string("Other Ember version"));
	CHECK(v.members[5].ping == PingBand::Poor);
	CHECK(v.canReady && v.canPick && v.canRole && !v.canStart);
	CHECK_EQ(v.status, std::string("Pick your team, then Ready."));
	CHECK(Carry(&host, [] { TableAction a{TableAction::Kind::Ready}; a.on = true; a.delay = 2; return a; }(), around, 0).kind == Effect::Kind::None);
	v = Present(&host, around);
	CHECK(v.ready);
	CHECK_EQ(v.delay, 2);
	CHECK_EQ(v.status, std::string("Waiting for Akira to get ready."));
	host.OnLine(1, wire::Format(wire::ReadyAsk{true, 0}));
	v = Present(&host, around);
	CHECK(v.canStart);
	CHECK_EQ(v.status, std::string("Everyone is ready: start the match."));
	// Public: the room says so and the bridge is told the list's words.
	around.version = "1-0badf00d";
	around.name = "Host";
	const Effect publish = Carry(&host, [] { TableAction a{TableAction::Kind::SetPublic}; a.on = true; return a; }(), around, 0);
	CHECK(publish.kind == Effect::Kind::Publish);
	CHECK_EQ(publish.text, std::string("1-0badf00d Host"));
	CHECK(Present(&host, around).isPublic);
	// Start: the match is on for the fighters.
	CHECK(Carry(&host, {TableAction::Kind::Start}, around, 0).kind == Effect::Kind::None);
	v = Present(&host, around);
	CHECK(v.stage == TableStage::Playing);
	CHECK_EQ(v.status, std::string("Your match is on."));
	CHECK(!v.canPick && !v.canReady && !v.canRole);
	CHECK_EQ(v.members[2].where, std::string("Line #1"));
	host.OnLine(1, wire::Format(wire::Over{1, Outcome::Side2}));
	v = Present(&host, around);
	CHECK_EQ(v.result, std::string("Match 1: Akira won"));
	CHECK_EQ(v.seats[1].note, std::string("1 win"));
	CHECK_EQ(v.status, std::string("You're #2 in line.")); // Kansai Ryu sat, Far waits first
	// A match whose session could not open says why.
	host.OnLine(2, wire::Format(wire::ReadyAsk{true, 0}));
	host.OnLine(1, wire::Format(wire::ReadyAsk{true, 0}));
	CHECK(host.Start(0));
	host.OnLine(1, wire::Format(wire::Over{2, Outcome::Failed, "no route to Akira"}));
	CHECK_EQ(Present(&host, around).result, std::string("Match 2: could not start: no route to Akira"));
}

void Watching() {
	// A guest in line watches the match; a member who came after the start watches the next.
	Client host = HostWith({{1, "Akira"}, {2, "Me"}});
	host.SetReady(true, 0);
	host.OnLine(1, wire::Format(wire::ReadyAsk{true, 0}));
	CHECK(host.Start(0));
	host.OnLine(3, wire::Format(wire::Hello{kData, "Late"}));
	const auto sends = host.TakeSends();
	Client me = Client::Guest("Me", kData);
	me.OnMembers(0, 2, {{0, 1, true, 30, "Host"}, {1, 1, true, 40, "Akira"}, {2, 1, true, kRttUnknown, "Me"}, {3, 1, true, 80, "Late"}});
	for (const Send& s : sends) me.OnLine(0, s.line);
	const ui::TableView v = Present(&me, {});
	CHECK(v.stage == TableStage::Playing);
	CHECK(!v.isHost);
	CHECK_EQ(v.status, std::string("Watching Host vs Akira."));
	CHECK_EQ(v.members[3].where, std::string("Line #2 \xC2\xB7 watches next"));
	CHECK(v.members[0].ping == PingBand::Good);
	CHECK_EQ(v.members[0].rttMs, 30);
}

} // namespace

int main() {
	Home();
	GuestJoining();
	TheTable();
	Watching();
	std::puts("room presenter: ok");
	return 0;
}
