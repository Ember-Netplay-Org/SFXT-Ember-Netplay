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
	// BETA3: before the seat, still PENDING (the game's LocalPeer_XLive, C 0x7C5270, asks again each tick and takes the
	// seat's address once there is one), with this machine's identity XNADDR written: the game's session also reads it
	// once at boot and keeps it in its own member record (C 0x7B92A0, result not checked), which the host sends each guest
	// (C 0x7B49E0). Players boot before any room, so that record must still resolve once the room exists (XnAddrToInAddr).
	out = IdentityXnAddr(context_.id.xuid);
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
	// BETA3: an identity XNADDR (one read before the seat) names a member by its XUID.
	if (!m)
		if (const std::optional<uint64_t> xuid = DecodeIdentityXnAddr(xnaddr)) {
			m = context_.members.ByXuid(*xuid);
			if (m) {
				out = m->ina;
				context_.log.Printf("XNetXnAddrToInAddr %s (xuid 0x%016llx) -> 0", quad, static_cast<unsigned long long>(*xuid));
				return 0;
			}
		}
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
