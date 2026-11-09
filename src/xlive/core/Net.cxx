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

} // namespace xlive
