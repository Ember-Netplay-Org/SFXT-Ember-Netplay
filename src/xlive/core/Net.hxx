// XNet's address calls (XLIVE_API §7): the title's own address, from Members (I1: byte for byte what the bridge sent).
// The game's bring-up asks for it; the peer calls (XNetXnAddrToInAddr, XNetConnect, ...) were the game's online flow's,
// which is gone (PIVOT_SF4_STYLE.md), and answer that no peer is known (ApiNet.cxx).
#pragma once

#include "XliveTypes.hxx"

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace xlive {

struct Context;

// XNetGetTitleXnAddr once seated: ETHERNET | STATIC | GATEWAY | DNS (BUILD_PLAN XC2). The game only tests nonzero
// (C:0x7C5270, local peer state 0); 0 is PENDING and makes it ask again next tick.
constexpr DWORD kTitleXnAddrFlags = kXnAddrEthernet | kXnAddrStatic | kXnAddrGateway | kXnAddrDns;
static_assert(kTitleXnAddrFlags == 0x66, "BUILD_PLAN XC2: 0x66 after SEAT");
// XNetGetEthernetLinkStatus: active, 100 Mbps, full duplex. Only nonzero is tested (XLIVE_API §7).
constexpr DWORD kEthernetLinkStatus = kEthernetActive | kEthernet100Mbps | kEthernetFullDuplex;
static_assert(kEthernetLinkStatus == 0x0B, "XLIVE_API §7: 0x0B");
// "255.255.255.255" and its NUL.
constexpr size_t kInAddrStringSize = 16;

// The dotted quad of ina into buf (NUL-terminated). False, with buf empty when cch allows, if it does not fit. The game
// calls 62 many times a frame for peer names and logs, so this formats by hand: no allocation, no locale.
bool FormatInAddr(IN_ADDR ina, char* buf, size_t cch);

// One Context's XNet answers. Self is Members' (thread-safe); this class adds the log line, written on a change of
// answer only: the game polls 73 every tick until it is seated, and a line per poll would bury the other calls.
class Net {
public:
	explicit Net(Context& context) : context_(context) {}

	INT Startup(const XNetStartupParams* params);
	INT Cleanup();
	// kXnAddrPending until SEAT, then kTitleXnAddrFlags with this member's I1 XNADDR.
	DWORD TitleXnAddr(XNADDR& out);

private:
	Context& context_;
	std::mutex lock_;
	DWORD lastTitleFlags_ = ~DWORD{0};    // nothing logged yet
};

} // namespace xlive
