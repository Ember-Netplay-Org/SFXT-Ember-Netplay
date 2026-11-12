// Seats and member addresses (BUILD_PLAN §2 I1): seat/gen give IN_ADDR and XNADDR exactly, every member sees the same
// bytes for everyone, IN_ADDR and XNADDR look each other up, and a rejoin is a new address while the old one stays
// LOST. Several members run in one process on the fake hub, each with its own Context.
#include "Api.hxx"
#include "Context.hxx"
#include "fake_transport.hxx"
#include "test_support.hxx"

#include <memory>
#include <string>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::fake::FakeTransport;

namespace {

// Api.hxx is frozen with the Win32 parameter lists. XD's thunks pop exactly these bytes; the six exports whose compat
// cleanup is wrong are pinned here to the ret sizes XLIVE_API §1.6 measured, so a signature slip fails the build.
template <typename R, typename... A>
constexpr size_t ArgBytes(R (*)(A...)) { return (size_t{0} + ... + ((sizeof(A) + 3) & ~size_t{3})); }
static_assert(ArgBytes(&api::XNetInAddrToString) == 0x0C, "62 ret 0xC");
static_assert(ArgBytes(&api::XWSAFDIsSet) == 0x08, "34 ret 8");
static_assert(ArgBytes(&api::XStorageBuildServerPathByXuid) == 0x20, "5309 ret 0x20");
static_assert(ArgBytes(&api::XUserFindUsers) == 0x1C, "5377 ret 0x1C");
static_assert(ArgBytes(&api::XUserEstimateRankForRating) == 0x14, "5346 ret 0x14");
static_assert(ArgBytes(&api::XShowMessageBoxUI) == 0x24, "5266 ret 0x24");
bool SameBytes(const void* a, const void* b, size_t n) { return std::memcmp(a, b, n) == 0; }

// One xlive on the fake hub.
struct Peer : ITransportListener {
	Peer(FakeHub& hub, uint64_t xuid, const char* name, uint8_t requestedSeat = link::kAnySeat) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.settings.requestedSeat = requestedSeat;
		context.AddListener(this);
		context.log.SetSink([this](const std::string& line) { lines.push_back(line); });
	}
	void Start() { context.Start(bridge); }
	void OnDeny(link::DenyReason reason) override { denied = reason; }
	void OnLine(uint8_t srcSeat, const std::string& utf8) override { received.push_back(std::to_string(srcSeat) + " " + utf8); }

	FakeTransport bridge;
	Context context;
	std::optional<link::DenyReason> denied;
	std::vector<std::string> lines;
	std::vector<std::string> received;
};

void AddressesFollowI1() {
	IN_ADDR host = MemberInAddr(0, 1);
	const uint8_t hostBytes[4] = {0, 0, 1, 1};
	CHECK(SameBytes(&host, hostBytes, 4));
	IN_ADDR last = MemberInAddr(5, 255);
	const uint8_t lastBytes[4] = {0, 0, 255, 6};
	CHECK(SameBytes(&last, lastBytes, 4));
	for (uint8_t seat = 0; seat < kMaxMembers; ++seat) {
		for (int gen = kMinGen; gen <= 255; ++gen) {
			IN_ADDR ina = MemberInAddr(seat, static_cast<uint8_t>(gen));
			CHECK(ina.s_addr != 0 && ina.s_addr != INADDR_NONE);
			std::optional<SeatGen> back = DecodeMemberInAddr(ina);
			CHECK(back && back->seat == seat && back->gen == gen);
		}
	}
	IN_ADDR other{};
	other.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(!DecodeMemberInAddr(other));
	other.S_un.S_un_b = {0, 0, 1, 7};   // seat 6: past the cap
	CHECK(!DecodeMemberInAddr(other));
	other.S_un.S_un_b = {0, 0, 0, 1};   // generation 0 is never handed out
	CHECK(!DecodeMemberInAddr(other));

	link::RoomNonce nonce = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
	XNADDR x = MemberXnAddr(2, 7, nonce);
	const uint8_t expected[36] = {
		0, 0, 7, 3,                     // ina
		0, 0, 7, 3,                     // inaOnline
		0x03, 0xE8,                     // wPortOnline = htons(1000)
		'E', 'M', 0, 0, 7, 2,           // abEnet
		0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 2, 7, 'S', 'F', 'X', 'T', 0, 0, 0, 0, 0, 0,   // abOnline
	};
	CHECK(SameBytes(&x, expected, sizeof expected));
}

void EveryPeerSeesTheSameRoom() {
	FakeHub hub(7);
	std::vector<std::unique_ptr<Peer>> peers;
	for (int i = 0; i < 4; ++i) {
		peers.push_back(std::make_unique<Peer>(hub, 0x0009E2E000000000ull | i, ("Player" + std::to_string(i)).c_str()));
		peers.back()->Start();
		hub.Pump();
	}
	for (size_t i = 0; i < peers.size(); ++i) {
		const Members& members = peers[i]->context.members;
		std::optional<MemberRecord> self = members.Self();
		CHECK(self);
		CHECK_EQ(self->seat, i);   // lowest free seat, in join order
		CHECK_EQ(self->gen, kMinGen);
		CHECK(members.RoomNonce() == hub.roomNonce());
		std::vector<MemberRecord> up = members.Up();
		CHECK_EQ(up.size(), 4u);
		for (const MemberRecord& m : up) {
			// What the hub sent is what I1 computes, on every peer.
			IN_ADDR ina = MemberInAddr(m.seat, m.gen);
			CHECK_EQ(m.ina.s_addr, ina.s_addr);
			// BETA4: the XNADDR it publishes is its identity XNADDR (its XUID), never the seat's I1 one.
			CHECK(m.xnaddr == IdentityXnAddr(m.xuid));
			CHECK(!members.ByXnAddr(MemberXnAddr(m.seat, m.gen, hub.roomNonce())));
			CHECK_EQ(m.xuid, 0x0009E2E000000000ull | m.seat);
			CHECK_EQ(m.name, "Player" + std::to_string(m.seat));
			// IN_ADDR and XNADDR find each other.
			std::optional<MemberRecord> byIna = members.ByInAddr(m.ina);
			std::optional<MemberRecord> byXna = members.ByXnAddr(m.xnaddr);
			CHECK(byIna && byXna);
			CHECK(byIna->xnaddr == m.xnaddr);
			CHECK_EQ(byXna->ina.s_addr, m.ina.s_addr);
			CHECK_EQ(members.StateOf(m.ina), MemberState::Up);
			std::optional<MemberRecord> bySeat = members.BySeat(m.seat);
			CHECK(bySeat && bySeat->xnaddr == m.xnaddr);
		}
	}
	// An address of the room's form that no one holds yet is unknown, not lost.
	CHECK_EQ(peers[0]->context.members.StateOf(MemberInAddr(4, 1)), MemberState::Unknown);
	CHECK(!peers[0]->context.members.BySeat(4));
	CHECK_EQ(peers[0]->lines.front(), std::string("[0] xlive: link up"));
	CHECK_EQ(peers[0]->lines[1], std::string("[0] xlive: link seat 0 1"));

	// The rtt in a MEMBER update reaches every view.
	hub.SetRtt(2, 37);
	hub.Pump();
	for (const auto& p : peers) CHECK_EQ(p->context.members.BySeat(2)->rttMs, 37);

	// Lines reach the one seat named, or every other member.
	peers[1]->context.transport->SendLine(3, "bslots 1 2");
	peers[0]->context.transport->SendLine(link::kAllOthers, "bend 1");
	hub.Pump();
	CHECK(peers[3]->received == (std::vector<std::string>{"1 bslots 1 2", "0 bend 1"}));
	CHECK(peers[2]->received == std::vector<std::string>{"0 bend 1"});
	CHECK(peers[0]->received.empty());
}

void RejoinIsANewAddress() {
	FakeHub hub(3);
	std::vector<std::unique_ptr<Peer>> peers;
	for (int i = 0; i < 3; ++i) {
		peers.push_back(std::make_unique<Peer>(hub, 0x0009000000000100ull + i, "P"));
		peers.back()->Start();
	}
	hub.Pump();
	Peer& leaver = *peers[2];
	IN_ADDR before = leaver.context.members.Self()->ina;
	XNADDR beforeXna = leaver.context.members.Self()->xnaddr;

	leaver.bridge.BreakLink();
	hub.Pump();
	CHECK(!leaver.context.members.Self());
	CHECK_EQ(leaver.context.members.StateOf(before), MemberState::Left);
	for (int i = 0; i < 2; ++i) {
		const Members& members = peers[i]->context.members;
		CHECK_EQ(members.StateOf(before), MemberState::Left);
		CHECK(!members.BySeat(2));
		CHECK_EQ(members.Up().size(), 2u);
	}

	leaver.bridge.Reconnect();
	hub.Pump();
	std::optional<MemberRecord> after = leaver.context.members.Self();
	CHECK(after);
	CHECK_EQ(after->seat, 2);   // the lowest free seat again
	CHECK_EQ(after->gen, 2);    // its second handout
	CHECK(after->ina.s_addr != before.s_addr);
	CHECK(after->xnaddr == beforeXna);   // BETA4: one XNADDR per machine; the IN_ADDR is what a rejoin renews
	for (int i = 0; i < 2; ++i) {
		const Members& members = peers[i]->context.members;
		CHECK_EQ(members.StateOf(before), MemberState::Left);   // a stale peer of the old address never matches
		CHECK_EQ(members.StateOf(after->ina), MemberState::Up);
		CHECK(members.BySeat(2)->xnaddr == after->xnaddr);
		CHECK_EQ(members.ByXnAddr(beforeXna)->ina.s_addr, after->ina.s_addr);   // the member up wins
		CHECK(!members.ByInAddr(before)->up);
		CHECK_EQ(members.Up().size(), 3u);
	}

	// A member up on a seat with a newer generation ends the older one even when its down was never seen.
	Members view;
	link::Member first;
	first.seat = 1;
	first.gen = 4;
	first.up = true;
	first.ina = MemberInAddr(1, 4);
	view.OnMember(first);
	link::Member second = first;
	second.gen = 5;
	second.ina = MemberInAddr(1, 5);
	view.OnMember(second);
	CHECK_EQ(view.StateOf(first.ina), MemberState::Left);
	CHECK_EQ(view.StateOf(second.ina), MemberState::Up);
}

void HubRulesHold() {
	FakeHub hub;
	// Hub mode: a requested seat is honoured when free.
	Peer five(hub, 0x0009000000000005ull, "Five", 5);
	five.Start();
	Peer any(hub, 0x0009000000000006ull, "Any");
	any.Start();
	hub.Pump();
	CHECK_EQ(five.context.members.Self()->seat, 5);
	CHECK_EQ(any.context.members.Self()->seat, 0);

	// A duplicate XUID is refused.
	Peer twin(hub, 0x0009000000000005ull, "Twin");
	twin.Start();
	hub.Pump();
	CHECK(twin.denied && *twin.denied == link::DenyReason::DuplicateXuid);
	CHECK(!twin.context.members.Self());

	// Six members fill the room; a seventh is told FULL.
	std::vector<std::unique_ptr<Peer>> more;
	for (int i = 0; i < 4; ++i) {
		more.push_back(std::make_unique<Peer>(hub, 0x0009000000000010ull + i, "More"));
		more.back()->Start();
	}
	hub.Pump();
	CHECK_EQ(hub.Seats().size(), 6u);
	Peer seventh(hub, 0x0009000000000020ull, "Seventh");
	seventh.Start();
	hub.Pump();
	CHECK(seventh.denied && *seventh.denied == link::DenyReason::Full);
	CHECK_EQ(hub.Seats().size(), 6u);
	CHECK_EQ(five.context.members.Up().size(), 6u);
}

void ContextScopes() {
	Context a, b, process;
	CHECK(Context::Current() == nullptr);
	Context::SetProcess(&process);
	CHECK(Context::Current() == &process);   // a game thread that never opened a scope
	{
		Context::Scope outer(a);
		CHECK(Context::Current() == &a);
		{
			Context::Scope inner(b);
			CHECK(Context::Current() == &b);
		}
		CHECK(Context::Current() == &a);
	}
	CHECK(Context::Current() == &process);
	Context::SetProcess(nullptr);
	CHECK(Context::Current() == nullptr);
}

} // namespace

int main() {
	AddressesFollowI1();
	EveryPeerSeesTheSameRoom();
	RejoinIsANewAddress();
	HubRulesHold();
	ContextScopes();
	std::puts("Members passed");
	return 0;
}
