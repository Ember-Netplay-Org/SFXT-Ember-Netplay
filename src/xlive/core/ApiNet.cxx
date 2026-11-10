// The XNet address ordinals (51, 52, 73, 57, 60, 62, 63, 65, 66, 75; XLIVE_API §7) on the thread's Context. The
// answers are Net's (Net.hxx); this layer checks the game's pointers and finds the context.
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
	if (!pxna) return kXnAddrPending;
	if (!net) {
		*pxna = XNADDR{};   // pending, before XD made the context: no identity yet
		return kXnAddrPending;
	}
	return net->TitleXnAddr(*pxna);
}

INT XNetXnAddrToInAddr(const XNADDR* pxna, const XNKID* /*pxnkid*/, IN_ADDR* pina) {
	// Any XNKID of the room is accepted (TRANSPORT §7.2): the address alone names the member.
	Net* net = CurrentNet();
	if (!pxna || !pina || !net) return WSAEINVAL;
	return net->XnAddrToInAddr(*pxna, *pina);
}

INT XNetInAddrToXnAddr(const IN_ADDR ina, XNADDR* pxna, XNKID* pxnkid) {
	Net* net = CurrentNet();
	if (!pxna || !net) return WSAEINVAL;
	// The game passes no XNKID (C:0x7C6200). Real XNet would name the security association's key; Ember has none, so
	// a caller that asks gets zeros rather than whatever its buffer held.
	if (pxnkid) *pxnkid = XNKID{};
	return net->InAddrToXnAddr(ina, *pxna);
}

INT XNetInAddrToString(const IN_ADDR ina, char* pchBuf, INT cchBuf) {
	if (!pchBuf || cchBuf <= 0) return WSAEFAULT;
	return FormatInAddr(ina, pchBuf, static_cast<size_t>(cchBuf)) ? 0 : WSAEMSGSIZE;
}

INT XNetUnregisterInAddr(const IN_ADDR ina) {
	// Real XNet drops its security association here. Ember's mapping is the room's and stays while the member does.
	LogCall("XNetUnregisterInAddr", ina, 0);
	return 0;
}

INT XNetConnect(const IN_ADDR ina) {
	// The bridge already links every member, so there is nothing to start: XNetGetConnectStatus reports the member.
	LogCall("XNetConnect", ina, 0);
	return 0;
}

DWORD XNetGetConnectStatus(const IN_ADDR ina) {
	Net* net = CurrentNet();
	return net ? net->ConnectStatus(ina) : kConnectPending;
}

DWORD XNetGetEthernetLinkStatus() { return kEthernetLinkStatus; }

} // namespace xlive::api
