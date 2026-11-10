// The XSocket ordinals (1-4, 6-8, 10-15, 18, 20, 22, 24, 27, 34; XLIVE_API §8) on the thread's Context. This is the
// Win32 edge: sockaddr, fd_set, timeval and optval buffers become SocketModule's typed calls, and a failure becomes
// SOCKET_ERROR plus the thread's last error, which the game reads with XSocketWSAGetLastError (27).
#include "Api.hxx"
#include "Context.hxx"
#include "Sockets.hxx"

#include <array>
#include <cstring>

namespace xlive::api {
namespace {

// Per thread, as Winsock's: the QoS threads fail their recvfrom while the main thread's sends succeed.
thread_local INT t_lastError = 0;

constexpr WORD kWinsockVersion = MAKEWORD(2, 2);
constexpr INT kOptionSize = sizeof(int);   // every option the game sets or reads is an int (TRANSPORT §1.2)

INT Failed(int error) {
	t_lastError = error;
	return SOCKET_ERROR;
}

SocketModule* Module() {
	Context* context = Context::Current();
	return context ? context->sockets : nullptr;
}

int ToEndpoint(const sockaddr* name, INT namelen, Endpoint& out) {
	if (!name || namelen < static_cast<INT>(sizeof(sockaddr_in))) return WSAEFAULT;
	sockaddr_in in;
	std::memcpy(&in, name, sizeof in);
	if (in.sin_family != AF_INET) return WSAEAFNOSUPPORT;
	out.ina = in.sin_addr;
	out.port = ntohs(in.sin_port);
	return 0;
}

bool FitsAddress(const sockaddr* name, const INT* namelen) {
	return name && namelen && *namelen >= static_cast<INT>(sizeof(sockaddr_in));
}

void FromEndpoint(const Endpoint& endpoint, sockaddr* name, INT* namelen) {
	sockaddr_in in{};
	in.sin_family = AF_INET;
	in.sin_port = htons(endpoint.port);
	in.sin_addr = endpoint.ina;
	std::memcpy(name, &in, sizeof in);
	*namelen = sizeof in;
}

// One fd_set entry and the condition it asks about; a select's three sets are flattened into these and back.
constexpr size_t kMaxSelectItems = 3 * FD_SETSIZE;

bool Gather(fd_set* set, Readiness want, std::array<SelectItem, kMaxSelectItems>& items, size_t& n) {
	if (!set) return true;
	if (set->fd_count > FD_SETSIZE) return false;
	for (u_int i = 0; i < set->fd_count; ++i) {
		items[n].handle = set->fd_array[i];
		items[n].want = want;
		++n;
	}
	return true;
}

// Keeps the set's ready entries, in order, as select does; at is where this set's items start.
void Scatter(fd_set* set, const std::array<SelectItem, kMaxSelectItems>& items, size_t& at) {
	if (!set) return;
	u_int kept = 0;
	const u_int count = set->fd_count;
	for (u_int i = 0; i < count; ++i, ++at) {
		const Readiness& r = items[at].ready;
		if (r.read || r.write || r.except) set->fd_array[kept++] = items[at].handle;
	}
	set->fd_count = kept;
}

} // namespace

INT XWSAStartup(WORD wVersionRequested, LPWSADATA lpWSAData) {
	// The virtual sockets need no Winsock; LinkTransport starts its own for the link to the bridge.
	if (lpWSAData) {
		std::memset(lpWSAData, 0, sizeof *lpWSAData);
		lpWSAData->wVersion = kWinsockVersion;
		lpWSAData->wHighVersion = kWinsockVersion;
		static constexpr char kDescription[] = "Ember xlive";
		static constexpr char kStatus[] = "Running";
		std::memcpy(lpWSAData->szDescription, kDescription, sizeof kDescription);
		std::memcpy(lpWSAData->szSystemStatus, kStatus, sizeof kStatus);
	}
	if (Context* context = Context::Current()) context->log.Printf("XWSAStartup 0x%x -> 0", wVersionRequested);
	return 0;
}

INT XWSACleanup() {
	// Sockets stay open: the game closes each one itself (TRACE_SPEC §2.8), and closing them here would break a title
	// that cleans up one use of XNet while another still runs.
	if (Context* context = Context::Current()) context->log.Printf("XWSACleanup -> 0");
	return 0;
}

SOCKET XSocketCreate(INT af, INT type, INT protocol) {
	SocketModule* module = Module();
	if (!module) {
		t_lastError = WSANOTINITIALISED;
		return INVALID_SOCKET;
	}
	SOCKET s = INVALID_SOCKET;
	if (int error = module->Create(af, type, protocol, s)) {
		t_lastError = error;
		return INVALID_SOCKET;
	}
	return s;
}

INT XSocketClose(SOCKET s) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	int error = module->Close(s);
	return error ? Failed(error) : 0;
}

INT XSocketIOCTLSocket(SOCKET s, LONG cmd, ULONG* argp) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!argp) return Failed(WSAEFAULT);
	int error = 0;
	switch (static_cast<u_long>(cmd)) {
	case FIONBIO: error = module->SetNonBlocking(s, *argp != 0); break;
	case FIONREAD: error = module->BytesReadable(s, *argp); break;
	default: error = WSAEINVAL; break;
	}
	return error ? Failed(error) : 0;
}

INT XSocketSetSockOpt(SOCKET s, INT level, INT optname, const char* optval, INT optlen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	SocketKind kind;
	if (int error = module->Kind(s, kind)) return Failed(error);
	if (level == SOL_SOCKET && optname == SO_BROADCAST) {
		if (!optval || optlen < kOptionSize) return Failed(WSAEFAULT);
		int on = 0;
		std::memcpy(&on, optval, sizeof on);
		int error = module->SetBroadcast(s, on != 0);
		return error ? Failed(error) : 0;
	}
	// TCP_NODELAY and anything else: accepted with no effect. The link has no Nagle and no buffers to tune, and a
	// failure here would end a game connection over an option that cannot matter to it.
	if (!(level == IPPROTO_TCP && optname == TCP_NODELAY)) {
		Context::Current()->log.Printf("XSocketSetSockOpt 0x%x level 0x%x option 0x%x ignored", static_cast<unsigned>(s),
			level, optname);
	}
	return 0;
}

INT XSocketGetSockOpt(SOCKET s, INT level, INT optname, char* optval, INT* optlen) {
	// D22: SO_TYPE and SO_ERROR only (exported for the ordinal list; SFTK.exe does not import it).
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!optval || !optlen || *optlen < kOptionSize) return Failed(WSAEFAULT);
	if (level != SOL_SOCKET || (optname != SO_TYPE && optname != SO_ERROR)) return Failed(WSAENOPROTOOPT);
	int value = 0;
	if (optname == SO_TYPE) {
		SocketKind kind;
		if (int error = module->Kind(s, kind)) return Failed(error);
		value = kind == SocketKind::Tcp ? SOCK_STREAM : SOCK_DGRAM;
	} else if (int error = module->TakeError(s, value)) {
		return Failed(error);
	}
	std::memcpy(optval, &value, sizeof value);
	*optlen = kOptionSize;
	return 0;
}

INT XSocketGetPeerName(SOCKET s, sockaddr* name, INT* namelen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!FitsAddress(name, namelen)) return Failed(WSAEFAULT);
	Endpoint peer;
	if (int error = module->PeerName(s, peer)) return Failed(error);
	FromEndpoint(peer, name, namelen);
	return 0;
}

INT XSocketBind(SOCKET s, const sockaddr* name, INT namelen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	Endpoint local;
	if (int error = ToEndpoint(name, namelen, local)) return Failed(error);
	int error = module->Bind(s, local);
	return error ? Failed(error) : 0;
}

INT XSocketConnect(SOCKET s, const sockaddr* name, INT namelen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	Endpoint to;
	if (int error = ToEndpoint(name, namelen, to)) return Failed(error);
	int error = module->Connect(s, to);
	return error ? Failed(error) : 0;
}

INT XSocketListen(SOCKET s, INT backlog) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	int error = module->Listen(s, backlog);
	return error ? Failed(error) : 0;
}

SOCKET XSocketAccept(SOCKET s, sockaddr* addr, INT* addrlen) {
	SocketModule* module = Module();
	if (!module) {
		t_lastError = WSANOTINITIALISED;
		return INVALID_SOCKET;
	}
	// The address is optional, but a buffer that is given must hold a sockaddr_in.
	if ((addr || addrlen) && !FitsAddress(addr, addrlen)) {
		t_lastError = WSAEFAULT;
		return INVALID_SOCKET;
	}
	SOCKET accepted = INVALID_SOCKET;
	Endpoint peer;
	if (int error = module->Accept(s, accepted, peer)) {
		t_lastError = error;
		return INVALID_SOCKET;
	}
	if (addr) FromEndpoint(peer, addr, addrlen);
	return accepted;
}

INT XSocketSelect(INT /*nfds*/, fd_set* readfds, fd_set* writefds, fd_set* exceptfds, const timeval* timeout) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!readfds && !writefds && !exceptfds) return Failed(WSAEINVAL);
	std::array<SelectItem, kMaxSelectItems> items;   // on the stack: the game selects every tick
	size_t n = 0;
	if (!Gather(readfds, Readiness{true, false, false}, items, n) ||
		!Gather(writefds, Readiness{false, true, false}, items, n) ||
		!Gather(exceptfds, Readiness{false, false, true}, items, n)) {
		return Failed(WSAEINVAL);
	}
	std::optional<uint32_t> timeoutMs;
	if (timeout) {
		if (timeout->tv_sec < 0 || timeout->tv_usec < 0) return Failed(WSAEINVAL);
		// Rounded up, so a short wait is a wait and not a poll.
		timeoutMs = static_cast<uint32_t>(timeout->tv_sec) * 1000u + (static_cast<uint32_t>(timeout->tv_usec) + 999u) / 1000u;
	}
	int count = 0;
	if (int error = module->Select(items.data(), n, timeoutMs, count)) return Failed(error);
	size_t at = 0;
	Scatter(readfds, items, at);
	Scatter(writefds, items, at);
	Scatter(exceptfds, items, at);
	return count;
}

INT XSocketRecv(SOCKET s, char* buf, INT len, INT /*flags*/) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!buf || len < 0) return Failed(WSAEFAULT);
	size_t got = 0;
	if (int error = module->RecvFrom(s, reinterpret_cast<uint8_t*>(buf), static_cast<size_t>(len), got, nullptr)) {
		return Failed(error);
	}
	return static_cast<INT>(got);
}

INT XSocketRecvFrom(SOCKET s, char* buf, INT len, INT /*flags*/, sockaddr* from, INT* fromlen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if (!buf || len < 0) return Failed(WSAEFAULT);
	if ((from || fromlen) && !FitsAddress(from, fromlen)) return Failed(WSAEFAULT);
	size_t got = 0;
	Endpoint source;
	if (int error = module->RecvFrom(s, reinterpret_cast<uint8_t*>(buf), static_cast<size_t>(len), got, &source)) {
		return Failed(error);
	}
	if (from) FromEndpoint(source, from, fromlen);
	return static_cast<INT>(got);
}

INT XSocketSend(SOCKET s, const char* buf, INT len, INT /*flags*/) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if ((!buf && len) || len < 0) return Failed(WSAEFAULT);
	if (int error = module->Send(s, reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(len))) {
		return Failed(error);
	}
	return len;
}

INT XSocketSendTo(SOCKET s, const char* buf, INT len, INT /*flags*/, const sockaddr* to, INT tolen) {
	SocketModule* module = Module();
	if (!module) return Failed(WSANOTINITIALISED);
	if ((!buf && len) || len < 0) return Failed(WSAEFAULT);
	// A stream ignores the address (Winsock does for a connected socket); a datagram needs one.
	Endpoint target;
	if (to) {
		if (int error = ToEndpoint(to, tolen, target)) return Failed(error);
	}
	if (int error = module->SendTo(s, reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(len),
			to ? &target : nullptr)) {
		return Failed(error);
	}
	return len;
}

INT XSocketWSAGetLastError() { return t_lastError; }

INT XWSAFDIsSet(SOCKET fd, fd_set* set) {
	// __WSAFDIsSet, without a context: FD_ISSET on the game's own set.
	if (!set) return 0;
	const u_int count = set->fd_count > FD_SETSIZE ? FD_SETSIZE : set->fd_count;
	for (u_int i = 0; i < count; ++i) {
		if (set->fd_array[i] == fd) return 1;
	}
	return 0;
}

} // namespace xlive::api
