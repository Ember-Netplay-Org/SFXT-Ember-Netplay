// XNet addresses (BUILD_PLAN XC2, TRANSPORT §3.4): one IN_ADDR per member, the same through every door. A member's own
// XNADDR.ina, what XNetXnAddrToInAddr gives for that XNADDR, the source of its datagrams and the peer name of its
// connections are one value on every other member, and XNetInAddrToXnAddr gives back exactly its 36 bytes. A rejoin is
// a new address and the old one reads LOST; before a seat there is no address at all (PENDING).
#include "xnet_peer.hxx"

#include <memory>
#include <string>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::To;
using xlive::test::XNetPeer;

namespace {

bool SameBytes(const void* a, const void* b, size_t n) { return std::memcmp(a, b, n) == 0; }

std::vector<std::unique_ptr<XNetPeer>> Room(FakeHub& hub, int n) {
	std::vector<std::unique_ptr<XNetPeer>> peers;
	for (int i = 0; i < n; ++i) {
		peers.push_back(std::make_unique<XNetPeer>(hub, 0x0009E2E000000000ull | i, "E2E-" + std::to_string(i)));
		peers.back()->Start();
		hub.Pump();
	}
	return peers;
}

void PendingBeforeSeat() {
	FakeHub hub(11);
	XNetPeer peer(hub, 0x0009E2E000000001ull, "E2E-1");
	XNADDR x{};
	std::memset(&x, 0xCC, sizeof x);
	const XNADDR untouched = x;
	// No link yet, then a link with no SEAT delivered: PENDING both times, and the caller's XNADDR is left alone.
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kXnAddrPending);
	peer.Start();
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kXnAddrPending);
	CHECK(x == untouched);
	hub.Pump();
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kTitleXnAddrFlags);
	CHECK_EQ(kTitleXnAddrFlags, 0x66u);
	CHECK(x == MemberXnAddr(0, kMinGen, hub.roomNonce()));
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kTitleXnAddrFlags);   // stable
	// The game polls 73 every tick: one I10 line per change of answer, not per call.
	CHECK_EQ(peer.CountLines("XNetGetTitleXnAddr -> 0x0"), 1u);
	CHECK_EQ(peer.CountLines("XNetGetTitleXnAddr -> 0x66"), 1u);
	CHECK_EQ(peer.As([] { return api::XNetGetTitleXnAddr(nullptr); }), kXnAddrPending);
}

void OneAddressPerMember() {
	FakeHub hub(5);
	auto peers = Room(hub, 4);
	const size_t n = peers.size();
	std::vector<SOCKET> vdp(n), listener(n);
	for (size_t i = 0; i < n; ++i) {
		vdp[i] = peers[i]->OpenVdp(kPortGame);
		listener[i] = peers[i]->Listen(kPortGame);
	}
	// Every member sends a datagram to every other and dials every earlier one: the full mesh of TRANSPORT §3.5 (the
	// later joiner dials), with the game's connect steps (XNetXnAddrToInAddr, XNetConnect, CONNECTED, then the socket;
	// TRANSPORT §3.1). Two members that both dial each other get one connection (sockets_test SimultaneousOpen).
	std::vector<std::vector<SOCKET>> dialled(n, std::vector<SOCKET>(n, INVALID_SOCKET));
	for (size_t from = 0; from < n; ++from) {
		for (size_t to = 0; to < n; ++to) {
			if (from == to) continue;
			XNetPeer& sender = *peers[from];
			const XNADDR target = peers[to]->XnAddr();
			IN_ADDR ina{};
			CHECK_EQ(sender.As([&] { return api::XNetXnAddrToInAddr(&target, nullptr, &ina); }), 0);
			CHECK_EQ(ina.s_addr, target.ina.s_addr);
			CHECK_EQ(sender.As([&] { return api::XNetConnect(ina); }), 0);
			CHECK_EQ(sender.As([&] { return api::XNetGetConnectStatus(ina); }), kConnectConnected);
			sockaddr_in addr = To(ina, kPortGame);
			const char payload[1] = {static_cast<char>(from)};
			CHECK_EQ(sender.As([&] {
				return api::XSocketSendTo(vdp[from], payload, 1, 0, reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
			}), 1);
			if (from < to) continue;
			SOCKET tcp = sender.Open(SOCK_STREAM, IPPROTO_TCP, kPortGame);
			CHECK_EQ(sender.As([&] {
				return api::XSocketConnect(tcp, reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
			}), SOCKET_ERROR);
			CHECK_EQ(sender.LastError(), WSAEWOULDBLOCK);
			dialled[from][to] = tcp;
		}
	}
	hub.Pump();

	for (size_t to = 0; to < n; ++to) {
		XNetPeer& receiver = *peers[to];
		for (size_t k = 0; k + 1 < n; ++k) {
			// The datagram's source is the sender's own XNADDR.ina.
			char buf[4];
			sockaddr_in from{};
			INT fromlen = sizeof from;
			CHECK_EQ(receiver.As([&] {
				return api::XSocketRecvFrom(vdp[to], buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fromlen);
			}), 1);
			const size_t sender = static_cast<size_t>(buf[0]);
			CHECK_EQ(fromlen, static_cast<INT>(sizeof from));
			CHECK_EQ(from.sin_addr.s_addr, peers[sender]->XnAddr().ina.s_addr);
			CHECK_EQ(ntohs(from.sin_port), kPortGame);
			if (k + 1 + to >= n) continue;   // only the later members dialled this one

			// The accepted connection's peer name is a member's own XNADDR.ina, and XNetInAddrToXnAddr gives back the
			// 36 bytes that member's XNetGetTitleXnAddr returns.
			sockaddr_in peer{};
			INT peerlen = sizeof peer;
			SOCKET accepted = receiver.As([&] {
				return api::XSocketAccept(listener[to], reinterpret_cast<sockaddr*>(&peer), &peerlen);
			});
			CHECK(accepted != INVALID_SOCKET);
			sockaddr_in named{};
			INT namedlen = sizeof named;
			CHECK_EQ(receiver.As([&] {
				return api::XSocketGetPeerName(accepted, reinterpret_cast<sockaddr*>(&named), &namedlen);
			}), 0);
			CHECK_EQ(named.sin_addr.s_addr, peer.sin_addr.s_addr);
			CHECK_EQ(named.sin_port, peer.sin_port);
			XNADDR back{};
			CHECK_EQ(receiver.As([&] { return api::XNetInAddrToXnAddr(named.sin_addr, &back, nullptr); }), 0);
			bool known = false;
			for (const auto& p : peers) {
				XNADDR own{};
				CHECK_EQ(p->As([&] { return api::XNetGetTitleXnAddr(&own); }), kTitleXnAddrFlags);
				if (own.ina.s_addr != named.sin_addr.s_addr) continue;
				CHECK(SameBytes(&back, &own, sizeof own));
				known = true;
			}
			CHECK(known);
		}
		CHECK_EQ(receiver.As([&] {
			char buf[4];
			return api::XSocketRecvFrom(vdp[to], buf, sizeof buf, 0, nullptr, nullptr);
		}), SOCKET_ERROR);
		CHECK_EQ(receiver.LastError(), WSAEWOULDBLOCK);
	}
	hub.Pump();

	// The dialler's side names the member it dialled, at :1000.
	for (size_t from = 0; from < n; ++from) {
		for (size_t to = 0; to < from; ++to) {
			sockaddr_in named{};
			INT namedlen = sizeof named;
			CHECK_EQ(peers[from]->As([&] {
				return api::XSocketGetPeerName(dialled[from][to], reinterpret_cast<sockaddr*>(&named), &namedlen);
			}), 0);
			CHECK_EQ(named.sin_addr.s_addr, peers[to]->Ina().s_addr);
			CHECK_EQ(ntohs(named.sin_port), kPortGame);
		}
	}

	// An XNADDR this room never had does not map, and neither does its IN_ADDR.
	XNADDR stranger = MemberXnAddr(5, 9, hub.roomNonce());
	IN_ADDR ina{};
	CHECK_EQ(peers[0]->As([&] { return api::XNetXnAddrToInAddr(&stranger, nullptr, &ina); }), WSAEINVAL);
	XNADDR out{};
	XNKID kid;
	std::memset(&kid, 0xAB, sizeof kid);
	CHECK_EQ(peers[0]->As([&] { return api::XNetInAddrToXnAddr(stranger.ina, &out, &kid); }), WSAEINVAL);
	CHECK(kid == XNKID{});   // asked for, so cleared: Ember has no per-address key
}

void RejoinIsLost() {
	FakeHub hub(9);
	auto peers = Room(hub, 3);
	XNetPeer& host = *peers[0];
	XNetPeer& leaver = *peers[2];
	const IN_ADDR before = leaver.Ina();
	const XNADDR beforeXna = leaver.XnAddr();
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(before); }), kConnectConnected);

	leaver.bridge.BreakLink();
	hub.Pump();
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(before); }), kConnectLost);
	// A member that left still maps, so a late connect ends at once on LOST rather than after the game's 30 s.
	IN_ADDR mapped{};
	CHECK_EQ(host.As([&] { return api::XNetXnAddrToInAddr(&beforeXna, nullptr, &mapped); }), 0);
	CHECK_EQ(mapped.s_addr, before.s_addr);

	leaver.bridge.Reconnect();
	hub.Pump();
	const IN_ADDR after = leaver.Ina();
	CHECK(after.s_addr != before.s_addr);
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(after); }), kConnectConnected);
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(before); }), kConnectLost);
	XNADDR afterXna{};
	CHECK_EQ(host.As([&] { return api::XNetInAddrToXnAddr(after, &afterXna, nullptr); }), 0);
	CHECK(afterXna == leaver.XnAddr());
	CHECK(afterXna != beforeXna);

	// A room address nobody holds yet may still be on its way (PENDING); anything else is not a member (LOST).
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(MemberInAddr(4, 1)); }), kConnectPending);
	IN_ADDR loopback{};
	loopback.s_addr = htonl(INADDR_LOOPBACK);
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(loopback); }), kConnectLost);
	CHECK_EQ(host.As([&] { return api::XNetUnregisterInAddr(after); }), 0);
	CHECK_EQ(host.As([&] { return api::XNetGetConnectStatus(after); }), kConnectConnected);   // the mapping stays
	// Polled every tick while connecting: logged once per change of answer.
	CHECK_EQ(host.CountLines("XNetGetConnectStatus 0.0.1.3 -> 2"), 1u);
	CHECK_EQ(host.CountLines("XNetGetConnectStatus 0.0.1.3 -> 3"), 1u);
}

void FixedAnswers() {
	FakeHub hub;
	XNetPeer peer(hub, 0x0009E2E000000002ull, "E2E-2");
	XNetStartupParams params{};
	params.cfgSizeOfStruct = sizeof params;
	params.cfgSockMaxDgramSockets = 8;
	params.cfgSockMaxStreamSockets = 16;
	CHECK_EQ(peer.As([&] { return api::XNetStartup(&params); }), 0);
	CHECK_EQ(peer.As([] { return api::XNetCleanup(); }), 0);
	CHECK_EQ(api::XNetStartup(&params), 0);   // no context yet (before XLiveInitializeEx): still never fails boot
	CHECK_EQ(api::XNetGetEthernetLinkStatus(), 0x0Bu);

	char buf[kInAddrStringSize];
	CHECK_EQ(api::XNetInAddrToString(MemberInAddr(0, 1), buf, sizeof buf), 0);
	CHECK_EQ(std::string(buf), "0.0.1.1");
	IN_ADDR all{};
	all.s_addr = INADDR_BROADCAST;
	CHECK_EQ(api::XNetInAddrToString(all, buf, sizeof buf), 0);
	CHECK_EQ(std::string(buf), "255.255.255.255");
	IN_ADDR mixed{};
	mixed.S_un.S_un_b = {10, 231, 0, 99};
	CHECK_EQ(api::XNetInAddrToString(mixed, buf, sizeof buf), 0);
	CHECK_EQ(std::string(buf), "10.231.0.99");
	char small[8];
	std::memset(small, 'x', sizeof small);
	CHECK_EQ(api::XNetInAddrToString(mixed, small, sizeof small), WSAEMSGSIZE);
	CHECK_EQ(small[0], '\0');
	CHECK_EQ(api::XNetInAddrToString(mixed, buf, 12), 0);   // "10.231.0.99" and its NUL: exactly 12
	CHECK_EQ(api::XNetInAddrToString(mixed, nullptr, 16), WSAEFAULT);
}

} // namespace

int main() {
	PendingBeforeSeat();
	OneAddressPerMember();
	RejoinIsLost();
	FixedAnswers();
	return 0;
}
