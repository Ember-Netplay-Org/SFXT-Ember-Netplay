// XSockets with no game traffic (XLIVE_API §8; PIVOT_SF4_STYLE.md): the title's sockets the game makes at its LIVE
// bring-up (VDP :1002 blocking, VDP :1000, TCP :1000 listening, UDP :1001, TRACE_SPEC §2) as a table of virtual
// sockets that reach no one. The game's online flow, the only code that ever sent on them, is gone: a match is an
// Ember room's forced Versus on GGPO, whose packets go through the bridge on their own ports (I4), never through
// xlive. So a datagram sent is lost as on a network with no peer, nothing ever arrives, a TCP connect is refused and a
// listener never has a connection to accept. What the game's code still needs, and this module keeps:
//
//   - Each protocol is its own port namespace: VDP :1000, TCP :1000, UDP :1001 and VDP :1002 coexist.
//   - Nonblocking calls say WSAEWOULDBLOCK; a refused connect turns the socket readable and puts it in the except set
//     (Socket::vf16, C:0x7C6CB0, polls read and except).
//   - The QoS ping socket (:1002) is blocking: its recvfrom waits, and XSocketClose from another thread wakes it with
//     WSAEINTR (the "QoS Recv" thread, C:0x7C4900, exits that way).
//
// Thread-safe: the game's main thread and its QoS threads come in here; one lock guards the table.
//
// The Community (C:) addresses are TRANSPORT.md's ports of the Steam functions (masked byte-window matches, §1.2).
#pragma once

#include "Net.hxx"
#include "XliveTypes.hxx"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

namespace xlive {

struct Context;

enum class SocketKind : uint8_t {
	Vdp,   // (AF_INET, SOCK_DGRAM, 254)
	Udp,   // (AF_INET, SOCK_DGRAM, 17)
	Tcp,   // (AF_INET, SOCK_STREAM, 6)
};

// A virtual endpoint: an IN_ADDR and a port in host order.
struct Endpoint {
	IN_ADDR ina{};
	uint16_t port = 0;
};

// The largest datagram sendto takes, as Winsock's for UDP over IPv4. The game's own maximum is 1200 B (TRANSPORT §2.2).
constexpr size_t kMaxDatagramPayload = 65507;
// Ports handed to a socket that sends or connects unbound, as Winsock's dynamic range.
constexpr uint16_t kFirstEphemeralPort = 49152;

// Which conditions a select asks about, and which hold.
struct Readiness {
	bool read = false;
	bool write = false;
	bool except = false;
};

struct SelectItem {
	SOCKET handle = INVALID_SOCKET;
	Readiness want;
	Readiness ready;   // filled by Select
};

// XC2's module (Context::sockets): the XNet answers and the socket table of one xlive. Every operation returns 0 or
// a Winsock error code (WSAE*); the API layer (ApiSockets.cxx) turns that into SOCKET_ERROR and the thread's last error.
struct SocketModule {
	explicit SocketModule(Context& context);
	~SocketModule();
	SocketModule(const SocketModule&) = delete;
	SocketModule& operator=(const SocketModule&) = delete;

	Net net;

	int Create(int af, int type, int protocol, SOCKET& out);
	int Close(SOCKET s);
	int SetNonBlocking(SOCKET s, bool nonBlocking);
	int BytesReadable(SOCKET s, ULONG& out);   // FIONREAD: nothing ever arrives
	int SetBroadcast(SOCKET s, bool on);
	int Kind(SOCKET s, SocketKind& out);
	int TakeError(SOCKET s, int& out);   // SO_ERROR: a refused connect's error, then 0
	int Bind(SOCKET s, Endpoint local);
	int Listen(SOCKET s, int backlog);
	// A listener never has a connection: WSAEWOULDBLOCK, or (blocking) a wait until the socket closes.
	int Accept(SOCKET s, SOCKET& out, Endpoint& peer);
	// Refused: no one is there to answer.
	int Connect(SOCKET s, Endpoint to);
	int PeerName(SOCKET s, Endpoint& out);
	int Send(SOCKET s, const uint8_t* bytes, size_t size);
	// to may be null for a stream (ignored there, as Winsock does); a datagram without one is WSAEDESTADDRREQ. A
	// datagram that is sent is lost (0): no member is reached through xlive.
	int SendTo(SOCKET s, const uint8_t* bytes, size_t size, const Endpoint* to);
	// got = bytes copied (always 0: nothing arrives). from may be null (recv).
	int RecvFrom(SOCKET s, uint8_t* buf, size_t cap, size_t& got, Endpoint* from);
	// Fills each item's ready; count = items with any wanted condition. timeoutMs: nothing = wait until one is ready,
	// 0 = poll (what the game always passes). WSAENOTSOCK if any handle is not this module's.
	int Select(SelectItem* items, size_t n, std::optional<uint32_t> timeoutMs, int& count);

	// Calls waiting in a blocking recv, accept or select right now (tests wait for a thread to block).
	size_t Waiting() const;

private:
	friend void DestroySocketModule(SocketModule* module);

	struct VirtualSocket {
		SOCKET handle = INVALID_SOCKET;
		SocketKind kind = SocketKind::Vdp;
		bool nonBlocking = false;   // Winsock's default is blocking; the game's policies set FIONBIO right after create
		bool bound = false;
		uint16_t port = 0;
		bool broadcast = false;   // SO_BROADCAST: needed to send to 255.255.255.255, as in Winsock
		bool closed = false;      // XSocketClose ran: a blocked call on it ends with WSAEINTR
		bool listening = false;   // TCP
		bool refused = false;     // TCP: a connect was refused (readable, in the except set; recv and send fail)
		int pendingError = 0;     // SO_ERROR
	};
	using SocketPtr = std::shared_ptr<VirtualSocket>;
	using Lock = std::unique_lock<std::mutex>;

	SocketPtr Find(SOCKET s) const;
	bool PortInUse(SocketKind kind, uint16_t port) const;
	bool Listening(uint16_t port, const VirtualSocket& except) const;
	uint16_t EphemeralPort(SocketKind kind);
	Readiness ReadyOf(const VirtualSocket& socket) const;
	// Blocks a call on a blocking socket until it closes (nothing else can end the wait): WSAEINTR.
	int WaitForClose(Lock& hold, const VirtualSocket& socket);

	Context& context_;
	mutable std::mutex lock_;
	std::condition_variable changed_;   // a socket closed: blocked calls look again
	std::map<SOCKET, SocketPtr> sockets_;
	uint16_t nextEphemeral_ = kFirstEphemeralPort;
	size_t waiting_ = 0;
};

} // namespace xlive
