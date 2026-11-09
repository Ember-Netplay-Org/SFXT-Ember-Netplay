// The XNet address ordinals (51, 52, 73, 57, 60, 62, 63, 65, 66, 75; XLIVE_API §7) on the thread's Context. The
// title's own calls are Net's (Net.hxx). The peer calls belonged to the game's online flow, which is gone
// (PIVOT_SF4_STYLE.md): no peer address maps, a connect fails and its status is LOST, so a caller gives up at once.
#include "Api.hxx"
#include "Context.hxx"
#include "Net.hxx"
#include "Sockets.hxx"

namespace xlive::api {
namespace {

Net* CurrentNet() {
	Context* context = Context::Current();
	return context && context->sockets ? &context->sockets->net : nullptr;
}

void LogCall(const char* name, IN_ADDR ina, INT result) {
	Context* context = Context::Current();
	if (!context) return;
	char quad[kInAddrStringSize];
	FormatInAddr(ina, quad, sizeof quad);
	context->log.Printf("%s %s -> %d", name, quad, result);
}

} // namespace

INT XNetStartup(const XNetStartupParams* pxnsp) {
	// Anything but 0 aborts the game's boot (C:0xBDE9C0), so this succeeds even before XD has made the context.
	Net* net = CurrentNet();
	return net ? net->Startup(pxnsp) : 0;
}

INT XNetCleanup() {
	Net* net = CurrentNet();
	return net ? net->Cleanup() : 0;
}

DWORD XNetGetTitleXnAddr(XNADDR* pxna) {
	Net* net = CurrentNet();
	if (!pxna || !net) return kXnAddrPending;
	return net->TitleXnAddr(*pxna);
}

INT XNetXnAddrToInAddr(const XNADDR* pxna, const XNKID* /*pxnkid*/, IN_ADDR* /*pina*/) {
	if (pxna) LogCall("XNetXnAddrToInAddr", pxna->ina, WSAEINVAL);
	return WSAEINVAL;
}

INT XNetInAddrToXnAddr(const IN_ADDR ina, XNADDR* /*pxna*/, XNKID* pxnkid) {
	if (pxnkid) *pxnkid = XNKID{};
	LogCall("XNetInAddrToXnAddr", ina, WSAEINVAL);
	return WSAEINVAL;
}

INT XNetInAddrToString(const IN_ADDR ina, char* pchBuf, INT cchBuf) {
	if (!pchBuf || cchBuf <= 0) return WSAEFAULT;
	return FormatInAddr(ina, pchBuf, static_cast<size_t>(cchBuf)) ? 0 : WSAEMSGSIZE;
}

INT XNetUnregisterInAddr(const IN_ADDR ina) {
	LogCall("XNetUnregisterInAddr", ina, 0);
	return 0;
}

INT XNetConnect(const IN_ADDR ina) {
	// Nonzero makes the game unregister and fail the connect (XLIVE_API §7).
	LogCall("XNetConnect", ina, WSAEINVAL);
	return WSAEINVAL;
}

DWORD XNetGetConnectStatus(const IN_ADDR /*ina*/) { return kConnectLost; }

DWORD XNetGetEthernetLinkStatus() { return kEthernetLinkStatus; }

} // namespace xlive::api
