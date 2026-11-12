// XSockets over the fake hub (BUILD_PLAN XC2, TRANSPORT §7.5): the game's bring-up order, the lobby connection with its
// 281-byte JoinRequest through loss and splits, megabyte streams, every way a connection ends, select readiness, the
// blocking QoS socket, datagram volume with the right source on every packet, and the I10 counters.
#include "xnet_peer.hxx"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::fake::LinkScript;
using xlive::test::To;
using xlive::test::XNetPeer;

namespace {

constexpr int kSockVdp = kIpprotoVdp;
constexpr size_t kJoinRequestSize = 281;   // TRACE_SPEC §2.4: the guest's JoinRequest, one TCP segment

std::vector<std::unique_ptr<XNetPeer>> Room(FakeHub& hub, int n) {
	std::vector<std::unique_ptr<XNetPeer>> peers;
	for (int i = 0; i < n; ++i) {
		peers.push_back(std::make_unique<XNetPeer>(hub, 0x0009E2E000000000ull | i, "E2E-" + std::to_string(i)));
		peers.back()->Start();
		hub.Pump();
	}
	return peers;
}

std::vector<uint8_t> Pattern(size_t size, uint8_t seed) {
	std::vector<uint8_t> bytes(size);
	for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t>(i * 31 + seed + (i >> 8));
	return bytes;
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

// A non-blocking dial to member at port; the connect itself always says WOULDBLOCK.
SOCKET Dial(XNetPeer& from, IN_ADDR ina, uint16_t port) {
	SOCKET s = from.Open(SOCK_STREAM, IPPROTO_TCP, kPortGame);
	sockaddr_in to = To(ina, port);
	CHECK_EQ(from.As([&] { return api::XSocketConnect(s, reinterpret_cast<const sockaddr*>(&to), sizeof to); }),
		SOCKET_ERROR);
	CHECK_EQ(from.LastError(), WSAEWOULDBLOCK);
	return s;
}

SOCKET AcceptOne(XNetPeer& peer, SOCKET listener) {
	SOCKET s = peer.As([&] { return api::XSocketAccept(listener, nullptr, nullptr); });
	CHECK(s != INVALID_SOCKET);
	return s;
}

void SendAll(XNetPeer& peer, SOCKET s, const std::vector<uint8_t>& bytes, size_t chunk) {
	for (size_t at = 0; at < bytes.size(); at += chunk) {
		const INT n = static_cast<INT>((std::min)(chunk, bytes.size() - at));
		// Whole buffers, every time: the game never retries a send (SendBuffer::vf3).
		CHECK_EQ(peer.As([&] { return api::XSocketSend(s, reinterpret_cast<const char*>(bytes.data() + at), n, 0); }), n);
	}
}

// Reads until size bytes came, pumping the hub between reads; fails on anything but data or WOULDBLOCK.
std::vector<uint8_t> RecvAll(FakeHub& hub, XNetPeer& peer, SOCKET s, size_t size) {
	std::vector<uint8_t> got;
	char buf[4000];   // the game's RecvBuffer size (TRANSPORT §2.3)
	for (int idle = 0; got.size() < size && idle < 1000;) {
		INT n = peer.As([&] { return api::XSocketRecv(s, buf, sizeof buf, 0); });
		if (n > 0) {
			got.insert(got.end(), buf, buf + n);
			idle = 0;
			continue;
		}
		CHECK_EQ(n, SOCKET_ERROR);
		CHECK_EQ(peer.LastError(), WSAEWOULDBLOCK);
		hub.Advance(1);
		++idle;
	}
	return got;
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

		// SO_TYPE / SO_ERROR (ordinal 8, D22).
		int type = 0;
		INT len = sizeof type;
		CHECK_EQ(api::XSocketGetSockOpt(tcp, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &len), 0);
		CHECK_EQ(type, SOCK_STREAM);
		CHECK_EQ(api::XSocketGetSockOpt(vdp, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &len), 0);
		CHECK_EQ(type, SOCK_DGRAM);
		CHECK_EQ(api::XSocketGetSockOpt(vdp, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&type), &len), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOPROTOOPT);

		for (SOCKET s : {ping, vdp, tcp, udp, vdp2, tcp2}) CHECK_EQ(api::XSocketClose(s), 0);
		CHECK_EQ(api::XSocketClose(vdp), SOCKET_ERROR);   // a handle is never reused
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOTSOCK);
		CHECK_EQ(api::XWSACleanup(), 0);
	});
	CHECK(host.HasLine("XSocketListen"));
	CHECK(host.HasLine("XSocketBind"));
}

void JoinRequestArrivesWhole() {
	FakeHub hub(2);
	auto peers = Room(hub, 2);
	XNetPeer& host = *peers[0];
	XNetPeer& guest = *peers[1];
	// 5 % datagram loss both ways and every TCP frame cut into 7-byte pieces: the stream must not care.
	hub.SetLink(0, 1, LinkScript{2, 0, 5});
	hub.SetLink(1, 0, LinkScript{2, 0, 5});
	hub.SetTcpSplit(7);
	SOCKET listener = host.Listen(kPortGame);

	SOCKET dial = Dial(guest, host.Ina(), kPortGame);
	CHECK(Is(Poll(guest, dial), false, false, false));   // connecting: not writable yet
	// The guest's first send follows the connect at once (TRANSPORT §3.1): queued until ACCEPTED, all of it.
	const std::vector<uint8_t> joinRequest = Pattern(kJoinRequestSize, 0x31);
	SendAll(guest, dial, joinRequest, joinRequest.size());
	char buf[16];
	CHECK_EQ(guest.As([&] { return api::XSocketRecv(dial, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(guest.LastError(), WSAEWOULDBLOCK);   // a recv while connecting is WOULDBLOCK, never ENOTCONN

	CHECK(Is(Poll(host, listener), false, false, false));   // the INCOMING is still on its way (2 ms)
	hub.Advance(5);
	CHECK(Is(Poll(host, listener), true, false, false));   // an INCOMING is pending
	// Host trace order (TRANSPORT §3.2): Accept, GetPeerName x2, XNetInAddrToXnAddr, Select(write), recv.
	sockaddr_in peer{};
	INT peerlen = sizeof peer;
	SOCKET conn = host.As([&] { return api::XSocketAccept(listener, reinterpret_cast<sockaddr*>(&peer), &peerlen); });
	CHECK(conn != INVALID_SOCKET);
	CHECK(Is(Poll(host, listener), false, false, false));
	CHECK_EQ(peer.sin_addr.s_addr, guest.Ina().s_addr);
	CHECK_EQ(ntohs(peer.sin_port), kPortGame);   // the guest bound :1000 before dialling
	for (int i = 0; i < 2; ++i) {
		sockaddr_in named{};
		INT namedlen = sizeof named;
		CHECK_EQ(host.As([&] { return api::XSocketGetPeerName(conn, reinterpret_cast<sockaddr*>(&named), &namedlen); }),
			0);
		CHECK_EQ(named.sin_addr.s_addr, guest.Ina().s_addr);
	}
	XNADDR guestXna{};
	CHECK_EQ(host.As([&] { return api::XNetInAddrToXnAddr(peer.sin_addr, &guestXna, nullptr); }), 0);
	CHECK(guestXna == guest.XnAddr());
	CHECK(Is(Poll(host, conn), false, true, false));
	// Accepted sockets inherit FIONBIO from the listener: an empty recv is WOULDBLOCK.
	CHECK_EQ(host.As([&] { return api::XSocketRecv(conn, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAEWOULDBLOCK);

	hub.Advance(10);
	CHECK(Is(Poll(guest, dial), false, true, false));   // ACCEPTED: writable
	ULONG readable = 0;
	CHECK_EQ(host.As([&] { return api::XSocketIOCTLSocket(conn, FIONREAD, &readable); }), 0);
	CHECK_EQ(readable, static_cast<ULONG>(kJoinRequestSize));
	CHECK(Is(Poll(host, conn), true, true, false));
	CHECK(RecvAll(hub, host, conn, kJoinRequestSize) == joinRequest);

	// The reply comes back the same way (493 + 97 B in the trace).
	const std::vector<uint8_t> reply = Pattern(493 + 97, 0x52);
	SendAll(host, conn, reply, 493);
	CHECK(RecvAll(hub, guest, dial, reply.size()) == reply);
}

void MegabyteEachWay() {
	FakeHub hub(3);
	auto peers = Room(hub, 2);
	XNetPeer& host = *peers[0];
	XNetPeer& guest = *peers[1];
	hub.SetTcpSplit(1000);
	SOCKET listener = host.Listen(kPortGame);
	SOCKET dial = Dial(guest, host.Ina(), kPortGame);
	hub.Pump();
	SOCKET conn = AcceptOne(host, listener);
	hub.Pump();

	const size_t kMegabyte = 1024 * 1024;
	const std::vector<uint8_t> up = Pattern(kMegabyte, 1);
	const std::vector<uint8_t> down = Pattern(kMegabyte, 2);
	SendAll(guest, dial, up, 4000);
	SendAll(host, conn, down, 4000);
	CHECK(RecvAll(hub, host, conn, up.size()) == up);
	CHECK(RecvAll(hub, guest, dial, down.size()) == down);
	const TrafficCounts traffic = guest.sockets->Traffic();
	CHECK_EQ(traffic.tcpTx, static_cast<uint32_t>(kMegabyte));
	CHECK_EQ(traffic.tcpRx, static_cast<uint32_t>(kMegabyte));

	// Past the cap of what xlive holds for one connection, it resets instead of growing or failing part of a send. The
	// first connection closes first: a second dial beside it would be merged into it (BETA4), not a connection of its own.
	CHECK_EQ(guest.As([&] { return api::XSocketClose(dial); }), 0);
	SOCKET stalled = Dial(guest, host.Ina(), kPortGame);
	const std::vector<uint8_t> big(kMaxTcpBuffered, 0x5A);
	CHECK_EQ(guest.As([&] {
		return api::XSocketSend(stalled, reinterpret_cast<const char*>(big.data()), static_cast<INT>(big.size()), 0);
	}), static_cast<INT>(big.size()));
	const char more = 1;
	CHECK_EQ(guest.As([&] { return api::XSocketSend(stalled, &more, 1, 0); }), SOCKET_ERROR);
	CHECK_EQ(guest.LastError(), WSAECONNRESET);
}

void EveryEnding() {
	FakeHub hub(4);
	auto peers = Room(hub, 3);
	XNetPeer& host = *peers[0];
	XNetPeer& guest = *peers[1];
	XNetPeer& other = *peers[2];
	SOCKET listener = host.Listen(kPortGame);

	// FIN: the host closes; the guest reads what was sent, then 0.
	SOCKET dial = Dial(guest, host.Ina(), kPortGame);
	hub.Pump();
	SOCKET conn = AcceptOne(host, listener);
	hub.Pump();
	const char bye[3] = {'b', 'y', 'e'};
	CHECK_EQ(host.As([&] { return api::XSocketSend(conn, bye, 3, 0); }), 3);
	CHECK_EQ(host.As([&] { return api::XSocketClose(conn); }), 0);
	hub.Pump();
	char buf[8];
	CHECK_EQ(guest.As([&] { return api::XSocketRecv(dial, buf, sizeof buf, 0); }), 3);
	CHECK(Is(Poll(guest, dial), true, true, false));   // readable: the next recv says closed
	CHECK_EQ(guest.As([&] { return api::XSocketRecv(dial, buf, sizeof buf, 0); }), 0);
	CHECK_EQ(guest.As([&] { return api::XSocketClose(dial); }), 0);

	// A member drop: its connections reset (WSAECONNRESET), as the game's "TCP lost connection".
	SOCKET dial2 = Dial(other, host.Ina(), kPortGame);
	hub.Pump();
	SOCKET conn2 = AcceptOne(host, listener);
	hub.Pump();
	const IN_ADDR otherIna = other.Ina();
	other.bridge.BreakLink();
	hub.Pump();
	CHECK(Is(Poll(host, conn2), true, false, false));
	CHECK_EQ(host.As([&] { return api::XSocketRecv(conn2, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAECONNRESET);
	int error = 0;
	INT len = sizeof error;
	CHECK_EQ(host.As([&] { return api::XSocketGetSockOpt(conn2, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
		&len); }), 0);
	CHECK_EQ(error, WSAECONNRESET);
	CHECK_EQ(host.As([&] { return api::XSocketSend(conn2, bye, 3, 0); }), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAECONNRESET);
	// The dropped member's own side: its link is gone, so every connection it had is reset too.
	CHECK_EQ(other.As([&] { return api::XSocketRecv(dial2, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(other.LastError(), WSAECONNRESET);

	// REFUSED: no listener on that port. The socket lands in the except set; recv and SO_ERROR say why.
	SOCKET refused = Dial(guest, host.Ina(), 2000);
	hub.Pump();
	CHECK(Is(Poll(guest, refused), true, false, true));
	error = 0;
	CHECK_EQ(guest.As([&] { return api::XSocketGetSockOpt(refused, SOL_SOCKET, SO_ERROR,
		reinterpret_cast<char*>(&error), &len); }), 0);
	CHECK_EQ(error, WSAECONNREFUSED);
	CHECK_EQ(guest.As([&] { return api::XSocketGetSockOpt(refused, SOL_SOCKET, SO_ERROR,
		reinterpret_cast<char*>(&error), &len); }), 0);
	CHECK_EQ(error, 0);   // SO_ERROR reads once
	CHECK_EQ(guest.As([&] { return api::XSocketRecv(refused, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(guest.LastError(), WSAECONNREFUSED);
	// A member that is not up is refused without asking the bridge.
	SOCKET gone = Dial(guest, otherIna, kPortGame);
	CHECK(Is(Poll(guest, gone), true, false, true));

	// A dialler that gives up before the host accepts leaves nothing in the backlog.
	SOCKET early = Dial(guest, host.Ina(), kPortGame);
	hub.Pump();
	CHECK(Is(Poll(host, listener), true, false, false));
	CHECK_EQ(guest.As([&] { return api::XSocketClose(early); }), 0);
	hub.Pump();
	CHECK(Is(Poll(host, listener), false, false, false));

	// The host's own link going down resets what it still had open.
	SOCKET dial3 = Dial(guest, host.Ina(), kPortGame);
	hub.Pump();
	SOCKET conn3 = AcceptOne(host, listener);
	hub.Pump();
	host.bridge.BreakLink();
	hub.Pump();
	CHECK_EQ(host.As([&] { return api::XSocketRecv(conn3, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(host.LastError(), WSAECONNRESET);
	CHECK_EQ(guest.As([&] { return api::XSocketRecv(dial3, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(guest.LastError(), WSAECONNRESET);
}

void SelectReadiness() {
	FakeHub hub(6);
	auto peers = Room(hub, 2);
	XNetPeer& a = *peers[0];
	XNetPeer& b = *peers[1];
	SOCKET vdpA = a.OpenVdp(kPortGame);
	SOCKET vdpB = b.OpenVdp(kPortGame);
	SOCKET idle = a.As([] { return api::XSocketCreate(AF_INET, SOCK_STREAM, IPPROTO_TCP); });
	// A datagram socket is always writable and readable once something is queued; an idle stream is neither.
	CHECK(Is(Poll(a, vdpA), false, true, false));
	CHECK(Is(Poll(a, idle), false, false, false));
	sockaddr_in to = To(a.Ina(), kPortGame);
	const char ping[14] = {12, 0};
	CHECK_EQ(b.As([&] {
		return api::XSocketSendTo(vdpB, ping, sizeof ping, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
	}), static_cast<INT>(sizeof ping));
	hub.Pump();
	CHECK(Is(Poll(a, vdpA), true, true, false));
	ULONG readable = 0;
	CHECK_EQ(a.As([&] { return api::XSocketIOCTLSocket(vdpA, FIONREAD, &readable); }), 0);
	CHECK_EQ(readable, static_cast<ULONG>(sizeof ping));
	// A short buffer cuts the datagram and says so (Winsock); the rest is gone.
	char small[4];
	CHECK_EQ(a.As([&] { return api::XSocketRecvFrom(vdpA, small, sizeof small, 0, nullptr, nullptr); }), SOCKET_ERROR);
	CHECK_EQ(a.LastError(), WSAEMSGSIZE);
	CHECK(Is(Poll(a, vdpA), false, true, false));

	// Several sockets in one select: only the ready entries stay, the count is per entry.
	CHECK_EQ(b.As([&] {
		return api::XSocketSendTo(vdpB, ping, sizeof ping, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
	}), static_cast<INT>(sizeof ping));
	hub.Pump();
	a.As([&] {
		fd_set r, w;
		FD_ZERO(&r);
		FD_ZERO(&w);
		FD_SET(idle, &r);
		FD_SET(vdpA, &r);
		FD_SET(idle, &w);
		const timeval zero{0, 0};
		CHECK_EQ(api::XSocketSelect(0, &r, &w, nullptr, &zero), 1);
		CHECK_EQ(r.fd_count, 1u);
		CHECK(r.fd_array[0] == vdpA);
		CHECK_EQ(w.fd_count, 0u);
		CHECK(api::XWSAFDIsSet(vdpA, &r));
		CHECK(!api::XWSAFDIsSet(idle, &r));
		CHECK(!api::XWSAFDIsSet(idle, nullptr));
		// A handle that is not a socket of this xlive fails the whole select.
		FD_SET(static_cast<SOCKET>(0x7777), &w);
		CHECK_EQ(api::XSocketSelect(0, nullptr, &w, nullptr, &zero), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAENOTSOCK);
		CHECK_EQ(api::XSocketSelect(0, nullptr, nullptr, nullptr, &zero), SOCKET_ERROR);
		CHECK_EQ(api::XSocketWSAGetLastError(), WSAEINVAL);
	});

	// The broadcast (255.255.255.255:1001) reaches every other member, and needs SO_BROADCAST as in Winsock.
	SOCKET udpA = a.Open(SOCK_DGRAM, IPPROTO_UDP, kPortBroadcast);
	SOCKET udpB = b.Open(SOCK_DGRAM, IPPROTO_UDP, kPortBroadcast);
	IN_ADDR all{};
	all.s_addr = INADDR_BROADCAST;
	sockaddr_in everyone = To(all, kPortBroadcast);
	CHECK_EQ(a.As([&] {
		return api::XSocketSendTo(udpA, ping, 4, 0, reinterpret_cast<const sockaddr*>(&everyone), sizeof everyone);
	}), SOCKET_ERROR);
	CHECK_EQ(a.LastError(), WSAEACCES);
	const int one = 1;
	CHECK_EQ(a.As([&] { return api::XSocketSetSockOpt(udpA, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one),
		4); }), 0);
	CHECK_EQ(a.As([&] {
		return api::XSocketSendTo(udpA, ping, 4, 0, reinterpret_cast<const sockaddr*>(&everyone), sizeof everyone);
	}), 4);
	hub.Pump();
	sockaddr_in from{};
	INT fromlen = sizeof from;
	char buf[16];
	CHECK_EQ(b.As([&] {
		return api::XSocketRecvFrom(udpB, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fromlen);
	}), 4);
	CHECK_EQ(from.sin_addr.s_addr, a.Ina().s_addr);
	CHECK_EQ(ntohs(from.sin_port), kPortBroadcast);
	// UDP and VDP are separate namespaces: nothing of it reached b's VDP :1000 (only the two pings, already read).
	CHECK_EQ(b.As([&] { return api::XSocketRecvFrom(vdpB, buf, sizeof buf, 0, nullptr, nullptr); }), SOCKET_ERROR);
	// To an address that is not a member: lost, as on a network; the send itself succeeds.
	sockaddr_in nobody = To(MemberInAddr(5, 1), kPortGame);
	CHECK_EQ(a.As([&] {
		return api::XSocketSendTo(vdpA, ping, 4, 0, reinterpret_cast<const sockaddr*>(&nobody), sizeof nobody);
	}), 4);
}

// The QoS receiver thread blocks in recvfrom on :1002; a datagram wakes it, and so does XSocketClose from the main
// thread (WSAEINTR), which is how the game stops it.
void BlockingPingSocket() {
	FakeHub hub(7);
	auto peers = Room(hub, 2);
	XNetPeer& host = *peers[0];
	XNetPeer& guest = *peers[1];
	SOCKET ping = host.OpenVdp(kPortPing);
	ULONG off = 0;
	CHECK_EQ(host.As([&] { return api::XSocketIOCTLSocket(ping, FIONBIO, &off); }), 0);
	SOCKET guestPing = guest.OpenVdp(kPortPing);

	auto waitBlocked = [&] {
		for (int i = 0; i < 5000 && host.sockets->Waiting() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
		CHECK_EQ(host.sockets->Waiting(), 1u);
	};

	// QoS ping (TRANSPORT §4): 0c 00 | type 0 | tick | target IN_ADDR.
	std::atomic<INT> got{0};
	sockaddr_in source{};
	std::thread receiver([&] {
		char buf[32];
		INT len = sizeof source;
		got = host.As([&] { return api::XSocketRecvFrom(ping, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&source),
			&len); });
	});
	waitBlocked();
	const char probe[14] = {12, 0, 0, 0, 0, 0, 1, 2, 3, 4, 0, 0, 1, 1};
	sockaddr_in to = To(host.Ina(), kPortPing);
	CHECK_EQ(guest.As([&] {
		return api::XSocketSendTo(guestPing, probe, sizeof probe, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
	}), static_cast<INT>(sizeof probe));
	hub.Pump();
	receiver.join();
	CHECK_EQ(got.load(), static_cast<INT>(sizeof probe));
	CHECK_EQ(source.sin_addr.s_addr, guest.Ina().s_addr);
	CHECK_EQ(ntohs(source.sin_port), kPortPing);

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

	// A select with no timeout waits too, and a datagram ends it.
	SOCKET vdp = host.OpenVdp(kPortGame);
	SOCKET guestVdp = guest.OpenVdp(kPortGame);
	std::atomic<INT> ready{0};
	std::thread selecting([&] {
		host.As([&] {
			fd_set r;
			FD_ZERO(&r);
			FD_SET(vdp, &r);
			ready = api::XSocketSelect(0, &r, nullptr, nullptr, nullptr);
		});
	});
	waitBlocked();
	sockaddr_in game = To(host.Ina(), kPortGame);
	CHECK_EQ(guest.As([&] {
		return api::XSocketSendTo(guestVdp, probe, 2, 0, reinterpret_cast<const sockaddr*>(&game), sizeof game);
	}), 2);
	hub.Pump();
	selecting.join();
	CHECK_EQ(ready.load(), 1);
}

void DatagramVolume() {
	// 10 000 VDP datagrams from each of 4 members, round robin to the 3 others, with the sender's address and port on
	// every one and each sender's order kept (the fake hub has no delay here, so nothing reorders).
	FakeHub hub(8);
	auto peers = Room(hub, 4);
	const size_t n = peers.size();
	constexpr uint32_t kPerSender = 10000;
	std::vector<SOCKET> vdp(n);
	for (size_t i = 0; i < n; ++i) vdp[i] = peers[i]->OpenVdp(kPortGame);
	std::vector<std::vector<uint32_t>> lastSeq(n, std::vector<uint32_t>(n, 0));
	std::vector<uint32_t> received(n, 0);

	auto drain = [&] {
		hub.Pump();
		for (size_t to = 0; to < n; ++to) {
			for (;;) {
				uint8_t buf[64];
				sockaddr_in from{};
				INT fromlen = sizeof from;
				INT got = peers[to]->As([&] {
					return api::XSocketRecvFrom(vdp[to], reinterpret_cast<char*>(buf), sizeof buf, 0,
						reinterpret_cast<sockaddr*>(&from), &fromlen);
				});
				if (got == SOCKET_ERROR) {
					CHECK_EQ(peers[to]->LastError(), WSAEWOULDBLOCK);
					break;
				}
				CHECK_EQ(got, 6);
				const size_t sender = buf[0];
				uint32_t seq = 0;
				std::memcpy(&seq, buf + 2, sizeof seq);
				CHECK(sender < n && sender != to);
				CHECK_EQ(from.sin_addr.s_addr, peers[sender]->Ina().s_addr);
				CHECK_EQ(ntohs(from.sin_port), kPortGame);
				CHECK(seq > lastSeq[to][sender]);
				lastSeq[to][sender] = seq;
				++received[to];
			}
		}
	};

	for (uint32_t seq = 1; seq <= kPerSender; ++seq) {
		for (size_t from = 0; from < n; ++from) {
			const size_t to = (from + 1 + seq % (n - 1)) % n;
			uint8_t payload[6] = {static_cast<uint8_t>(from), 0};
			std::memcpy(payload + 2, &seq, sizeof seq);
			sockaddr_in addr = To(peers[to]->Ina(), kPortGame);
			CHECK_EQ(peers[from]->As([&] {
				return api::XSocketSendTo(vdp[from], reinterpret_cast<const char*>(payload), sizeof payload, 0,
					reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
			}), static_cast<INT>(sizeof payload));
		}
		if (seq % 500 == 0) drain();
	}
	drain();
	uint32_t total = 0;
	for (size_t i = 0; i < n; ++i) {
		total += received[i];
		CHECK_EQ(peers[i]->sockets->Traffic().vdpTx, kPerSender);
		CHECK_EQ(peers[i]->sockets->Traffic().vdpRx, received[i]);
	}
	CHECK_EQ(total, kPerSender * static_cast<uint32_t>(n));
}

// The I10 counters: native battle-input records (ch3 kind 1) sent on VDP :1000, and the traffic line every 10 s.
void BattleInputCounter() {
	// [u16 LE game-data length][03 00 11 slot key 01 ...][03 00 04 slot key 00 00][01 00 02 02 18][voice]
	std::vector<uint8_t> payload = {0, 0};
	auto tlv = [&](uint8_t channel, std::vector<uint8_t> body) {
		payload.push_back(channel);
		payload.push_back(static_cast<uint8_t>(body.size() >> 8));
		payload.push_back(static_cast<uint8_t>(body.size()));
		payload.insert(payload.end(), body.begin(), body.end());
	};
	tlv(kTlvChannelBattleInput, {1, 7, kBattleInputKindInputs, 0, 0, 1, 0x23, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0});
	tlv(kTlvChannelBattleInput, {1, 7, kBattleInputKindInputs, 0, 0, 1, 0x21, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0});
	tlv(kTlvChannelBattleInput, {0, 7, 0, 0});   // ready, kind 0: not an input record
	tlv(1, {0x02, 0x18});                       // keepalive on channel 1
	const uint16_t gameData = static_cast<uint16_t>(payload.size() - 2);
	payload[0] = static_cast<uint8_t>(gameData);
	payload[1] = static_cast<uint8_t>(gameData >> 8);
	payload.insert(payload.end(), {kTlvChannelBattleInput, 0, 3, 0, 0, kBattleInputKindInputs});   // voice bytes
	CHECK_EQ(CountBattleInputRecords(payload.data(), payload.size()), 2u);
	CHECK_EQ(CountBattleInputRecords(payload.data(), 1), 0u);
	std::vector<uint8_t> cut(payload.begin(), payload.begin() + 10);   // the first TLV runs past the end
	CHECK_EQ(CountBattleInputRecords(cut.data(), cut.size()), 0u);

	FakeHub hub(10);
	auto peers = Room(hub, 2);
	XNetPeer& a = *peers[0];
	SOCKET vdp = a.OpenVdp(kPortGame);
	SOCKET ping = a.OpenVdp(kPortPing);
	sockaddr_in game = To(peers[1]->Ina(), kPortGame);
	sockaddr_in qos = To(peers[1]->Ina(), kPortPing);
	auto send = [&](SOCKET s, const sockaddr_in& to) {
		CHECK_EQ(a.As([&] {
			return api::XSocketSendTo(s, reinterpret_cast<const char*>(payload.data()), static_cast<INT>(payload.size()), 0,
				reinterpret_cast<const sockaddr*>(&to), sizeof to);
		}), static_cast<INT>(payload.size()));
	};
	send(vdp, game);
	send(vdp, game);
	send(ping, qos);   // :1002 carries no battle input
	CHECK_EQ(a.sockets->Traffic().ch3Inputs, 4u);
	CHECK_EQ(a.sockets->Traffic().vdpTx, 3u);

	CHECK(!a.HasLine("traffic"));
	hub.Advance(kTrafficLogIntervalMs);
	send(vdp, game);
	// Logged on the first call past the interval, before that call's own datagram counts.
	CHECK(a.HasLine("xlive: traffic tcp_tx 0 tcp_rx 0 vdp_tx 3 vdp_rx 0 ch3_inputs 4"));
	send(vdp, game);
	CHECK_EQ(a.CountLines("traffic"), 1u);   // once per interval, not per call
}

// SELECT-SYNC (LOBBY_HOOKS §12): two members that dial each other before either INCOMING lands get one connection.
// The game's view on each side: its dial is the peer's connection; it never reads the accepted socket of the other
// dial (RemotePeer vf10 refuses it in state 2), so every byte must come in on the dial.
void SimultaneousOpen() {
	FakeHub hub(9);
	auto peers = Room(hub, 3);
	XNetPeer& a = *peers[1];
	XNetPeer& b = *peers[2];
	// The 2V2 hub-seats cell: per-seat delay, and TCP cut small.
	hub.SetLink(1, 2, LinkScript{100, 0, 1});
	hub.SetLink(2, 1, LinkScript{50, 0, 1});
	hub.SetTcpSplit(13);
	SOCKET listenA = a.Listen(kPortGame);
	SOCKET listenB = b.Listen(kPortGame);

	SOCKET dialA = Dial(a, b.Ina(), kPortGame);
	SOCKET dialB = Dial(b, a.Ina(), kPortGame);
	// The game's first sends follow the connect at once (TRANSPORT §3.1).
	const std::vector<uint8_t> fromA = Pattern(5000, 0x11);
	const std::vector<uint8_t> fromB = Pattern(7000, 0x22);
	SendAll(a, dialA, fromA, 1200);
	SendAll(b, dialB, fromB, 900);
	hub.Advance(60);   // b's open reached a (50 ms); a's has not reached b yet (100 ms)
	CHECK(a.HasLine("dialled each other"));
	CHECK(!b.HasLine("dialled each other"));
	CHECK(Is(Poll(a, listenA), false, false, false));   // no second connection for the game to accept
	hub.Advance(300);
	CHECK(b.HasLine("dialled each other"));
	CHECK(Is(Poll(a, listenA), false, false, false));
	CHECK(Is(Poll(b, listenB), false, false, false));
	CHECK(Is(Poll(a, dialA), true, true, false));
	CHECK(Is(Poll(b, dialB), true, true, false));
	CHECK(RecvAll(hub, a, dialA, fromB.size()) == fromB);
	CHECK(RecvAll(hub, b, dialB, fromA.size()) == fromA);

	// Later traffic keeps its order both ways.
	const std::vector<uint8_t> moreA = Pattern(3000, 0x33);
	const std::vector<uint8_t> moreB = Pattern(2500, 0x44);
	SendAll(a, dialA, moreA, 333);
	SendAll(b, dialB, moreB, 250);
	CHECK(RecvAll(hub, b, dialB, moreA.size()) == moreA);
	CHECK(RecvAll(hub, a, dialA, moreB.size()) == moreB);

	// An orderly close on one side: the other reads 0 on its dial.
	CHECK_EQ(a.As([&] { return api::XSocketClose(dialA); }), 0);
	hub.Advance(300);
	char buf[8];
	CHECK(Is(Poll(b, dialB), true, true, false));
	CHECK_EQ(b.As([&] { return api::XSocketRecv(dialB, buf, sizeof buf, 0); }), 0);
	CHECK_EQ(b.As([&] { return api::XSocketClose(dialB); }), 0);
	hub.Advance(300);
	CHECK(Is(Poll(a, listenA), false, false, false));
	CHECK(Is(Poll(b, listenB), false, false, false));
}

// The other order: the peer's INCOMING already waits in the backlog, unaccepted, when this side dials it. And a member
// drop resets both halves.
void SimultaneousOpenFromBacklog() {
	FakeHub hub(10);
	auto peers = Room(hub, 3);
	XNetPeer& a = *peers[1];
	XNetPeer& b = *peers[2];
	hub.SetLink(1, 2, LinkScript{40, 0, 0});
	hub.SetLink(2, 1, LinkScript{40, 0, 0});
	SOCKET listenA = a.Listen(kPortGame);
	SOCKET listenB = b.Listen(kPortGame);

	SOCKET dialB = Dial(b, a.Ina(), kPortGame);
	hub.Advance(45);
	CHECK(Is(Poll(a, listenA), true, false, false));   // b's INCOMING is pending at a
	SOCKET dialA = Dial(a, b.Ina(), kPortGame);
	CHECK(a.HasLine("dialled each other"));
	CHECK(Is(Poll(a, listenA), false, false, false));   // taken from the backlog
	const std::vector<uint8_t> fromA = Pattern(800, 0x55);
	const std::vector<uint8_t> fromB = Pattern(900, 0x66);
	SendAll(a, dialA, fromA, 800);
	SendAll(b, dialB, fromB, 900);
	hub.Advance(200);
	CHECK(b.HasLine("dialled each other"));
	CHECK(Is(Poll(b, listenB), false, false, false));
	CHECK(RecvAll(hub, a, dialA, fromB.size()) == fromB);
	CHECK(RecvAll(hub, b, dialB, fromA.size()) == fromA);

	b.bridge.BreakLink();
	hub.Advance(100);
	char buf[8];
	CHECK_EQ(a.As([&] { return api::XSocketRecv(dialA, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(a.LastError(), WSAECONNRESET);
}

// An ordinary connection is never crossed: once the peer accepted a dial and wrote on it, an accepted socket never
// takes a dial in. BETA4: a new dial from that peer to the same port is no second connection either: it is merged
// into the accepted one (it sends there and reads nothing), so the peer's game reads every byte on one stream.
void NoCrossOnAnOrdinaryConnection() {
	FakeHub hub(11);
	auto peers = Room(hub, 3);
	XNetPeer& a = *peers[1];
	XNetPeer& b = *peers[2];
	SOCKET listenA = a.Listen(kPortGame);
	SOCKET listenB = b.Listen(kPortGame);
	SOCKET dialA = Dial(a, b.Ina(), kPortGame);
	hub.Pump();
	SOCKET acceptedB = AcceptOne(b, listenB);
	hub.Pump();
	const std::vector<uint8_t> hello = Pattern(100, 0x77);
	SendAll(b, acceptedB, hello, 100);
	CHECK(RecvAll(hub, a, dialA, hello.size()) == hello);
	CHECK_EQ(hub.ConnCount(), 1u);

	SOCKET again = Dial(b, a.Ina(), kPortGame);
	hub.Pump();
	CHECK(b.HasLine("merged into"));
	CHECK_EQ(hub.ConnCount(), 1u);
	CHECK(Is(Poll(a, listenA), false, false, false));   // nothing for a's game to accept
	CHECK(Is(Poll(b, again), false, true, false));
	const std::vector<uint8_t> more = Pattern(200, 0x78);
	SendAll(b, again, more, 100);
	SendAll(b, acceptedB, hello, 100);
	std::vector<uint8_t> both = more;
	both.insert(both.end(), hello.begin(), hello.end());
	CHECK(RecvAll(hub, a, dialA, both.size()) == both);   // one stream, in send order
	char buf[8];
	CHECK_EQ(b.As([&] { return api::XSocketRecv(again, buf, sizeof buf, 0); }), SOCKET_ERROR);
	CHECK_EQ(b.LastError(), WSAEWOULDBLOCK);   // a's bytes are acceptedB's alone
	SendAll(a, dialA, hello, 100);
	CHECK(RecvAll(hub, b, acceptedB, hello.size()) == hello);
	// Closing the merged socket leaves the stream up.
	CHECK_EQ(b.As([&] { return api::XSocketClose(again); }), 0);
	hub.Pump();
	CHECK_EQ(hub.ConnCount(), 1u);
	SendAll(b, acceptedB, hello, 100);
	CHECK(RecvAll(hub, a, dialA, hello.size()) == hello);
	// The stream's end reaches the merged socket's reads too.
	SOCKET third = Dial(b, a.Ina(), kPortGame);
	CHECK_EQ(a.As([&] { return api::XSocketClose(dialA); }), 0);
	hub.Pump();
	CHECK(Is(Poll(b, third), true, true, false));
	CHECK_EQ(b.As([&] { return api::XSocketRecv(third, buf, sizeof buf, 0); }), 0);
	CHECK(!a.HasLine("dialled each other"));
	CHECK(!b.HasLine("dialled each other"));
}

// BETA4: the join's mesh (TRANSPORT §3.5: the later joiner dials every earlier member) is one TCP connection per pair.
// Each game boots before the room and keeps its boot XNADDR in its member record; the room's view of that member
// (XNetInAddrToXnAddr, the session's host address) is the same bytes. The joiner dials each member twice here, once per
// address, as Beta 3's games did when the two differed: the second dial merges, and every byte goes through one stream.
void OneConnectionPerPair(int n) {
	FakeHub hub(static_cast<uint32_t>(20 + n));
	std::vector<std::unique_ptr<XNetPeer>> peers;
	std::vector<XNADDR> atBoot(n);
	for (int i = 0; i < n; ++i) {
		peers.push_back(std::make_unique<XNetPeer>(hub, 0x0009E2E000000000ull | i, "E2E-" + std::to_string(i)));
		CHECK_EQ(peers.back()->As([&] { return api::XNetGetTitleXnAddr(&atBoot[i]); }), kTitleXnAddrFlags);
	}
	for (auto& p : peers) {
		p->Start();
		hub.Pump();
	}
	std::vector<SOCKET> listener(n);
	for (int i = 0; i < n; ++i) listener[i] = peers[i]->Listen(kPortGame);
	std::vector<std::vector<std::vector<SOCKET>>> dials(n, std::vector<std::vector<SOCKET>>(n));
	for (int from = 1; from < n; ++from) {
		for (int to = 0; to < from; ++to) {
			XNetPeer& p = *peers[from];
			XNADDR roomView{};
			CHECK_EQ(p.As([&] { return api::XNetInAddrToXnAddr(peers[to]->Ina(), &roomView, nullptr); }), 0);
			CHECK(roomView == atBoot[to]);
			for (const XNADDR& address : {atBoot[to], roomView}) {
				IN_ADDR ina{};
				CHECK_EQ(p.As([&] { return api::XNetXnAddrToInAddr(&address, nullptr, &ina); }), 0);
				CHECK_EQ(ina.s_addr, peers[to]->Ina().s_addr);
				dials[from][to].push_back(Dial(p, ina, kPortGame));
			}
		}
	}
	hub.Pump();
	CHECK_EQ(hub.ConnCount(), static_cast<size_t>(n * (n - 1) / 2));
	for (int to = 0; to < n; ++to) {
		for (int k = to + 1; k < n; ++k) {
			sockaddr_in named{};
			INT namedlen = sizeof named;
			SOCKET accepted = AcceptOne(*peers[to], listener[to]);
			CHECK_EQ(peers[to]->As([&] {
				return api::XSocketGetPeerName(accepted, reinterpret_cast<sockaddr*>(&named), &namedlen);
			}), 0);
			int from = -1;
			for (int i = 0; i < n; ++i)
				if (peers[i]->Ina().s_addr == named.sin_addr.s_addr) from = i;
			CHECK(from > to);
			const std::vector<uint8_t> first = Pattern(281, static_cast<uint8_t>(from));
			const std::vector<uint8_t> second = Pattern(353, static_cast<uint8_t>(from + 8));
			SendAll(*peers[from], dials[from][to][0], first, 281);
			SendAll(*peers[from], dials[from][to][1], second, 353);
			std::vector<uint8_t> both = first;
			both.insert(both.end(), second.begin(), second.end());
			CHECK(RecvAll(hub, *peers[to], accepted, both.size()) == both);
			const std::vector<uint8_t> reply = Pattern(662, static_cast<uint8_t>(to));
			SendAll(*peers[to], accepted, reply, 662);
			CHECK(RecvAll(hub, *peers[from], dials[from][to][0], reply.size()) == reply);
		}
		CHECK(Is(Poll(*peers[to], listener[to]), false, false, false));   // no second connection to accept
	}
}
} // namespace

int main() {
	BringUpInTraceOrder();
	JoinRequestArrivesWhole();
	MegabyteEachWay();
	EveryEnding();
	SelectReadiness();
	BlockingPingSocket();
	DatagramVolume();
	BattleInputCounter();
	SimultaneousOpen();
	SimultaneousOpenFromBacklog();
	NoCrossOnAnOrdinaryConnection();
	OneConnectionPerPair(2);
	OneConnectionPerPair(4);
	return 0;
}
