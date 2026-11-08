// The real ITransport (package XT): an I2 client of the bridge or hub on 127.0.0.1:L (BUILD_PLAN §2 I2, I4, I11).
//
// One I/O thread owns both sockets. It connects the TCP link (and keeps retrying every 500 ms while there is none),
// sends HELLO first on every connection, reads and decodes frames, and hands each event to the listener on that
// thread. Frames from the game's threads only go into a queue under a short lock, so no ITransport call ever waits on
// the bridge: a stalled bridge grows the queue, and a bridge that stops reading altogether (the queue passes
// LinkOptions::maxQueuedBytes) is dropped and reconnected like one that exited.
//
// Datagrams skip the queue: the UDP socket is nonblocking and a loopback sendto never waits, so the caller's thread
// sends them itself and VDP keeps its frame-time latency. After each SEAT the I/O thread sends REGISTER every second
// until the bridge echoes one, which is how the bridge learns this xlive's UDP port.
//
// A link that goes down (the bridge exited, closed it after DENY, or sent bytes that do not decode) is reported with
// OnLinkDown, and the frames still queued for it are dropped: the core treats every connection as reset. The next
// connection gets a new SEAT, which the core treats as a new identity.
#pragma once

#include "ITransport.hxx"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace xlive {

class Log;

constexpr uint16_t kDefaultBridgePort = 17000;   // B when SFXT_BRIDGE_PORT is unset (I11)

// L per I11: SFXT_LINK_PORT, else SFXT_BRIDGE_PORT (B), else 17000. A value that is not a port 1..65535 counts as
// unset, so a typo falls back to the default rather than to port 0.
uint16_t LinkPortFromEnvironment();

struct LinkOptions {
	uint16_t linkPort = kDefaultBridgePort;   // L
	uint32_t retryMs = 500;                    // between connection attempts (I2 client rule)
	uint32_t registerMs = 1000;                // between REGISTER datagrams until the echo (I2)
	// The frames queued for a bridge that is not reading. Far above anything the game sends (XSockets caps each TCP
	// connection at 1 MiB in flight), so passing it means the bridge is wedged, not slow.
	size_t maxQueuedBytes = 16u << 20;
	Log* log = nullptr;                        // protocol errors and dropped links; not owned, may be null
};

// The frames waiting for the link, in blocks that never reallocate once reserved, so queueing a frame is one copy no
// matter how far behind the bridge is (a single growing vector would copy everything queued so far on each
// growth, on the game's thread). Not thread-safe: LinkTransport guards it with its lock.
class FrameQueue {
public:
	// The block to encode the next frame into: it has room for the largest frame without reallocating.
	std::vector<uint8_t>& Tail();
	// Moves the oldest block into out (whose old buffer is kept for reuse). False when nothing is queued.
	bool Take(std::vector<uint8_t>& out);
	// Called after a frame was encoded into Tail(), with the bytes it added.
	void Added(size_t bytes) { bytes_ += bytes; }
	void Clear();
	size_t bytes() const { return bytes_; }

private:
	void Recycle(std::vector<uint8_t>&& block);

	std::deque<std::vector<uint8_t>> blocks_;
	std::vector<std::vector<uint8_t>> spare_;
	size_t bytes_ = 0;
};

class LinkTransport final : public ITransport {
public:
	explicit LinkTransport(LinkOptions options = {});
	~LinkTransport() override;   // stops
	LinkTransport(const LinkTransport&) = delete;
	LinkTransport& operator=(const LinkTransport&) = delete;

	// Start and Stop come from the thread that owns the transport, never from a listener callback (Stop joins the
	// thread those run on).
	void Start(const link::Hello& hello, ITransportListener* listener) override;
	void Stop() override;

	void TcpOpen(const link::TcpOpen&) override;
	void TcpAccept(uint32_t conn) override;
	void TcpRefuse(uint32_t conn) override;
	void TcpData(uint32_t conn, const uint8_t* bytes, size_t size) override;
	void TcpFin(uint32_t conn) override;
	void TcpReset(uint32_t conn) override;
	void SessionPut(const link::SessionRecord&) override;
	void SessionDel(const XNKID&) override;
	void SendLine(uint8_t dstSeat, const std::string& utf8) override;
	void SendDatagram(link::DatagramKind kind, uint8_t dstSeat, uint16_t srcPort, uint16_t dstPort,
		const uint8_t* payload, size_t size) override;
	uint32_t NowMs() const override;

	// For tests and diagnostics.
	bool linkUp() const { return datagramsUp_.load(std::memory_order_acquire); }
	bool registered() const { return registered_.load(std::memory_order_acquire); }
	uint32_t connects() const { return connects_.load(std::memory_order_acquire); }
	uint16_t udpPort() const { return udpPort_; }   // this xlive's datagram port, once started

private:
	enum class State : uint8_t {
		Waiting,      // no link; the next attempt is due at nextAttemptMs_
		Connecting,   // a nonblocking connect is in flight
		Up,           // connected, HELLO queued first
	};

	void Enqueue(const link::Frame& frame);
	void Run();

	// I/O thread only.
	void BeginConnect(uint32_t now);
	void OnConnected();
	void LinkDown(const char* why);
	// Each returns why the link failed, or null while it is fine.
	const char* Flush();
	const char* Receive();
	void Dispatch(const link::Frame& frame);
	void ReceiveDatagrams();
	void SendRegister(uint32_t now);
	void SendBye();
	uint32_t WaitMs(uint32_t now) const;
	void CloseTcp();

	const LinkOptions options_;
	const sockaddr_in bridge_;   // 127.0.0.1:L, for TCP and datagrams
	link::Hello hello_;
	ITransportListener* listener_ = nullptr;
	std::thread thread_;

	// Shared with the callers' threads, under lock_.
	std::mutex lock_;
	FrameQueue queue_;
	bool accepting_ = false;   // frames are queued only while the link is up
	bool overflow_ = false;    // the queue passed maxQueuedBytes: the I/O thread drops the link
	bool stopping_ = false;

	// Read by any thread without the lock.
	std::atomic<bool> datagramsUp_{false};
	std::atomic<bool> registered_{false};
	std::atomic<uint8_t> seat_{link::kAnySeat};   // own seat for REGISTER, once SEAT has come
	std::atomic<uint32_t> connects_{0};

	// Fixed between Start and Stop.
	SOCKET udp_ = INVALID_SOCKET;
	uint16_t udpPort_ = 0;
	WSAEVENT udpEvent_ = WSA_INVALID_EVENT;
	WSAEVENT tcpEvent_ = WSA_INVALID_EVENT;
	HANDLE wake_ = nullptr;   // set by Enqueue (when the queue was empty) and by Stop

	// I/O thread only.
	SOCKET tcp_ = INVALID_SOCKET;
	State state_ = State::Waiting;
	uint32_t nextAttemptMs_ = 0;
	uint32_t connectStartMs_ = 0;
	bool writeBlocked_ = false;    // the last send hit WSAEWOULDBLOCK; FD_WRITE says when to go on
	bool seated_ = false;
	uint32_t nextRegisterMs_ = 0;
	std::vector<uint8_t> sending_;   // the block being written, from queue_
	size_t sent_ = 0;
	std::vector<uint8_t> inbox_;     // TCP bytes read and not yet decoded
	std::vector<uint8_t> datagramIn_;
};

} // namespace xlive
