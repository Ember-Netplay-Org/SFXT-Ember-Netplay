#include "Sockets.hxx"

#include "Context.hxx"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace xlive {
namespace {

// Handles are unique in the process, never reused, and never INVALID_SOCKET: a test runs several members' tables in
// one process, and a closed handle must keep answering WSAENOTSOCK rather than reach a newer socket. Multiples of 4,
// like Winsock's, in case game code ever masks the low bits.
constexpr SOCKET kFirstSocketHandle = 0x1000;
constexpr SOCKET kSocketHandleStep = 4;
std::atomic<SOCKET> g_nextHandle{kFirstSocketHandle};

// A received buffer's read part is dropped once it is this large, so a long-lived connection does not grow forever
// and a small read does not move megabytes.
constexpr size_t kCompactAt = 64 * 1024;

link::DatagramKind LinkKindOf(SocketKind kind) {
	return kind == SocketKind::Vdp ? link::DatagramKind::Vdp : link::DatagramKind::Udp;
}

uint16_t ReadBe16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
uint16_t ReadLe16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

} // namespace

uint32_t CountBattleInputRecords(const uint8_t* payload, size_t size) {
	constexpr size_t kGameDataLength = 2;   // the u16 LE length SendBufferVDP reserves (TRANSPORT §2.2)
	constexpr size_t kTlvHeader = 3;        // u8 channel, u16 BE length
	if (!payload || size < kGameDataLength) return 0;
	// The game data ends at its own length; voice bytes may follow it and are not TLVs.
	const size_t end = (std::min)(size, kGameDataLength + ReadLe16(payload));
	uint32_t records = 0;
	for (size_t at = kGameDataLength; at + kTlvHeader <= end;) {
		const uint8_t channel = payload[at];
		const size_t length = ReadBe16(payload + at + 1);
		const size_t body = at + kTlvHeader;
		if (body + length > end) break;
		if (channel == kTlvChannelBattleInput && length > kBattleInputKindOffset &&
			payload[body + kBattleInputKindOffset] == kBattleInputKindInputs) {
			++records;
		}
		at = body + length;
	}
	return records;
}

SocketModule::SocketModule(Context& context) : net(context), context_(context) {}

SocketModule::~SocketModule() {
	Lock hold(lock_);
	for (auto& entry : sockets_) entry.second->closed = true;
	sockets_.clear();
	changed_.notify_all();
	// A thread still blocked in here (the QoS receiver) must leave before the lock and the condition go away.
	changed_.wait(hold, [this] { return waiting_ == 0; });
}

ITransport* SocketModule::Bridge() const { return context_.transport; }

SocketModule::SocketPtr SocketModule::Find(SOCKET s) const {
	auto it = sockets_.find(s);
	return it == sockets_.end() ? nullptr : it->second;
}

// The tables hold a handful of sockets (four title sockets plus one per peer connection), so a scan beats an index.
// A crossed socket answers for both its connections.
SocketModule::SocketPtr SocketModule::ByConn(uint32_t conn) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (s.kind == SocketKind::Tcp && (s.conn == conn || (s.crossedConn && s.crossedConn == conn)) &&
			s.tcp != TcpState::Idle && s.tcp != TcpState::Listening) {
			return entry.second;
		}
	}
	return nullptr;
}

SocketModule::SocketPtr SocketModule::CrossedDial(const link::TcpIncoming& incoming, IN_ADDR ina) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		// A dial the peer has not written on yet: once it has, the peer took it as its connection (accepted it), and a
		// new dial from it is a second connection, for the listener.
		if (s.kind == SocketKind::Tcp && s.dialled && !s.crossedConn && !s.receivedOnConn &&
			(s.tcp == TcpState::Connecting || s.tcp == TcpState::Connected) && s.port == incoming.dstPort &&
			s.peer.port == incoming.srcPort && s.peer.ina.s_addr == ina.s_addr) {
			return entry.second;
		}
	}
	return nullptr;
}

SocketModule::SocketPtr SocketModule::SameStream(const VirtualSocket& dialler, Endpoint to) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (&s != &dialler && s.kind == SocketKind::Tcp && !s.mergedInto &&
			(s.tcp == TcpState::Connecting || s.tcp == TcpState::Connected) && s.port == dialler.port &&
			s.peer.port == to.port && s.peer.ina.s_addr == to.ina.s_addr) {
			return entry.second;
		}
	}
	return nullptr;
}

Readiness SocketModule::MergedReadyOf(const VirtualSocket& socket) const {
	Readiness r;
	const VirtualSocket& stream = *socket.mergedInto;
	if (socket.tcp == TcpState::Failed || stream.closed || stream.tcp == TcpState::Failed) {
		r.read = true;   // a recv reports the end
		return r;
	}
	r.read = stream.peerFinished;
	r.write = stream.tcp == TcpState::Connected;
	return r;
}

void SocketModule::Cross(VirtualSocket& socket, uint32_t incomingConn, uint8_t seat) {
	socket.crossedConn = incomingConn;
	if (ITransport* bridge = Bridge()) bridge->TcpAccept(incomingConn);
	changed_.notify_all();
	context_.log.Printf("XSocket 0x%x and seat %u dialled each other: one connection (simultaneous open), sent on its "
		"own dial, read from seat %u's", static_cast<unsigned>(socket.handle), seat, seat);
}

SocketModule::SocketPtr SocketModule::Listener(uint16_t port) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (s.kind == SocketKind::Tcp && s.tcp == TcpState::Listening && s.port == port) return entry.second;
	}
	return nullptr;
}

SocketModule::SocketPtr SocketModule::BoundDatagram(SocketKind kind, uint16_t port) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (s.kind == kind && s.bound && s.port == port) return entry.second;
	}
	return nullptr;
}

bool SocketModule::PortInUse(SocketKind kind, uint16_t port) const { return BoundDatagram(kind, port) != nullptr; }

uint16_t SocketModule::EphemeralPort(SocketKind kind) {
	for (;;) {
		uint16_t port = nextEphemeral_;
		nextEphemeral_ = nextEphemeral_ == 0xFFFF ? kFirstEphemeralPort : static_cast<uint16_t>(nextEphemeral_ + 1);
		if (!PortInUse(kind, port)) return port;
	}
}

int SocketModule::AutoBind(VirtualSocket& socket) {
	if (socket.bound) return 0;
	socket.port = EphemeralPort(socket.kind);
	socket.bound = true;
	return 0;
}

uint32_t SocketModule::NextConn() {
	uint32_t conn = nextConn_;
	// xlive's ids keep the high bit clear (I2); 0 is never used, so a socket's conn 0 means "none".
	nextConn_ = (nextConn_ + 1) & ~link::kBridgeConnBit;
	if (nextConn_ == 0) nextConn_ = 1;
	return conn;
}

std::optional<uint8_t> SocketModule::SeatOf(IN_ADDR ina) const {
	std::optional<MemberRecord> m = context_.members.ByInAddr(ina);
	if (!m || !m->up) return std::nullopt;
	return m->seat;
}

Readiness SocketModule::ReadyOf(const VirtualSocket& socket) const {
	if (socket.mergedInto) return MergedReadyOf(socket);
	Readiness r;
	if (socket.kind != SocketKind::Tcp) {
		r.read = !socket.inbox.empty();
		r.write = true;
		return r;
	}
	switch (socket.tcp) {
	case TcpState::Idle:
		break;
	case TcpState::Connecting:
		// Only a crossed dial holds data this early (the peer's own dial came in before this one's ACCEPTED).
		r.read = Unread(socket) > 0;
		break;
	case TcpState::Listening:
		r.read = !socket.backlog.empty();
		break;
	case TcpState::Connected:
		r.read = Unread(socket) > 0 || socket.peerFinished;
		r.write = true;
		break;
	case TcpState::Failed:
		// Readable so a recv reports the error, and a refused connect is in the except set too: the game polls a
		// connecting socket with read and except (Socket::vf16, C:0x7C6CB0) and must see the refusal either way.
		r.read = true;
		r.except = socket.connectFailed;
		break;
	}
	return r;
}

void SocketModule::Fail(VirtualSocket& socket, int error, bool tellBridge, uint32_t cameOn) {
	if (ITransport* bridge = Bridge(); bridge && tellBridge) {
		for (uint32_t conn : {socket.conn, socket.crossedConn}) {
			if (conn && conn != cameOn) bridge->TcpReset(conn);
		}
	}
	socket.tcp = TcpState::Failed;
	socket.failure = error;
	socket.pendingError = error;
	socket.connectFailed = error == WSAECONNREFUSED;
	socket.unsent.clear();
	changed_.notify_all();
}

void SocketModule::RefuseBacklog(VirtualSocket& listener) {
	ITransport* bridge = Bridge();
	for (const PendingAccept& pending : listener.backlog) {
		if (bridge) bridge->TcpRefuse(pending.incoming.conn);
	}
	listener.backlog.clear();
}

template <typename Done>
int SocketModule::Wait(Lock& hold, const VirtualSocket& socket, Done done) {
	++waiting_;
	changed_.wait(hold, [&] { return socket.closed || done(); });
	--waiting_;
	changed_.notify_all();   // the destructor waits for the last waiter to leave
	return socket.closed ? WSAEINTR : 0;
}

void SocketModule::LogTrafficIfDue() {
	ITransport* bridge = Bridge();
	if (!bridge) return;
	const uint32_t now = bridge->NowMs();
	if (!lastTrafficLog_) {
		lastTrafficLog_ = now;
		return;
	}
	if (now - *lastTrafficLog_ < kTrafficLogIntervalMs) return;
	lastTrafficLog_ = now;
	context_.log.Printf("traffic tcp_tx %u tcp_rx %u vdp_tx %u vdp_rx %u ch3_inputs %u", traffic_.tcpTx, traffic_.tcpRx,
		traffic_.vdpTx, traffic_.vdpRx, traffic_.ch3Inputs);
	LogStreamsIfChanged();
}

void SocketModule::LogStreamsIfChanged() {
	std::string line;
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (s.kind != SocketKind::Tcp || (s.tcp != TcpState::Connecting && s.tcp != TcpState::Connected)) continue;
		std::optional<uint8_t> seat = SeatOf(s.peer.ina);
		char item[96];
		std::snprintf(item, sizeof item, "%sseat %d%s tx %u rx %u", line.empty() ? "" : ", ", seat ? *seat : -1,
			s.mergedInto ? " (merged)" : (s.crossedConn ? " (crossed)" : (s.dialled ? " (dialled)" : " (accepted)")),
			s.txBytes, s.rxBytes);
		line += item;
	}
	if (line == lastStreams_) return;
	lastStreams_ = line;
	context_.log.Printf("tcp streams: %s", line.empty() ? "none" : line.c_str());
}

int SocketModule::Create(int af, int type, int protocol, SOCKET& out) {
	if (af != AF_INET) return WSAEAFNOSUPPORT;
	SocketKind kind;
	if (type == SOCK_DGRAM && protocol == kIpprotoVdp) {
		kind = SocketKind::Vdp;
	} else if (type == SOCK_DGRAM && (protocol == IPPROTO_UDP || protocol == 0)) {
		kind = SocketKind::Udp;
	} else if (type == SOCK_STREAM && (protocol == IPPROTO_TCP || protocol == 0)) {
		kind = SocketKind::Tcp;
	} else if (type != SOCK_DGRAM && type != SOCK_STREAM) {
		return WSAESOCKTNOSUPPORT;
	} else {
		return WSAEPROTONOSUPPORT;
	}
	auto socket = std::make_shared<VirtualSocket>();
	socket->handle = g_nextHandle.fetch_add(kSocketHandleStep);
	socket->kind = kind;
	Lock hold(lock_);
	sockets_.emplace(socket->handle, socket);
	out = socket->handle;
	context_.log.Printf("XSocketCreate type %d protocol %d -> 0x%x", type, protocol, static_cast<unsigned>(out));
	return 0;
}

int SocketModule::Close(SOCKET s) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	sockets_.erase(s);
	socket->closed = true;
	if (socket->kind == SocketKind::Tcp && !socket->mergedInto) {   // a merged socket has no connection of its own
		ITransport* bridge = Bridge();
		switch (socket->tcp) {
		case TcpState::Connected:
			// An orderly end: the peer's recv returns 0 and the game logs "lost connection" (XLIVE_API §8). A crossed
			// socket ends both halves: the peer reads this side's dial and writes its own.
			if (bridge) {
				bridge->TcpFin(socket->conn);
				if (socket->crossedConn) bridge->TcpFin(socket->crossedConn);
			}
			break;
		case TcpState::Connecting:
			// No stream to finish yet: abort the open, so a late ACCEPTED has nothing to reach.
			if (bridge) {
				bridge->TcpReset(socket->conn);
				if (socket->crossedConn) bridge->TcpReset(socket->crossedConn);
			}
			break;
		case TcpState::Listening:
			RefuseBacklog(*socket);
			break;
		case TcpState::Idle:
		case TcpState::Failed:
			break;
		}
	}
	changed_.notify_all();
	context_.log.Printf("XSocketClose 0x%x -> 0", static_cast<unsigned>(s));
	return 0;
}

int SocketModule::SetNonBlocking(SOCKET s, bool nonBlocking) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	socket->nonBlocking = nonBlocking;
	return 0;
}

int SocketModule::BytesReadable(SOCKET s, ULONG& out) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	// A datagram socket reports what one recvfrom returns (the first datagram), a stream what recv could take.
	if (socket->kind == SocketKind::Tcp) {
		out = static_cast<ULONG>(Unread(*socket));
	} else {
		out = socket->inbox.empty() ? 0 : static_cast<ULONG>(socket->inbox.front().bytes.size());
	}
	return 0;
}

int SocketModule::SetBroadcast(SOCKET s, bool on) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind == SocketKind::Tcp) return WSAENOPROTOOPT;
	socket->broadcast = on;
	return 0;
}

int SocketModule::Kind(SOCKET s, SocketKind& out) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	out = socket->kind;
	return 0;
}

int SocketModule::TakeError(SOCKET s, int& out) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	out = socket->pendingError;
	socket->pendingError = 0;
	return 0;
}

int SocketModule::Bind(SOCKET s, Endpoint local) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->bound) return WSAEINVAL;
	// INADDR_ANY is what the game binds (Socket::vf9); its own room address is the only other one it has.
	if (local.ina.s_addr != INADDR_ANY) {
		std::optional<MemberRecord> self = context_.members.Self();
		if (!self || self->ina.s_addr != local.ina.s_addr) return WSAEADDRNOTAVAIL;
	}
	// TCP sockets share ports (the listener and every outgoing connection bind :1000); listen keeps listeners apart.
	if (local.port && socket->kind != SocketKind::Tcp && PortInUse(socket->kind, local.port)) return WSAEADDRINUSE;
	socket->port = local.port ? local.port : EphemeralPort(socket->kind);
	socket->bound = true;
	context_.log.Printf("XSocketBind 0x%x port %u -> 0", static_cast<unsigned>(s), socket->port);
	return 0;
}

int SocketModule::Listen(SOCKET s, int backlog) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind != SocketKind::Tcp) return WSAEOPNOTSUPP;
	if (!socket->bound) return WSAEINVAL;
	if (socket->tcp != TcpState::Idle && socket->tcp != TcpState::Listening) return WSAEISCONN;
	SocketPtr other = Listener(socket->port);
	if (other && other != socket) return WSAEADDRINUSE;
	socket->tcp = TcpState::Listening;
	socket->backlogMax = (std::clamp)(backlog, 1, kMaxBacklog);
	context_.log.Printf("XSocketListen 0x%x port %u backlog %d -> 0", static_cast<unsigned>(s), socket->port, backlog);
	return 0;
}

int SocketModule::Accept(SOCKET s, SOCKET& out, Endpoint& peer) {
	Lock hold(lock_);
	SocketPtr listener = Find(s);
	if (!listener) return WSAENOTSOCK;
	if (listener->kind != SocketKind::Tcp || listener->tcp != TcpState::Listening) return WSAEINVAL;
	if (listener->backlog.empty()) {
		if (listener->nonBlocking) return WSAEWOULDBLOCK;
		if (int error = Wait(hold, *listener, [&] { return !listener->backlog.empty(); })) return error;
	}
	PendingAccept pending = listener->backlog.front();
	listener->backlog.pop_front();

	auto socket = std::make_shared<VirtualSocket>();
	socket->handle = g_nextHandle.fetch_add(kSocketHandleStep);
	socket->kind = SocketKind::Tcp;
	socket->nonBlocking = listener->nonBlocking;   // inherited, as Winsock does: the game never sets it again
	socket->bound = true;
	socket->port = listener->port;
	socket->tcp = TcpState::Connected;
	socket->conn = pending.incoming.conn;
	socket->peer = Endpoint{pending.ina, pending.incoming.srcPort};
	sockets_.emplace(socket->handle, socket);
	if (ITransport* bridge = Bridge()) bridge->TcpAccept(socket->conn);
	out = socket->handle;
	peer = socket->peer;
	char quad[kInAddrStringSize];
	FormatInAddr(peer.ina, quad, sizeof quad);
	context_.log.Printf("XSocketAccept 0x%x %s:%u -> 0x%x", static_cast<unsigned>(s), quad, peer.port,
		static_cast<unsigned>(out));
	return 0;
}

int SocketModule::Connect(SOCKET s, Endpoint to) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind != SocketKind::Tcp) return WSAEOPNOTSUPP;
	switch (socket->tcp) {
	case TcpState::Idle: break;
	case TcpState::Listening: return WSAEINVAL;
	case TcpState::Connecting: return WSAEALREADY;
	case TcpState::Connected:
	case TcpState::Failed: return WSAEISCONN;
	}
	AutoBind(*socket);
	socket->peer = to;
	std::optional<uint8_t> seat = SeatOf(to.ina);
	ITransport* bridge = Bridge();
	char quad[kInAddrStringSize];
	FormatInAddr(to.ina, quad, sizeof quad);
	context_.log.Printf("XSocketConnect 0x%x %s:%u seat %d", static_cast<unsigned>(s), quad, to.port,
		seat ? *seat : -1);
	if (!seat || !bridge) {
		// Not a member that is up: refused, the way a real connect to a dead host ends (the game waits for
		// XNetGetConnectStatus CONNECTED before it dials, so this is a member that left in between).
		socket->tcp = TcpState::Connecting;
		Fail(*socket, WSAECONNREFUSED, false);
		return socket->nonBlocking ? WSAEWOULDBLOCK : WSAECONNREFUSED;
	}
	// BETA4: a second dial to the same peer and port, from the same local port, while a connection to it is open
	// (dialled or accepted) is no second connection: the game took one machine for two peers once (Beta 3's two
	// XNADDRs), and two streams split its traffic so the select wait never saw the other side. This socket sends on that
	// stream and reads nothing (its reads end when the stream does), so every byte each way goes through one stream.
	if (SocketPtr stream = SameStream(*socket, to)) {
		socket->mergedInto = stream;
		socket->dialled = true;
		socket->tcp = TcpState::Connected;
		changed_.notify_all();
		context_.log.Printf("XSocket 0x%x merged into 0x%x: one stream to seat %u port %u", static_cast<unsigned>(s),
			static_cast<unsigned>(stream->handle), *seat, to.port);
		return socket->nonBlocking ? WSAEWOULDBLOCK : 0;
	}
	socket->conn = NextConn();
	socket->tcp = TcpState::Connecting;
	socket->dialled = true;
	bridge->TcpOpen(link::TcpOpen{socket->conn, socket->port, *seat, to.port});
	// The peer's dial to this one may already wait in the backlog, unaccepted: then the two opens crossed, and the
	// game would accept that one only to drop it (Sockets.hxx). It becomes this socket's receive side instead; the peer
	// does the same with this dial when it comes in, since it dialled too.
	if (SocketPtr listener = Listener(socket->port)) {
		auto& backlog = listener->backlog;
		auto crossed = std::find_if(backlog.begin(), backlog.end(), [&](const PendingAccept& p) {
			return p.incoming.srcSeat == *seat && p.ina.s_addr == to.ina.s_addr && p.incoming.srcPort == to.port &&
				p.incoming.dstPort == socket->port;
		});
		if (crossed != backlog.end()) {
			const uint32_t incomingConn = crossed->incoming.conn;
			backlog.erase(crossed);
			Cross(*socket, incomingConn, *seat);
		}
	}
	if (socket->nonBlocking) return WSAEWOULDBLOCK;
	if (int error = Wait(hold, *socket, [&] { return socket->tcp != TcpState::Connecting; })) return error;
	return socket->tcp == TcpState::Failed ? socket->failure : 0;
}

int SocketModule::PeerName(SOCKET s, Endpoint& out) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind != SocketKind::Tcp || socket->tcp != TcpState::Connected) return WSAENOTCONN;
	out = socket->peer;
	return 0;
}

int SocketModule::Send(SOCKET s, const uint8_t* bytes, size_t size) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	LogTrafficIfDue();
	// send on a datagram socket needs a connected default peer, which the game never sets.
	if (socket->kind != SocketKind::Tcp) return WSAENOTCONN;
	return SendStream(*socket, bytes, size);
}

int SocketModule::SendTo(SOCKET s, const uint8_t* bytes, size_t size, const Endpoint* target) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	LogTrafficIfDue();
	// On a stream the address is ignored, as Winsock does for a connected socket.
	if (socket->kind == SocketKind::Tcp) return SendStream(*socket, bytes, size);
	if (!target) return WSAEDESTADDRREQ;
	const Endpoint to = *target;
	if (size > kMaxDatagramPayload) return WSAEMSGSIZE;
	AutoBind(*socket);
	uint8_t seat = link::kAllOthers;
	if (to.ina.s_addr == INADDR_BROADCAST) {
		if (!socket->broadcast) return WSAEACCES;
	} else if (std::optional<uint8_t> member = SeatOf(to.ina)) {
		seat = *member;
	} else {
		// Not a member that is up: the datagram is lost, as on a real network; the game expects no answer.
		return 0;
	}
	if (socket->kind == SocketKind::Vdp) {
		++traffic_.vdpTx;
		if (to.port == kPortGame) traffic_.ch3Inputs += CountBattleInputRecords(bytes, size);
	}
	if (ITransport* bridge = Bridge()) {
		bridge->SendDatagram(LinkKindOf(socket->kind), seat, socket->port, to.port, bytes, size);
	}
	return 0;
}

int SocketModule::SendStream(VirtualSocket& socket, const uint8_t* bytes, size_t size) {
	if (socket.mergedInto) {
		if (socket.tcp == TcpState::Failed) return socket.failure;
		if (socket.mergedInto->closed) return WSAECONNRESET;
		return SendStream(*socket.mergedInto, bytes, size);
	}
	switch (socket.tcp) {
	case TcpState::Idle:
	case TcpState::Listening:
		return WSAENOTCONN;
	case TcpState::Failed:
		return socket.failure;
	case TcpState::Connecting:
		socket.unsent.insert(socket.unsent.end(), bytes, bytes + size);
		if (socket.unsent.size() > kMaxTcpBuffered) {
			Fail(socket, WSAECONNRESET, true);
			return WSAECONNRESET;
		}
		break;
	case TcpState::Connected:
		if (ITransport* bridge = Bridge(); bridge && size) bridge->TcpData(socket.conn, bytes, size);
		break;
	}
	traffic_.tcpTx += static_cast<uint32_t>(size);
	socket.txBytes += static_cast<uint32_t>(size);
	return 0;
}

int SocketModule::RecvStream(Lock& hold, VirtualSocket& socket, uint8_t* buf, size_t cap, size_t& got) {
	got = 0;
	if (socket.tcp == TcpState::Idle || socket.tcp == TcpState::Listening) return WSAENOTCONN;
	if (socket.mergedInto) {
		// Reads nothing: the stream's own socket reads every byte, so the game's bytes are never split. It ends with it.
		const VirtualSocket& stream = *socket.mergedInto;
		auto ended = [&] {
			return socket.tcp == TcpState::Failed || stream.closed || stream.tcp == TcpState::Failed || stream.peerFinished;
		};
		if (!ended()) {
			if (socket.nonBlocking) return WSAEWOULDBLOCK;
			if (int error = Wait(hold, socket, ended)) return error;
		}
		if (socket.tcp == TcpState::Failed) return socket.failure;
		if (stream.tcp == TcpState::Failed) return stream.failure;
		return stream.closed ? WSAECONNRESET : 0;
	}
	for (;;) {
		if (size_t unread = Unread(socket)) {
			got = (std::min)(cap, unread);
			std::memcpy(buf, socket.received.data() + socket.receivedAt, got);
			socket.receivedAt += got;
			if (socket.receivedAt == socket.received.size()) {
				socket.received.clear();
				socket.receivedAt = 0;
			} else if (socket.receivedAt >= kCompactAt) {
				socket.received.erase(socket.received.begin(), socket.received.begin() + socket.receivedAt);
				socket.receivedAt = 0;
			}
			return 0;
		}
		// Data that came before a reset is still read first: the bridge delivers in order, so it is real.
		if (socket.tcp == TcpState::Failed) return socket.failure;
		if (socket.peerFinished) return 0;
		if (socket.nonBlocking) return WSAEWOULDBLOCK;
		if (int error = Wait(hold, socket, [&] {
				return Unread(socket) > 0 || socket.peerFinished || socket.tcp == TcpState::Failed;
			})) {
			return error;
		}
	}
}

int SocketModule::RecvDatagram(Lock& hold, VirtualSocket& socket, uint8_t* buf, size_t cap, size_t& got,
	Endpoint* from) {
	got = 0;
	if (socket.inbox.empty()) {
		if (socket.nonBlocking) return WSAEWOULDBLOCK;
		if (int error = Wait(hold, socket, [&] { return !socket.inbox.empty(); })) return error;
	}
	InDatagram datagram = std::move(socket.inbox.front());
	socket.inbox.pop_front();
	socket.inboxBytes -= datagram.bytes.size();
	got = (std::min)(cap, datagram.bytes.size());
	if (got) std::memcpy(buf, datagram.bytes.data(), got);
	if (from) *from = datagram.from;
	return got < datagram.bytes.size() ? WSAEMSGSIZE : 0;
}

int SocketModule::RecvFrom(SOCKET s, uint8_t* buf, size_t cap, size_t& got, Endpoint* from) {
	Lock hold(lock_);
	got = 0;
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	LogTrafficIfDue();
	if (socket->kind == SocketKind::Tcp) {
		int error = RecvStream(hold, *socket, buf, cap, got);
		if (!error && from) *from = socket->peer;
		return error;
	}
	return RecvDatagram(hold, *socket, buf, cap, got, from);
}

int SocketModule::Select(SelectItem* items, size_t n, std::optional<uint32_t> timeoutMs, int& count) {
	Lock hold(lock_);
	LogTrafficIfDue();
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs.value_or(0));
	for (;;) {
		count = 0;
		for (size_t i = 0; i < n; ++i) {
			SocketPtr socket = Find(items[i].handle);
			if (!socket) return WSAENOTSOCK;
			Readiness now = ReadyOf(*socket);
			Readiness& r = items[i].ready;
			r.read = items[i].want.read && now.read;
			r.write = items[i].want.write && now.write;
			r.except = items[i].want.except && now.except;
			count += (r.read ? 1 : 0) + (r.write ? 1 : 0) + (r.except ? 1 : 0);
		}
		if (count || timeoutMs == 0u) return 0;
		++waiting_;
		if (timeoutMs) {
			changed_.wait_until(hold, deadline);
		} else {
			changed_.wait(hold);
		}
		--waiting_;
		changed_.notify_all();
		if (timeoutMs && std::chrono::steady_clock::now() >= deadline) timeoutMs = 0u;   // one last look, then 0
	}
}

TrafficCounts SocketModule::Traffic() const {
	Lock hold(lock_);
	return traffic_;
}

size_t SocketModule::Waiting() const {
	Lock hold(lock_);
	return waiting_;
}

void SocketModule::OnLinkDown() {
	// The bridge is gone, and with it every connection (ITransport): the game sees each reset at its next recv.
	Lock hold(lock_);
	for (auto& entry : sockets_) {
		VirtualSocket& s = *entry.second;
		if (s.kind != SocketKind::Tcp) continue;
		if (s.tcp == TcpState::Connecting) Fail(s, WSAECONNREFUSED, false);
		else if (s.tcp == TcpState::Connected) Fail(s, WSAECONNRESET, false);
		s.backlog.clear();
	}
	changed_.notify_all();
}

void SocketModule::OnMember(const link::Member& member) {
	if (member.up) return;
	// The bridge resets the member's streams itself; this covers a down that arrives before those resets, so a recv
	// never waits on a peer that is already gone.
	Lock hold(lock_);
	for (auto& entry : sockets_) {
		VirtualSocket& s = *entry.second;
		if (s.kind != SocketKind::Tcp) continue;
		if ((s.tcp == TcpState::Connecting || s.tcp == TcpState::Connected) && s.peer.ina.s_addr == member.ina.s_addr) {
			Fail(s, s.tcp == TcpState::Connecting ? WSAECONNREFUSED : WSAECONNRESET, true);
		}
		auto gone = [&](const PendingAccept& p) {
			return p.incoming.srcSeat == member.seat && p.incoming.srcGen == member.gen;
		};
		s.backlog.erase(std::remove_if(s.backlog.begin(), s.backlog.end(), gone), s.backlog.end());
	}
}

void SocketModule::OnTcpIncoming(const link::TcpIncoming& incoming) {
	Lock hold(lock_);
	ITransport* bridge = Bridge();
	SocketPtr listener = Listener(incoming.dstPort);
	// The dialler's MEMBER always comes before its INCOMING (the bridge sends members on SEAT and on every change), so
	// an unknown one is a member that already left: refuse rather than invent its address.
	std::optional<MemberRecord> member = context_.members.BySeat(incoming.srcSeat);
	const bool known = member && member->gen == incoming.srcGen;
	// The dialler's open crossed this side's own dial to it (Sockets.hxx): one connection, not a second for the game.
	if (known) {
		if (SocketPtr dial = CrossedDial(incoming, member->ina)) {
			Cross(*dial, incoming.conn, incoming.srcSeat);
			return;
		}
	}
	if (!listener || !known || listener->backlog.size() >= static_cast<size_t>(listener->backlogMax)) {
		if (bridge) bridge->TcpRefuse(incoming.conn);
		return;
	}
	listener->backlog.push_back(PendingAccept{incoming, member->ina});
	changed_.notify_all();
}

void SocketModule::OnTcpAccepted(uint32_t conn) {
	Lock hold(lock_);
	SocketPtr socket = ByConn(conn);
	// Nothing to do for a socket closed while connecting: its close already reset the open.
	if (!socket || socket->conn != conn || socket->tcp != TcpState::Connecting) return;
	socket->tcp = TcpState::Connected;
	if (!socket->unsent.empty()) {
		if (ITransport* bridge = Bridge()) bridge->TcpData(conn, socket->unsent.data(), socket->unsent.size());
		socket->unsent.clear();
		socket->unsent.shrink_to_fit();
	}
	changed_.notify_all();
}

void SocketModule::OnTcpRefused(uint32_t conn) {
	Lock hold(lock_);
	SocketPtr socket = ByConn(conn);
	if (socket && socket->conn == conn && socket->tcp == TcpState::Connecting) Fail(*socket, WSAECONNREFUSED, true, conn);
}

void SocketModule::OnTcpData(uint32_t conn, const uint8_t* bytes, size_t size) {
	Lock hold(lock_);
	SocketPtr socket = ByConn(conn);
	if (!socket) return;
	// A crossed dial reads the peer's dial, which may carry data before this dial's own ACCEPTED came back.
	const bool crossedIn = socket->crossedConn == conn;
	if (socket->tcp != TcpState::Connected && !(crossedIn && socket->tcp == TcpState::Connecting)) return;
	if (!crossedIn) socket->receivedOnConn = true;
	socket->received.insert(socket->received.end(), bytes, bytes + size);
	traffic_.tcpRx += static_cast<uint32_t>(size);
	socket->rxBytes += static_cast<uint32_t>(size);
	if (Unread(*socket) > kMaxTcpBuffered) {
		Fail(*socket, WSAECONNRESET, true);
		return;
	}
	changed_.notify_all();
}

void SocketModule::OnTcpFin(uint32_t conn) {
	Lock hold(lock_);
	SocketPtr socket = ByConn(conn);
	if (!socket) return;
	// The peer is done writing where it writes: its own dial when the two crossed.
	const uint32_t inbound = socket->crossedConn ? socket->crossedConn : socket->conn;
	if (conn != inbound) return;
	if (socket->tcp != TcpState::Connected && !(socket->crossedConn && socket->tcp == TcpState::Connecting)) return;
	socket->peerFinished = true;
	changed_.notify_all();
}

void SocketModule::OnTcpReset(uint32_t conn) {
	Lock hold(lock_);
	if (SocketPtr socket = ByConn(conn)) {
		// A crossed socket's other half goes too.
		if (socket->tcp == TcpState::Connecting) Fail(*socket, WSAECONNREFUSED, true, conn);
		else if (socket->tcp == TcpState::Connected) Fail(*socket, WSAECONNRESET, true, conn);
		return;
	}
	// A dialler that gave up before the game accepted it.
	for (auto& entry : sockets_) {
		auto& backlog = entry.second->backlog;
		backlog.erase(std::remove_if(backlog.begin(), backlog.end(),
						  [&](const PendingAccept& p) { return p.incoming.conn == conn; }),
			backlog.end());
	}
}

void SocketModule::OnDatagram(link::DatagramKind kind, uint8_t srcSeat, uint16_t srcPort, uint16_t dstPort,
	const uint8_t* payload, size_t size) {
	if (kind != link::DatagramKind::Vdp && kind != link::DatagramKind::Udp) return;
	const SocketKind socketKind = kind == link::DatagramKind::Vdp ? SocketKind::Vdp : SocketKind::Udp;
	Lock hold(lock_);
	SocketPtr socket = BoundDatagram(socketKind, dstPort);
	if (!socket) return;   // no socket on that port: dropped, as a real stack drops it
	// The source address is the member's I1 IN_ADDR as the bridge sent it, the same one XNetXnAddrToInAddr returns.
	std::optional<MemberRecord> member = context_.members.BySeat(srcSeat);
	if (!member) return;
	if (socket->inboxBytes + size > kMaxDatagramBacklog) return;
	socket->inbox.push_back(InDatagram{Endpoint{member->ina, srcPort}, std::vector<uint8_t>(payload, payload + size)});
	socket->inboxBytes += size;
	if (socketKind == SocketKind::Vdp) ++traffic_.vdpRx;
	changed_.notify_all();
}

SocketModule* CreateSocketModule(Context& context) {
	auto* module = new SocketModule(context);
	context.sockets = module;
	context.AddListener(module);
	return module;
}

void DestroySocketModule(SocketModule* module) {
	if (!module) return;
	Context& context = module->context_;
	context.RemoveListener(module);
	if (context.sockets == module) context.sockets = nullptr;
	delete module;
}

} // namespace xlive
