// XNet and XSockets with no game traffic (BUILD_PLAN XC2; PIVOT_SF4_STYLE.md): the title's address before and after a
// seat, the peer calls that know no peer, the game's bring-up in trace order, nothing reaching another member, a
// refused connect's readiness, and the blocking QoS socket that a close wakes.
#include "xnet_peer.hxx"

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::To;
using xlive::test::XNetPeer;

namespace {

constexpr int kSockVdp = kIpprotoVdp;

std::vector<std::unique_ptr<XNetPeer>> Room(FakeHub& hub, int n) {
	std::vector<std::unique_ptr<XNetPeer>> peers;
	for (int i = 0; i < n; ++i) {
		peers.push_back(std::make_unique<XNetPeer>(hub, 0x0009E2E000000000ull | i, "E2E-" + std::to_string(i)));
		peers.back()->Start();
		hub.Pump();
	}
	return peers;
}

// Which of read, write and except one select (zero timeout, as the game passes) reports for s.
Readiness Poll(XNetPeer& peer, SOCKET s) {
	return peer.As([&] {
		fd_set r, w, e;
		FD_ZERO(&r);
		FD_ZERO(&w);
		FD_ZERO(&e);
		FD_SET(s, &r);
		FD_SET(s, &w);
		FD_SET(s, &e);
		const timeval zero{0, 0};
		INT count = api::XSocketSelect(0, &r, &w, &e, &zero);
		CHECK(count >= 0);
		Readiness ready{api::XWSAFDIsSet(s, &r) != 0, api::XWSAFDIsSet(s, &w) != 0, api::XWSAFDIsSet(s, &e) != 0};
		CHECK_EQ(count, (ready.read ? 1 : 0) + (ready.write ? 1 : 0) + (ready.except ? 1 : 0));
		return ready;
	});
}

bool Is(Readiness r, bool read, bool write, bool except) {
	return r.read == read && r.write == write && r.except == except;
}

// The bring-up asks for the title address until it is seated: PENDING before, the I1 XNADDR after, one line per change.
void TitleAddress() {
	FakeHub hub(11);
	XNetPeer peer(hub, 0x0009E2E000000001ull, "E2E-1");
	XNADDR x{};
	std::memset(&x, 0xCC, sizeof x);
	const XNADDR untouched = x;
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kXnAddrPending);
	peer.Start();
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kXnAddrPending);
	CHECK(x == untouched);
	hub.Pump();
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kTitleXnAddrFlags);
	CHECK_EQ(kTitleXnAddrFlags, 0x66u);
	CHECK(x == MemberXnAddr(0, kMinGen, hub.roomNonce()));
	CHECK_EQ(peer.As([&] { return api::XNetGetTitleXnAddr(&x); }), kTitleXnAddrFlags);   // stable
	CHECK_EQ(peer.CountLines("XNetGetTitleXnAddr -> 0x0"), 1u);
	CHECK_EQ(peer.CountLines("XNetGetTitleXnAddr -> 0x66"), 1u);
	CHECK_EQ(peer.As([] { return api::XNetGetTitleXnAddr(nullptr); }), kXnAddrPending);

	char quad[kInAddrStringSize];
	CHECK_EQ(api::XNetInAddrToString(peer.Ina(), quad, sizeof quad), 0);
	CHECK_EQ(std::string(quad), std::string("0.0.1.1"));
	CHECK_EQ(api::XNetInAddrToString(peer.Ina(), quad, 4), WSAEMSGSIZE);
	CHECK_EQ(api::XNetGetEthernetLinkStatus(), kEthernetLinkStatus);
}

// The peer calls were the game's online flow's: even a member of this room maps to nothing, a connect fails at once
// and its status is LOST, so a caller gives up instead of waiting out its 30 s.
void NoPeerIsKnown() {
	FakeHub hub(5);
	auto peers = Room(hub, 2);
	XNetPeer& host = *peers[0];
	const XNADDR guest = peers[1]->XnAddr();
	host.As([&] {
		IN_ADDR ina{};
		CHECK_EQ(api::XNetXnAddrToInAddr(&guest, nullptr, &ina), WSAEINVAL);
		XNADDR back{};
		XNKID key;
		std::memset(&key, 0xAA, sizeof key);
		CHECK_EQ(api::XNetInAddrToXnAddr(guest.ina, &back, &key), WSAEINVAL);
		CHECK(key == XNKID{});
		CHECK(api::XNetConnect(guest.ina) != 0);
		CHECK_EQ(api::XNetGetConnectStatus(guest.ina), kConnectLost);
		CHECK_EQ(api::XNetUnregisterInAddr(guest.ina), 0);
		return 0;
	});
	CHECK(host.HasLine("XNetConnect 0.0.1.2 -> 10022"));
}

void BringUpInTraceOrder() {
	FakeHub hub(1);
	XNetPeer host(hub, 0x0009E2E000000000ull, "E2E-0");
	host.Start();
	hub.Pump();
	host.As([&] {
		WSADATA data;
		CHECK_EQ(api::XWSAStartup(MAKEWORD(2, 2), &data), 0);
		CHECK_EQ(data.wVersion, MAKEWORD(2, 2));

		// TRACE_SPEC §2.2 / TRANSPORT §1.3: :1002 (VDP, blocking), :1000 VDP, :1000 TCP listen 16, :1001 UDP broadcast.
		sockaddr_in any{};
		any.sin_family = AF_INET;
		auto bind = [&](SOCKET s, uint16_t port) {
			any.sin_port = htons(port);
			return api::XSocketBind(s, reinterpret_cast<const sockaddr*>(&any), sizeof any);
		};
		ULONG on = 1, off = 0;
		SOCKET ping = api::XSocketCreate(AF_INET, SOCK_DGRAM, kSockVdp);
		CHECK(ping != INVALID_SOCKET);
		CHECK_EQ(api::XSocketIOCTLSocket(ping, FIONBIO, &on), 0);    // SocketPolicyVDP::vf0
		CHECK_EQ(api::XSocketIOCTLSocket(ping, FIONBIO, &off), 0);   // Socket::vf13(1): blocking
		CHECK_EQ(bind(ping, kPortPing), 0);
		SOCKET vdp = api::XSocketCreate(AF_INET, SOCK_DGRAM, kSockVdp);
		CHECK_EQ(api::XSocketIOCTLSocket(vdp, FIONBIO, &on), 0);
		CHECK_EQ(bind(vdp, kPortGame), 0);
		SOCKET tcp = api::XSocketCreate(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		CHECK_EQ(api::XSocketIOCTLSocket(tcp, FIONBIO, &on), 0);
		const int one = 1;
		CHECK_EQ(api::XSocketSetSockOpt(tcp, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), 4), 0);
		CHECK_EQ(bind(tcp, kPortGame), 0);
		CHECK_EQ(api::XSocketListen(tcp, 16), 0);
		SOCKET udp = api::XSocketCreate(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		CHECK_EQ(api::XSocketIOCTLSocket(udp, FIONBIO, &on), 0);
		CHECK_EQ(api::XSocketSetSockOpt(udp, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), 4), 0);
		CHECK_EQ(bind(udp, kPortBroadcast), 0);
		CHECK(ping != vdp && vdp != tcp && tcp != udp);

		// Namespaces are per protocol: a second VDP :1000 is taken, a second TCP :1000 binds (an outgoing
		// connection, C:0x7C4FF0) but cannot listen beside the listener.
		SOCKET vdp2 = api::XSocketCreate(AF_INET, SOCK_DGRAM, kSockVdp);
		CHECK_EQ(bind(vdp2, kPortGame), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEADDRINUSE);
		SOCKET tcp2 = api::XSocketCreate(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		CHECK_EQ(bind(tcp2, kPortGame), 0);
		CHECK_EQ(api::XSocketListen(tcp2, 16), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEADDRINUSE);
		CHECK_EQ(bind(tcp2, kPortGame), SOCKET_ERROR);   // already bound
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEINVAL);

		// The protocol triples (D13): anything else is refused.
		CHECK(api::XSocketCreate(AF_INET, SOCK_RAW, 0) == INVALID_SOCKET);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAESOCKTNOSUPPORT);
		CHECK(api::XSocketCreate(AF_INET, SOCK_DGRAM, IPPROTO_TCP) == INVALID_SOCKET);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEPROTONOSUPPORT);
		CHECK(api::XSocketCreate(AF_INET6, SOCK_DGRAM, kSockVdp) == INVALID_SOCKET);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEAFNOSUPPORT);

		// Nothing queued: WOULDBLOCK, never 0 (0 would read as a closed peer).
		char buf[32];
		CHECK_EQ(api::XSocketRecvFrom(vdp, buf, sizeof buf, 0, nullptr, nullptr), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEWOULDBLOCK);
		SOCKET none = api::XSocketAccept(tcp, nullptr, nullptr);
		CHECK(none == INVALID_SOCKET);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEWOULDBLOCK);
		ULONG readable = 9;
		CHECK_EQ(api::XSocketIOCTLSocket(vdp, FIONREAD, &readable), 0);
		CHECK_EQ(readable, 0u);

		// SO_TYPE / SO_ERROR (ordinal 8, D22).
		int type = 0;
		INT len = sizeof type;
		CHECK_EQ(api::XSocketGetSockOpt(tcp, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &len), 0);
		CHECK_EQ(type, SOCK_STREAM);
		CHECK_EQ(api::XSocketGetSockOpt(vdp, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &len), 0);
		CHECK_EQ(type, SOCK_DGRAM);
		CHECK_EQ(api::XSocketGetSockOpt(vdp, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&type), &len), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOPROTOOPT);

		// A listener and a datagram socket as the game polls them: writable only (a datagram is always sent).
		CHECK(Is(Poll(host, tcp), false, false, false));
		CHECK(Is(Poll(host, vdp), false, true, false));

		for (SOCKET s : {ping, vdp, tcp, udp, vdp2, tcp2}) CHECK_EQ(api::XSocketClose(s), 0);
		CHECK_EQ(api::XSocketClose(vdp), SOCKET_ERROR);   // a handle is never reused
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOTSOCK);
		CHECK_EQ(api::XWSACleanup(), 0);
		return 0;
	});
	CHECK(host.HasLine("XSocketListen"));
	CHECK(host.HasLine("XSocketBind"));
}

// Two members of one room: what one sends reaches no one (the room's battles are GGPO's, through the bridge on their own
// ports), a connect is refused, and nothing ever arrives.
void NoOneIsReached() {
	FakeHub hub(2);
	auto peers = Room(hub, 2);
	XNetPeer& host = *peers[0];
	XNetPeer& guest = *peers[1];
	SOCKET hostVdp = host.OpenVdp(kPortGame);
	SOCKET guestVdp = guest.OpenVdp(kPortGame);
	SOCKET hostUdp = host.Open(SOCK_DGRAM, IPPROTO_UDP, kPortBroadcast);

	const char payload[4] = {1, 2, 3, 4};
	sockaddr_in to = To(guest.Ina(), kPortGame);
	CHECK_EQ(host.As([&] {
		return api::XSocketSendTo(hostVdp, payload, sizeof payload, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
	}), static_cast<INT>(sizeof payload));
	CHECK_EQ(host.As([&] { return api::XSocketSendTo(hostVdp, payload, 4, 0, nullptr, 0); }), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAEDESTADDRREQ);
	// A broadcast needs SO_BROADCAST first, as in Winsock.
	IN_ADDR all{};
	all.s_addr = INADDR_BROADCAST;
	sockaddr_in everyone = To(all, kPortBroadcast);
	CHECK_EQ(host.As([&] {
		return api::XSocketSendTo(hostUdp, payload, 4, 0, reinterpret_cast<const sockaddr*>(&everyone), sizeof everyone);
	}), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAEACCES);
	hub.Advance(100);
	char buf[8];
	CHECK_EQ(guest.As([&] { return api::XSocketRecvFrom(guestVdp, buf, sizeof buf, 0, nullptr, nullptr); }), SOCKET_ERROR);
	CHECK_EQ(guest.LastError(), WSAEWOULDBLOCK);

	// A connect is refused: WOULDBLOCK, then readable and in the except set, SO_ERROR says why once, and the socket's
	// recv and send say it too.
	SOCKET tcp = host.Open(SOCK_STREAM, IPPROTO_TCP, kPortGame);
	sockaddr_in lobby = To(guest.Ina(), kPortGame);
	CHECK_EQ(host.As([&] { return api::XSocketConnect(tcp, reinterpret_cast<const sockaddr*>(&lobby), sizeof lobby); }),
		SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAEWOULDBLOCK);
	CHECK(Is(Poll(host, tcp), true, false, true));
	host.As([&] {
		int error = 0;
		INT len = sizeof error;
		CHECK_EQ(api::XSocketGetSockOpt(tcp, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len), 0);
		CHECK_EQ(error, WSAECONNREFUSED);
		CHECK_EQ(api::XSocketGetSockOpt(tcp, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len), 0);
		CHECK_EQ(error, 0);
		CHECK_EQ(api::XSocketRecv(tcp, buf, sizeof buf, 0), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAECONNREFUSED);
		CHECK_EQ(api::XSocketSend(tcp, payload, 4, 0), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAECONNREFUSED);
		CHECK_EQ(api::XSocketConnect(tcp, reinterpret_cast<const sockaddr*>(&lobby), sizeof lobby), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEISCONN);
		sockaddr_in peer{};
		INT peerlen = sizeof peer;
		CHECK_EQ(api::XSocketGetPeerName(tcp, reinterpret_cast<sockaddr*>(&peer), &peerlen), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOTCONN);
		return 0;
	});
	// A blocking connect says the refusal itself.
	SOCKET blocking = host.As([] { return api::XSocketCreate(AF_INET, SOCK_STREAM, IPPROTO_TCP); });
	CHECK_EQ(host.As([&] { return api::XSocketConnect(blocking, reinterpret_cast<const sockaddr*>(&lobby), sizeof lobby); }),
		SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAECONNREFUSED);
}

// The QoS receiver thread blocks in recvfrom on :1002 and XSocketClose from the main thread wakes it (WSAEINTR), which
// is how the game stops it. A select with a timeout and nothing ready returns 0 when the time is up.
void BlockingPingSocket() {
	FakeHub hub(7);
	auto peers = Room(hub, 1);
	XNetPeer& host = *peers[0];
	SOCKET ping = host.OpenVdp(kPortPing);
	ULONG off = 0;
	CHECK_EQ(host.As([&] { return api::XSocketIOCTLSocket(ping, FIONBIO, &off); }), 0);

	auto waitBlocked = [&] {
		for (int i = 0; i < 5000 && host.sockets->Waiting() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
		CHECK_EQ(host.sockets->Waiting(), 1u);
	};

	std::atomic<INT> result{0};
	std::atomic<INT> error{0};
	std::thread stopped([&] {
		char buf[32];
		host.As([&] {
			result = api::XSocketRecvFrom(ping, buf, sizeof buf, 0, nullptr, nullptr);
			error = api::XSocketWSAGetLastError();   // this thread's own last error
		});
	});
	waitBlocked();
	CHECK_EQ(host.As([&] { return api::XSocketClose(ping); }), 0);
	stopped.join();
	CHECK_EQ(result.load(), SOCKET_ERROR);
	CHECK_EQ(error.load(), WSAEINTR);
	CHECK_EQ(host.sockets->Waiting(), 0u);
	CHECK(host.LastError() != WSAEINTR);   // the main thread's last error is its own

	// A blocking listener's accept waits the same way.
	SOCKET listener = host.Open(SOCK_STREAM, IPPROTO_TCP, kPortGame);
	CHECK_EQ(host.As([&] { return api::XSocketIOCTLSocket(listener, FIONBIO, &off); }), 0);
	CHECK_EQ(host.As([&] { return api::XSocketListen(listener, 16); }), 0);
	std::atomic<SOCKET> accepted{0};
	std::thread accepting([&] { host.As([&] { accepted = api::XSocketAccept(listener, nullptr, nullptr); }); });
	waitBlocked();
	CHECK_EQ(host.As([&] { return api::XSocketClose(listener); }), 0);
	accepting.join();
	CHECK(accepted.load() == INVALID_SOCKET);

	SOCKET vdp = host.OpenVdp(kPortGame);
	const auto start = std::chrono::steady_clock::now();
	const INT ready = host.As([&] {
		fd_set r;
		FD_ZERO(&r);
		FD_SET(vdp, &r);
		const timeval wait{0, 30000};
		return api::XSocketSelect(0, &r, nullptr, nullptr, &wait);
	});
	CHECK_EQ(ready, 0);
	CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(25));
}

} // namespace

int main() {
	TitleAddress();
	NoPeerIsKnown();
	BringUpInTraceOrder();
	NoOneIsReached();
	BlockingPingSocket();
	std::puts("SfxtXliveSockets: ok");
	return 0;
}
