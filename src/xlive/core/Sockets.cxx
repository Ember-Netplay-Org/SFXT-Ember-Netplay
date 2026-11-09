#include "Sockets.hxx"

#include "Context.hxx"

#include <atomic>
#include <chrono>

namespace xlive {
namespace {

// Handles are unique in the process, never reused, and never INVALID_SOCKET: a test runs several tables in one
// process, and a closed handle must keep answering WSAENOTSOCK rather than reach a newer socket. Multiples of 4, like
// Winsock's, in case game code ever masks the low bits.
constexpr SOCKET kFirstSocketHandle = 0x1000;
constexpr SOCKET kSocketHandleStep = 4;
std::atomic<SOCKET> g_nextHandle{kFirstSocketHandle};

} // namespace

SocketModule::SocketModule(Context& context) : net(context), context_(context) {}

SocketModule::~SocketModule() {
	Lock hold(lock_);
	for (auto& entry : sockets_) entry.second->closed = true;
	sockets_.clear();
	changed_.notify_all();
	// A thread still blocked in here (the QoS receiver) must leave before the lock and the condition go away.
	changed_.wait(hold, [this] { return waiting_ == 0; });
}

SocketModule::SocketPtr SocketModule::Find(SOCKET s) const {
	auto it = sockets_.find(s);
	return it == sockets_.end() ? nullptr : it->second;
}

// The table holds the four title sockets, so a scan beats an index.
bool SocketModule::PortInUse(SocketKind kind, uint16_t port) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (s.kind == kind && s.bound && s.port == port) return true;
	}
	return false;
}

bool SocketModule::Listening(uint16_t port, const VirtualSocket& except) const {
	for (const auto& entry : sockets_) {
		const VirtualSocket& s = *entry.second;
		if (&s != &except && s.kind == SocketKind::Tcp && s.listening && s.port == port) return true;
	}
	return false;
}

uint16_t SocketModule::EphemeralPort(SocketKind kind) {
	for (;;) {
		uint16_t port = nextEphemeral_;
		nextEphemeral_ = nextEphemeral_ == 0xFFFF ? kFirstEphemeralPort : static_cast<uint16_t>(nextEphemeral_ + 1);
		if (!PortInUse(kind, port)) return port;
	}
}

Readiness SocketModule::ReadyOf(const VirtualSocket& socket) const {
	Readiness r;
	if (socket.kind != SocketKind::Tcp) {
		r.write = true;   // a datagram can always be sent (and is lost)
	} else if (socket.refused) {
		// Readable so a recv reports the error, and in the except set: the game polls a connecting socket with read and
		// except (Socket::vf16, C:0x7C6CB0) and must see the refusal either way.
		r.read = true;
		r.except = true;
	}
	return r;
}

int SocketModule::WaitForClose(Lock& hold, const VirtualSocket& socket) {
	++waiting_;
	changed_.wait(hold, [&] { return socket.closed; });
	--waiting_;
	changed_.notify_all();   // the destructor waits for the last waiter to leave
	return WSAEINTR;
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
	if (!Find(s)) return WSAENOTSOCK;
	out = 0;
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
	if (socket->refused) return WSAEISCONN;
	if (Listening(socket->port, *socket)) return WSAEADDRINUSE;
	socket->listening = true;
	context_.log.Printf("XSocketListen 0x%x port %u backlog %d -> 0", static_cast<unsigned>(s), socket->port, backlog);
	return 0;
}

int SocketModule::Accept(SOCKET s, SOCKET& /*out*/, Endpoint& /*peer*/) {
	Lock hold(lock_);
	SocketPtr listener = Find(s);
	if (!listener) return WSAENOTSOCK;
	if (listener->kind != SocketKind::Tcp || !listener->listening) return WSAEINVAL;
	if (listener->nonBlocking) return WSAEWOULDBLOCK;
	return WaitForClose(hold, *listener);
}

int SocketModule::Connect(SOCKET s, Endpoint to) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind != SocketKind::Tcp) return WSAEOPNOTSUPP;
	if (socket->listening) return WSAEINVAL;
	if (socket->refused) return WSAEISCONN;
	if (!socket->bound) {
		socket->port = EphemeralPort(socket->kind);
		socket->bound = true;
	}
	char quad[kInAddrStringSize];
	FormatInAddr(to.ina, quad, sizeof quad);
	context_.log.Printf("XSocketConnect 0x%x %s:%u refused (no game traffic)", static_cast<unsigned>(s), quad, to.port);
	socket->refused = true;
	socket->pendingError = WSAECONNREFUSED;
	return socket->nonBlocking ? WSAEWOULDBLOCK : WSAECONNREFUSED;
}

int SocketModule::PeerName(SOCKET s, Endpoint& /*out*/) {
	Lock hold(lock_);
	return Find(s) ? WSAENOTCONN : WSAENOTSOCK;
}

int SocketModule::Send(SOCKET s, const uint8_t* /*bytes*/, size_t /*size*/) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	// send on a datagram socket needs a connected default peer, which the game never sets.
	return socket->refused ? WSAECONNREFUSED : WSAENOTCONN;
}

int SocketModule::SendTo(SOCKET s, const uint8_t* /*bytes*/, size_t size, const Endpoint* target) {
	Lock hold(lock_);
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	// On a stream the address is ignored, as Winsock does for a connected socket.
	if (socket->kind == SocketKind::Tcp) return socket->refused ? WSAECONNREFUSED : WSAENOTCONN;
	if (!target) return WSAEDESTADDRREQ;
	if (size > kMaxDatagramPayload) return WSAEMSGSIZE;
	if (target->ina.s_addr == INADDR_BROADCAST && !socket->broadcast) return WSAEACCES;
	if (!socket->bound) {
		socket->port = EphemeralPort(socket->kind);
		socket->bound = true;
	}
	return 0;   // lost: no one is reached through xlive
}

int SocketModule::RecvFrom(SOCKET s, uint8_t* /*buf*/, size_t /*cap*/, size_t& got, Endpoint* /*from*/) {
	Lock hold(lock_);
	got = 0;
	SocketPtr socket = Find(s);
	if (!socket) return WSAENOTSOCK;
	if (socket->kind == SocketKind::Tcp) return socket->refused ? WSAECONNREFUSED : WSAENOTCONN;
	if (socket->nonBlocking) return WSAEWOULDBLOCK;
	return WaitForClose(hold, *socket);
}

int SocketModule::Select(SelectItem* items, size_t n, std::optional<uint32_t> timeoutMs, int& count) {
	Lock hold(lock_);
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
		// Nothing changes a socket's readiness but its close (which makes the next look fail with WSAENOTSOCK).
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

size_t SocketModule::Waiting() const {
	Lock hold(lock_);
	return waiting_;
}

SocketModule* CreateSocketModule(Context& context) {
	auto* module = new SocketModule(context);
	context.sockets = module;
	return module;
}

void DestroySocketModule(SocketModule* module) {
	if (!module) return;
	Context& context = module->context_;
	if (context.sockets == module) context.sockets = nullptr;
	delete module;
}

} // namespace xlive
