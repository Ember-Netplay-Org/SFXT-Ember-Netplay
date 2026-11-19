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

#include "FrameTransport.hxx"
#include "Ports.hxx"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace xlive {

class Log;

// B per I4/I11: SFXT_BRIDGE_PORT when UsablePortBase (Ports.hxx, the sidecar's window), else kDefaultBridgePort. A
// rejected value is logged once per process, to log when one is given. XD fills LinkSettings::portBase with this.
uint16_t PortBaseFromEnvironment(Log* log = nullptr);

// L per I11: SFXT_LINK_PORT, else B (PortBaseFromEnvironment). SFXT_LINK_PORT only has to be a port 1..65535 (the e2e
// hub's L=16900 is no instance's base); one that is not counts as unset, so a typo falls back rather than to port 0.
uint16_t LinkPortFromEnvironment(Log* log = nullptr);

struct LinkOptions {
	uint16_t linkPort = kDefaultBridgePort;   // L
	uint32_t retryMs = 500;                    // between connection attempts (I2 client rule)
	uint32_t registerMs = 1000;                // between REGISTER datagrams until the echo (I2)
	// BETA3 (I11 SFXT_LINK_DELAY_MS, tests only): the first connection attempt waits this long, so a game seated in a boot
	// room reads its XNADDR before the seat, as a player's game does (it boots, then opens a room).
	uint32_t firstAttemptDelayMs = 0;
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

class LinkTransport final : public FrameTransport {
public:
	explicit LinkTransport(LinkOptions options = {});
	~LinkTransport() override;   // stops
	LinkTransport(const LinkTransport&) = delete;
	LinkTransport& operator=(const LinkTransport&) = delete;

	// Start and Stop come from the thread that owns the transport, never from a listener callback (Stop joins the
	// thread those run on). SendDatagram reads the datagram socket without a lock (it is the per-frame VDP path), and
	// Stop closes that socket: the caller must call Stop only once no game or QoS thread can call SendDatagram any more
	// (the XD teardown order). The transport does not enforce this.
	void Start(const link::Hello& hello, ITransportListener* listener) override;
	void Stop() override;

	void SendDatagram(link::DatagramKind kind, uint8_t dstSeat, uint16_t srcPort, uint16_t dstPort,
		const uint8_t* payload, size_t size) override;
	uint32_t NowMs() const override;
	// NAME: the name the HELLO of every later connect carries (a new room's bridge); the link up now keeps its own.
	void SetHelloName(const std::string& name);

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

	// Queues the frame for the I/O thread (FrameTransport's calls all end here).
	void SendFrame(const link::Frame& frame) override;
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
	link::Hello hello_;   // its name under lock_ once started (SetHelloName)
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
	HANDLE wake_ = nullptr;   // set by SendFrame (when the queue was empty) and by Stop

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
