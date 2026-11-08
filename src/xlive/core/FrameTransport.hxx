// The ITransport calls that are one I2 frame each (BUILD_PLAN §2 I2), mapped once: TCP and control frames, sessions
// and lines become link::Frame values for SendFrame, and TcpData is split into kMaxTcpChunk frames here. LinkTransport
// and tests/xlive/fake_transport.hxx derive from it and say only how a frame leaves; Start, Stop, SendDatagram and
// NowMs stay theirs. The extra virtual call per frame is on the lobby path (TCP and control), never per-frame VDP.
#pragma once

#include "ITransport.hxx"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xlive {

class FrameTransport : public ITransport {
public:
	void TcpOpen(const link::TcpOpen& f) override { SendFrame(link::Frame{f}); }
	void TcpAccept(uint32_t conn) override {
		SendFrame(link::Frame{link::TcpControl{link::TcpSignal::Accepted, conn}});
	}
	void TcpRefuse(uint32_t conn) override { SendFrame(link::Frame{link::TcpControl{link::TcpSignal::Refused, conn}}); }
	void TcpData(uint32_t conn, const uint8_t* bytes, size_t size) override {
		// The frame owns a copy of each chunk; TCP is the lobby's traffic (a few KiB per match), not per-frame input.
		for (size_t at = 0; at < size; at += link::kMaxTcpChunk) {
			size_t n = (std::min)(size - at, link::kMaxTcpChunk);
			SendFrame(link::Frame{link::TcpData{conn, std::vector<uint8_t>(bytes + at, bytes + at + n)}});
		}
	}
	void TcpFin(uint32_t conn) override { SendFrame(link::Frame{link::TcpControl{link::TcpSignal::Fin, conn}}); }
	void TcpReset(uint32_t conn) override { SendFrame(link::Frame{link::TcpControl{link::TcpSignal::Reset, conn}}); }
	void SessionPut(const link::SessionRecord& record) override { SendFrame(link::Frame{link::SessionPut{record}}); }
	// hostSeat is b→x only (LinkProtocol.hxx), so x→b carries 0.
	void SessionDel(const XNKID& xnkid) override { SendFrame(link::Frame{link::SessionDel{0, xnkid}}); }
	void SendLine(uint8_t dstSeat, const std::string& utf8) override {
		SendFrame(link::Frame{link::Line{dstSeat, utf8}});
	}

protected:
	// One x→b frame to the bridge, on the caller's thread; it must not block (see ITransport).
	virtual void SendFrame(const link::Frame& frame) = 0;
};

} // namespace xlive
