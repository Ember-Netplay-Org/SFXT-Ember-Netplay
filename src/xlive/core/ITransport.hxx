// What xlive's core needs from the link to its bridge or hub (BUILD_PLAN §2 I2): the room's seats and members and the
// sidecar's lines (EmberNet, I6). LinkTransport (package XT) is the one real implementation;
// tests/xlive/fake_transport.hxx is the in-memory one for unit tests. The core never sees sockets, threads or frames:
// only these calls.
//
// I2 also carries the game's own TCP connections, datagrams and session records. Those were the game's online flow's,
// which is gone (PIVOT_SF4_STYLE.md): xlive sends none of those frames, and a transport drops any it receives. The
// wire format is unchanged (LinkProtocol.hxx still codes every frame), so a bridge of either age links.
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
	virtual void OnLine(uint8_t /*srcSeat*/, const std::string& /*utf8*/) {}
};

// Calls into the bridge. None blocks: a transport queues and returns, so the game's threads never wait on the link.
// A call while the link is down is dropped.
class ITransport {
public:
	virtual ~ITransport() = default;

	// Connects (and keeps reconnecting), sends hello on each connect, and delivers events to listener until Stop.
	virtual void Start(const link::Hello& hello, ITransportListener* listener) = 0;
	// Sends BYE and closes; no event is delivered after it returns.
	virtual void Stop() = 0;

	virtual void SendLine(uint8_t dstSeat /* link::kAllOthers = every other */, const std::string& utf8) = 0;

	// Milliseconds on the transport's clock: timeGetTime for the real link, a manual clock in tests. Timeouts and the
	// log's stamps use it, so tests never sleep.
	virtual uint32_t NowMs() const = 0;
};

} // namespace xlive
