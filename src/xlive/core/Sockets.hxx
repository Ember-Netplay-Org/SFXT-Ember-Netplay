// XSockets over the link (XLIVE_API §8, TRANSPORT §7.4-§7.5): a table of virtual sockets, no Winsock socket for any
// game traffic. TCP becomes I2 TCP_* frames per connection, VDP and UDP become I2 datagrams to a seat, and the bridge
// is the switch. What the game's code needs from it, and so what this module guarantees:
//
//   - Each protocol is its own port namespace: VDP :1000, TCP :1000, UDP :1001 and VDP :1002 coexist, and several TCP
//     sockets bind :1000 (the listener and every outgoing connection, C:0x7C4FF0).
//   - send never sends part of a buffer and never says WOULDBLOCK: SendBuffer::vf3 (C:0xAF9240) sends once and resets
//     its buffer whatever the result, so either would lose game data. What xlive holds for a connection is capped
//     (kMaxTcpBuffered); past it the connection resets, as a stalled real one would.
//   - Two members that dial each other at once (both bound to :1000, each to the other's :1000) get one connection,
//     as TCP's simultaneous open gives (SELECT-SYNC, LOBBY_HOOKS §12). The game dials a member it learns of while
//     that member dials it (a later joiner dials everyone; an earlier member dials the joiner when the host's notice
//     beats the joiner's INCOMING, which any delay makes likely), and a peer that dialled refuses the accept of the
//     other (RemotePeer vf10 C:0x7C6120 returns 0 in state 2) without closing it, so each would send on its own dial
//     and read only that: neither would ever see the other's data. Here the dialled socket takes the crossing
//     INCOMING as its receive side: each member keeps sending on its own connection and reads the other's, so no
//     byte is lost or reordered and no tie-break is needed. The listener never sees that INCOMING.
//   - One stream per peer and port (BETA4): a second dial to a peer this module has a connection to (same local port,
//     same peer port) opens nothing; it sends on that stream and reads nothing, so the game's bytes are never split.
//   - connect says WOULDBLOCK and the socket turns writable on ACCEPTED; data sent before that is queued. recv says
//     WOULDBLOCK until data comes, 0 after the peer's FIN, -1 WSAECONNRESET / WSAECONNREFUSED after a reset or a
//     refusal (RecvBuffer::vf0, C:0xAF9660: 0 bytes = closed, a recv in progress must never say ENOTCONN).
//   - The QoS ping socket (:1002) is blocking: its recvfrom waits, and XSocketClose from another thread wakes it with
//     WSAEINTR (the "QoS Recv" thread, C:0x7C4900, exits that way).
//
// Thread-safe: the game's main thread, its two QoS threads and the transport's thread all come in here. One lock
// guards the table; the transport is called under it, which ITransport allows (no call blocks or calls back), and
// which keeps a connection's bytes in the order the game sent them. The other way round, a transport must not hold a
// lock its calls need while it delivers an event (the fake hub delivers unlocked; LinkTransport's reader must too), or
// a game thread sending and the reader delivering would wait on each other.
//
// The Community (C:) addresses are TRANSPORT.md's ports of the Steam functions (masked byte-window matches, §1.2).
#pragma once

#include "ITransport.hxx"
#include "Net.hxx"
#include "XliveTypes.hxx"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace xlive {

struct Context;

enum class SocketKind : uint8_t {
	Vdp,   // (AF_INET, SOCK_DGRAM, 254)
	Udp,   // (AF_INET, SOCK_DGRAM, 17)
	Tcp,   // (AF_INET, SOCK_STREAM, 6)
};

// A virtual endpoint: a member's IN_ADDR and a port in host order.
struct Endpoint {
	IN_ADDR ina{};
	uint16_t port = 0;
};

// What xlive itself holds for one TCP connection, each way (queued before ACCEPTED, or received and not yet read).
constexpr size_t kMaxTcpBuffered = 1024 * 1024;
// What a datagram socket holds unread. The game drains its sockets every tick (TRANSPORT §2.4); this only bounds a
// socket nobody reads (a closed menu's :1001) and is far above a battle's burst (about 60 x 122 B a second per peer).
constexpr size_t kMaxDatagramBacklog = 1024 * 1024;
// The largest payload one I2 datagram carries: a loopback UDP datagram less the I2 header. The game's own maximum is
// 1200 B (TRANSPORT §2.2).
constexpr size_t kMaxDatagramPayload = 65507 - link::kDatagramHeader;
// Ports handed to a socket that sends or connects unbound, as Winsock's dynamic range.
constexpr uint16_t kFirstEphemeralPort = 49152;
// listen's backlog is clamped to this; the game passes 16 (C:0x7C5070).
constexpr int kMaxBacklog = 64;
// How often the traffic counters are logged (BUILD_PLAN I10).
constexpr uint32_t kTrafficLogIntervalMs = 10000;

// The battle-input records the native lockstep sends on VDP :1000 (BATTLE_INPUT §7.1, sender Steam 0x829240; trace
// TRACE_SPEC §3 `03 00 11 01 07 01 ...`): TLV channel 3, payload [u8 slot][u8 key][u8 kind]..., kind 1 = inputs.
// With GGPO on the battle none may be sent (D21), so xlive counts them for M3's check.
constexpr uint8_t kTlvChannelBattleInput = 3;
constexpr uint8_t kBattleInputKindInputs = 1;
constexpr size_t kBattleInputKindOffset = 2;
// The kind-1 battle-input TLVs in one VDP payload: [u16 LE game-data length][TLVs: u8 channel, u16 BE length,
// payload] (TRANSPORT §2.1-§2.2). A malformed payload counts what parsed before the fault.
uint32_t CountBattleInputRecords(const uint8_t* payload, size_t size);

// The counters of the I10 traffic line, cumulative over the module's life. tcp_* are bytes, vdp_* datagrams.
struct TrafficCounts {
	uint32_t tcpTx = 0;
	uint32_t tcpRx = 0;
	uint32_t vdpTx = 0;
	uint32_t vdpRx = 0;
	uint32_t ch3Inputs = 0;
};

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
struct SocketModule : ITransportListener {
	explicit SocketModule(Context& context);
	~SocketModule() override;
	SocketModule(const SocketModule&) = delete;
	SocketModule& operator=(const SocketModule&) = delete;

	Net net;

	int Create(int af, int type, int protocol, SOCKET& out);
	int Close(SOCKET s);
	int SetNonBlocking(SOCKET s, bool nonBlocking);
	int BytesReadable(SOCKET s, ULONG& out);   // FIONREAD
	int SetBroadcast(SOCKET s, bool on);
	int Kind(SOCKET s, SocketKind& out);
	int TakeError(SOCKET s, int& out);   // SO_ERROR: the last connection error, then 0
	int Bind(SOCKET s, Endpoint local);
	int Listen(SOCKET s, int backlog);
	int Accept(SOCKET s, SOCKET& out, Endpoint& peer);
	int Connect(SOCKET s, Endpoint to);
	int PeerName(SOCKET s, Endpoint& out);
	// Whole buffers only: sent = size on success.
	int Send(SOCKET s, const uint8_t* bytes, size_t size);
	// to may be null for a stream (ignored there, as Winsock does); a datagram without one is WSAEDESTADDRREQ.
	int SendTo(SOCKET s, const uint8_t* bytes, size_t size, const Endpoint* to);
	// got = bytes copied. A datagram longer than cap is cut to cap and the rest dropped, with WSAEMSGSIZE (Winsock).
	// from may be null (recv).
	int RecvFrom(SOCKET s, uint8_t* buf, size_t cap, size_t& got, Endpoint* from);
	// Fills each item's ready; count = items with any wanted condition. timeoutMs: nothing = wait until one is ready,
	// 0 = poll (what the game always passes). WSAENOTSOCK if any handle is not this module's.
	int Select(SelectItem* items, size_t n, std::optional<uint32_t> timeoutMs, int& count);

	TrafficCounts Traffic() const;
	// Calls waiting in a blocking recv, accept, connect or select right now (tests wait for a thread to block).
	size_t Waiting() const;

	// ITransportListener: the bridge's side of every connection and datagram.
	void OnLinkDown() override;
	void OnMember(const link::Member&) override;
	void OnTcpIncoming(const link::TcpIncoming&) override;
	void OnTcpAccepted(uint32_t conn) override;
	void OnTcpRefused(uint32_t conn) override;
	void OnTcpData(uint32_t conn, const uint8_t* bytes, size_t size) override;
	void OnTcpFin(uint32_t conn) override;
	void OnTcpReset(uint32_t conn) override;
	void OnDatagram(link::DatagramKind kind, uint8_t srcSeat, uint16_t srcPort, uint16_t dstPort, const uint8_t* payload,
		size_t size) override;

private:
	friend void DestroySocketModule(SocketModule* module);

	enum class TcpState : uint8_t {
		Idle,         // created or bound
		Listening,
		Connecting,   // TCP_OPEN sent, no answer yet
		Connected,
		Failed,       // refused or reset: failure says which
	};

	struct InDatagram {
		Endpoint from;
		std::vector<uint8_t> bytes;
	};

	// An INCOMING the game has not accepted yet, with the dialler's address as Members had it when it came.
	struct PendingAccept {
		link::TcpIncoming incoming;
		IN_ADDR ina{};
	};

	struct VirtualSocket {
		SOCKET handle = INVALID_SOCKET;
		SocketKind kind = SocketKind::Vdp;
		bool nonBlocking = false;   // Winsock's default is blocking; the game's policies set FIONBIO right after create
		bool bound = false;
		uint16_t port = 0;
		bool broadcast = false;   // SO_BROADCAST: needed to send to 255.255.255.255, as in Winsock
		bool closed = false;    // XSocketClose ran: a blocked call on it ends with WSAEINTR

		// Datagram sockets.
		std::deque<InDatagram> inbox;
		size_t inboxBytes = 0;

		// TCP.
		TcpState tcp = TcpState::Idle;
		uint32_t conn = 0;
		// Simultaneous open: the peer's own dial to this socket's address, which carries the peer's data in (0 =
		// none). Only a socket that dialled has one; it then never reads conn (the peer never writes there).
		uint32_t crossedConn = 0;
		bool dialled = false;       // connect made this socket (an accepted one never crosses)
		// BETA4: a second dial to a peer and port this module already has a stream to: that stream's socket. This one
		// has no connection (conn 0): it sends on that stream and reads nothing (Connect).
		std::shared_ptr<VirtualSocket> mergedInto;
		bool receivedOnConn = false;   // the peer wrote on conn: an ordinary connection, too late to cross
		uint32_t txBytes = 0, rxBytes = 0;   // this connection's share of the traffic counters (the streams line)
		Endpoint peer;
		bool connectFailed = false;   // the except set: a connect that was refused
		int failure = 0;              // WSAECONNRESET or WSAECONNREFUSED once Failed
		int pendingError = 0;         // SO_ERROR
		std::vector<uint8_t> unsent;  // queued before ACCEPTED
		std::vector<uint8_t> received;
		size_t receivedAt = 0;        // read cursor into received
		bool peerFinished = false;
		int backlogMax = 0;
		std::deque<PendingAccept> backlog;
	};
	using SocketPtr = std::shared_ptr<VirtualSocket>;
	using Lock = std::unique_lock<std::mutex>;

	SocketPtr Find(SOCKET s) const;
	SocketPtr ByConn(uint32_t conn) const;
	SocketPtr Listener(uint16_t port) const;
	SocketPtr BoundDatagram(SocketKind kind, uint16_t port) const;
	bool PortInUse(SocketKind kind, uint16_t port) const;
	uint16_t EphemeralPort(SocketKind kind);
	int AutoBind(VirtualSocket& socket);
	uint32_t NextConn();
	std::optional<uint8_t> SeatOf(IN_ADDR ina) const;
	Readiness ReadyOf(const VirtualSocket& socket) const;
	int SendStream(VirtualSocket& socket, const uint8_t* bytes, size_t size);
	int RecvStream(Lock& hold, VirtualSocket& socket, uint8_t* buf, size_t cap, size_t& got);
	int RecvDatagram(Lock& hold, VirtualSocket& socket, uint8_t* buf, size_t cap, size_t& got, Endpoint* from);
	size_t Unread(const VirtualSocket& socket) const { return socket.received.size() - socket.receivedAt; }
	// The connection is over with error (WSAECONNRESET or WSAECONNREFUSED); tell the bridge too when it still knows it:
	// a reset for each of the socket's connections but cameOn, the one the bridge reported the end on.
	void Fail(VirtualSocket& socket, int error, bool tellBridge, uint32_t cameOn = 0);
	// A dialled socket to the dialler of incoming (same member, both ends :port): the open it crossed with, or null.
	SocketPtr CrossedDial(const link::TcpIncoming& incoming, IN_ADDR ina) const;
	// An open stream (dialled or accepted, not itself merged) from dialler's local port to to, or null.
	SocketPtr SameStream(const VirtualSocket& dialler, Endpoint to) const;
	Readiness MergedReadyOf(const VirtualSocket& socket) const;
	// Takes incoming as socket's receive side (simultaneous open) and accepts it at the bridge.
	void Cross(VirtualSocket& socket, uint32_t incomingConn, uint8_t seat);
	void RefuseBacklog(VirtualSocket& listener);
	// Blocks a call on a blocking socket until done() or the socket closes. WSAEINTR if it closed.
	template <typename Done>
	int Wait(Lock& hold, const VirtualSocket& socket, Done done);
	void LogTrafficIfDue();
	// Each open TCP connection's peer seat and bytes, one line, when it changed since the last one (SELECT-SYNC: a
	// stalled select shows which member's stream stopped).
	void LogStreamsIfChanged();
	ITransport* Bridge() const;

	Context& context_;
	mutable std::mutex lock_;
	std::condition_variable changed_;   // any socket's state moved: blocked calls look again
	std::map<SOCKET, SocketPtr> sockets_;
	uint32_t nextConn_ = 1;
	uint16_t nextEphemeral_ = kFirstEphemeralPort;
	size_t waiting_ = 0;
	TrafficCounts traffic_;
	std::optional<uint32_t> lastTrafficLog_;
	std::string lastStreams_;
};

} // namespace xlive
