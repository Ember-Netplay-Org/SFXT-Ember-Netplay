// What xlive's core needs from the link to its bridge or hub: the I2 operations, one to one (BUILD_PLAN §2 I2,
// frozen). LinkTransport (package XT) is the one real implementation; tests/xlive/fake_transport.hxx is the
// in-memory one for unit tests; both map the frame calls through FrameTransport.hxx. The core never sees sockets,
// threads or frames: only these calls.
#pragma once

#include "LinkProtocol.hxx"

#include <cstdint>
#include <string>

namespace xlive {

// Events from the bridge. They may come on any thread (LinkTransport's reader thread, or whichever thread pumps a
// fake), so a listener takes its own lock. Every event has an empty default: a module listens to what it owns.
class ITransportListener {
public:
	virtual ~ITransportListener() = default;

	// The TCP link is up and HELLO has gone out. Seats and members come next.
	virtual void OnLinkUp() {}
	// The link is gone (the bridge exited or restarted). Every member is gone with it; after a reconnect a new SEAT
	// means a new identity, so the core treats it as leaving and joining again.
	virtual void OnLinkDown() {}
	virtual void OnSeat(const link::Seat&) {}
	virtual void OnMember(const link::Member&) {}
	// The bridge refused this member; it closes the link after this.
	virtual void OnDeny(link::DenyReason) {}

	virtual void OnTcpIncoming(const link::TcpIncoming&) {}
	virtual void OnTcpAccepted(uint32_t /*conn*/) {}
	virtual void OnTcpRefused(uint32_t /*conn*/) {}
	virtual void OnTcpData(uint32_t /*conn*/, const uint8_t* /*bytes*/, size_t /*size*/) {}
	virtual void OnTcpFin(uint32_t /*conn*/) {}
	virtual void OnTcpReset(uint32_t /*conn*/) {}

	virtual void OnSession(uint8_t /*hostSeat*/, const link::SessionRecord&) {}
	virtual void OnSessionDel(uint8_t /*hostSeat*/, const XNKID&) {}
	virtual void OnLine(uint8_t /*srcSeat*/, const std::string& /*utf8*/) {}
	// A VDP or UDP datagram from a member; REGISTER echoes stay inside the transport.
	virtual void OnDatagram(link::DatagramKind, uint8_t /*srcSeat*/, uint16_t /*srcPort*/, uint16_t /*dstPort*/,
		const uint8_t* /*payload*/, size_t /*size*/) {}
};

// Calls into the bridge. None blocks: a transport queues and returns, so the game's threads never wait on the link.
// A call while the link is down is dropped: the core has had OnLinkDown and treats every connection as reset.
class ITransport {
public:
	virtual ~ITransport() = default;

	// Connects (and keeps reconnecting), sends hello on each connect, and delivers events to listener until Stop.
	virtual void Start(const link::Hello& hello, ITransportListener* listener) = 0;
	// Sends BYE and closes; no event is delivered after it returns.
	virtual void Stop() = 0;

	virtual void TcpOpen(const link::TcpOpen&) = 0;
	virtual void TcpAccept(uint32_t conn) = 0;   // answers an incoming connection
	virtual void TcpRefuse(uint32_t conn) = 0;
	virtual void TcpData(uint32_t conn, const uint8_t* bytes, size_t size) = 0;   // split into 16 KiB frames as needed
	virtual void TcpFin(uint32_t conn) = 0;
	virtual void TcpReset(uint32_t conn) = 0;

	virtual void SessionPut(const link::SessionRecord&) = 0;
	virtual void SessionDel(const XNKID&) = 0;
	virtual void SendLine(uint8_t dstSeat /* link::kAllOthers = every other */, const std::string& utf8) = 0;
	virtual void SendDatagram(link::DatagramKind kind, uint8_t dstSeat /* link::kAllOthers */, uint16_t srcPort,
		uint16_t dstPort, const uint8_t* payload, size_t size) = 0;

	// Milliseconds on the transport's clock: timeGetTime for the real link, a manual clock in tests. Timeouts and the
	// log's stamps use it, so tests never sleep.
	virtual uint32_t NowMs() const = 0;
};

} // namespace xlive
