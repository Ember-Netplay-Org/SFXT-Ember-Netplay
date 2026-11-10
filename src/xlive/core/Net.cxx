#include "Net.hxx"

#include "Context.hxx"

namespace xlive {
namespace {

// Writes v (0..255) at out, returns the digit count.
size_t FormatOctet(uint8_t v, char* out) {
	size_t n = 0;
	if (v >= 100) out[n++] = static_cast<char>('0' + v / 100);
	if (v >= 10) out[n++] = static_cast<char>('0' + v / 10 % 10);
	out[n++] = static_cast<char>('0' + v % 10);
	return n;
}

} // namespace

bool FormatInAddr(IN_ADDR ina, char* buf, size_t cch) {
	char quad[kInAddrStringSize];
	const auto& b = ina.S_un.S_un_b;
	const uint8_t octets[4] = {b.s_b1, b.s_b2, b.s_b3, b.s_b4};
	size_t n = 0;
	for (size_t i = 0; i < 4; ++i) {
		if (i) quad[n++] = '.';
		n += FormatOctet(octets[i], quad + n);
	}
	if (!buf || cch == 0) return false;
	if (n + 1 > cch) {
		buf[0] = '\0';
		return false;
	}
	std::memcpy(buf, quad, n);
	buf[n] = '\0';
	return true;
}

INT Net::Startup(const XNetStartupParams* params) {
	// The parameters size real XNet's tables (sockets, keys, QoS); the virtual table has no such limits, so they are
	// logged for the record and otherwise unused.
	if (params) {
		context_.log.Printf("XNetStartup size %u dgram %u stream %u -> 0", params->cfgSizeOfStruct,
			params->cfgSockMaxDgramSockets, params->cfgSockMaxStreamSockets);
	} else {
		context_.log.Printf("XNetStartup default -> 0");
	}
	return 0;
}

INT Net::Cleanup() {
	context_.log.Printf("XNetCleanup -> 0");
	return 0;
}

DWORD Net::TitleXnAddr(XNADDR& out) {
	std::optional<MemberRecord> self = context_.members.Self();
	DWORD flags = kXnAddrPending;
	// BETA3: pending writes a zeroed XNADDR (as real XNet's XNET_GET_XNADDR_PENDING leaves no address), never the caller's
	// stale bytes.
	out = XNADDR{};
	if (self) {
		out = self->xnaddr;
		flags = kTitleXnAddrFlags;
	}
	std::lock_guard<std::mutex> hold(lock_);
	if (flags != lastTitleFlags_) {
		lastTitleFlags_ = flags;
		context_.log.Printf("XNetGetTitleXnAddr -> 0x%x", flags);
	}
	return flags;
}

INT Net::XnAddrToInAddr(const XNADDR& xnaddr, IN_ADDR& out) {
	std::optional<MemberRecord> m = context_.members.ByXnAddr(xnaddr);
	char quad[kInAddrStringSize];
	FormatInAddr(xnaddr.ina, quad, sizeof quad);
	if (!m) {
		context_.log.Printf("XNetXnAddrToInAddr %s -> %d", quad, WSAEINVAL);
		return WSAEINVAL;
	}
	out = m->ina;
	context_.log.Printf("XNetXnAddrToInAddr %s -> 0", quad);
	return 0;
}

INT Net::InAddrToXnAddr(IN_ADDR ina, XNADDR& out) {
	std::optional<MemberRecord> m = context_.members.ByInAddr(ina);
	char quad[kInAddrStringSize];
	FormatInAddr(ina, quad, sizeof quad);
	if (!m) {
		context_.log.Printf("XNetInAddrToXnAddr %s -> %d", quad, WSAEINVAL);
		return WSAEINVAL;
	}
	out = m->xnaddr;
	context_.log.Printf("XNetInAddrToXnAddr %s -> 0", quad);
	return 0;
}

DWORD Net::ConnectStatus(IN_ADDR ina) {
	DWORD status = kConnectLost;
	switch (context_.members.StateOf(ina)) {
	case MemberState::Up: status = kConnectConnected; break;
	case MemberState::Left: status = kConnectLost; break;
	case MemberState::Unknown: status = DecodeMemberInAddr(ina) ? kConnectPending : kConnectLost; break;
	}
	std::lock_guard<std::mutex> hold(lock_);
	auto [it, added] = lastStatus_.try_emplace(ina.s_addr, status);
	if (added || it->second != status) {
		it->second = status;
		char quad[kInAddrStringSize];
		FormatInAddr(ina, quad, sizeof quad);
		context_.log.Printf("XNetGetConnectStatus %s -> %u", quad, status);
	}
	return status;
}

} // namespace xlive
