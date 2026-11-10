// XNet's address calls (XLIVE_API §7, TRANSPORT §7.2): what this xlive answers about its own address and the room's.
// Every answer comes from Members: the XNADDR XNetGetTitleXnAddr returns here (this machine's identity XNADDR, BETA4) is
// byte for byte the one every other member's XNetInAddrToXnAddr returns for us, and their XNetXnAddrToInAddr maps it to
// the IN_ADDR the bridge gave our seat (I1), the one their recvfrom and getpeername report. The game matches peers by
// both (TRANSPORT §3.4), so a machine has one XNADDR and one IN_ADDR per seat generation.
//
// QoS (69-72) is XC1's (Qos.cxx); these are the address and link-status calls only.
#pragma once

#include "XliveTypes.hxx"

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>

namespace xlive {

struct Context;

// XNetGetTitleXnAddr from boot (BETA4): ETHERNET | STATIC | GATEWAY | DNS (BUILD_PLAN XC2). The game only tests
// nonzero (C:0x7C5270, local peer state 0); 0 is PENDING and makes it ask again next tick.
constexpr DWORD kTitleXnAddrFlags = kXnAddrEthernet | kXnAddrStatic | kXnAddrGateway | kXnAddrDns;
static_assert(kTitleXnAddrFlags == 0x66, "BUILD_PLAN XC2: 0x66");
// XNetGetEthernetLinkStatus: active, 100 Mbps, full duplex. Only nonzero is tested (XLIVE_API §7).
constexpr DWORD kEthernetLinkStatus = kEthernetActive | kEthernet100Mbps | kEthernetFullDuplex;
static_assert(kEthernetLinkStatus == 0x0B, "XLIVE_API §7: 0x0B");
// "255.255.255.255" and its NUL.
constexpr size_t kInAddrStringSize = 16;

// The dotted quad of ina into buf (NUL-terminated). False, with buf empty when cch allows, if it does not fit. The game
// calls 62 many times a frame for peer names and logs, so this formats by hand: no allocation, no locale.
bool FormatInAddr(IN_ADDR ina, char* buf, size_t cch);

// One Context's XNet answers. Lookups are Members' (thread-safe); this class adds the log lines, which are written on
// a change of answer only: the game polls 73 every tick until it is seated and 66 every tick while it connects, and a
// line per poll would bury the calls the e2e verdict waits on.
class Net {
public:
	explicit Net(Context& context) : context_(context) {}

	INT Startup(const XNetStartupParams* params);
	INT Cleanup();
	// kTitleXnAddrFlags with this machine's identity XNADDR, before and after the seat (BETA4); PENDING without an XUID.
	DWORD TitleXnAddr(XNADDR& out);
	// 0 and the member's IN_ADDR, or WSAEINVAL for an XNADDR this room never had. A member that left still maps: its
	// connect status then says LOST, which ends the game's connect at once instead of after its 30 s timeout.
	INT XnAddrToInAddr(const XNADDR& xnaddr, IN_ADDR& out);
	INT InAddrToXnAddr(IN_ADDR ina, XNADDR& out);
	// CONNECTED while the member is up (self included), LOST once it left, PENDING for an address of the room's form
	// no member holds yet (its MEMBER may still be on the way), LOST for anything else (never a room address).
	DWORD ConnectStatus(IN_ADDR ina);

private:
	Context& context_;
	std::mutex lock_;
	DWORD lastTitleFlags_ = ~DWORD{0};    // nothing logged yet
	std::map<ULONG, DWORD> lastStatus_;   // by IN_ADDR: at most 6 x 255 entries over a room's life
};

} // namespace xlive
