// The XSession, search and QoS ordinals (XLIVE_API §6-§7) with the game's online flow gone (PIVOT_SF4_STYLE.md): an
// Ember room is the lobby and a match is a forced Versus on GGPO, so no game session is ever made. The main menu's
// online item opens the room (Match.cxx), which leaves this code unreachable from the menus; should the game still
// get here, every call fails before it runs, the way a Win32 call that fails before queuing does (the overlapped is
// left untouched), and the game's wrappers, which take only 0 or 997, give the op up (XLIVE_API §6). The I10 lines of
// the calls tests used to wait on keep their form.
#include "Api.hxx"
#include "User.hxx"

namespace xlive::api {
namespace {

constexpr DWORD kNoSession = ERROR_FUNCTION_FAILED;

template <typename... Args>
DWORD NoSession(const char* format, Args... args) {
	if (UserModule* m = CurrentUsers()) m->log().Printf(format, args..., kNoSession);
	return kNoSession;
}

INT NoQos(const char* name) {
	if (UserModule* m = CurrentUsers()) m->log().Printf("%s -> %d (no game sessions)", name, WSAEOPNOTSUPP);
	return WSAEOPNOTSUPP;
}

} // namespace

DWORD XSessionCreate(DWORD dwFlags, DWORD /*dwUserIndex*/, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots,
	ULONGLONG* /*pqwSessionNonce*/, XSESSION_INFO* /*pSessionInfo*/, PXOVERLAPPED /*pXOverlapped*/, HANDLE* ph) {
	if (ph) *ph = INVALID_HANDLE_VALUE;
	return NoSession("XSessionCreate flags 0x%08x public %u private %u host %d -> %u", dwFlags, dwMaxPublicSlots,
		dwMaxPrivateSlots, (dwFlags & kSessionHost) ? 1 : 0);
}

DWORD XSessionJoinLocal(HANDLE, DWORD dwUserCount, const DWORD*, const BOOL*, PXOVERLAPPED) {
	return NoSession("XSessionJoinLocal count %u -> %u", dwUserCount);
}

DWORD XSessionJoinRemote(HANDLE, DWORD dwXuidCount, const XUID*, const BOOL*, PXOVERLAPPED) {
	return NoSession("XSessionJoinRemote count %u -> %u", dwXuidCount);
}

DWORD XSessionLeaveRemote(HANDLE, DWORD dwXuidCount, const XUID*, PXOVERLAPPED) {
	return NoSession("XSessionLeaveRemote count %u -> %u", dwXuidCount);
}

DWORD XSessionLeaveLocal(HANDLE, DWORD dwUserCount, const DWORD*, PXOVERLAPPED) {
	return NoSession("XSessionLeaveLocal count %u -> %u", dwUserCount);
}

DWORD XSessionModify(HANDLE, DWORD dwFlags, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots, PXOVERLAPPED) {
	return NoSession("XSessionModify flags 0x%08x public %u private %u -> %u", dwFlags, dwMaxPublicSlots, dwMaxPrivateSlots);
}

DWORD XSessionStart(HANDLE, DWORD /*dwFlags*/, PXOVERLAPPED) { return NoSession("XSessionStart -> %u"); }

DWORD XSessionEnd(HANDLE, PXOVERLAPPED) { return NoSession("XSessionEnd -> %u"); }

DWORD XSessionDelete(HANDLE, PXOVERLAPPED) { return NoSession("XSessionDelete -> %u"); }

DWORD XSessionWriteStats(HANDLE, XUID xuid, DWORD dwNumViews, const XSESSION_VIEW_PROPERTIES*, PXOVERLAPPED) {
	return NoSession("XSessionWriteStats xuid 0x%016llx views %u -> %u", xuid, dwNumViews);
}

DWORD XSessionMigrateHost(HANDLE, DWORD dwUserIndex, XSESSION_INFO*, PXOVERLAPPED) {
	return NoSession("XSessionMigrateHost user %u -> %u", dwUserIndex);
}

DWORD XSessionArbitrationRegister(HANDLE, DWORD, ULONGLONG, DWORD*, XSESSION_REGISTRATION_RESULTS*, PXOVERLAPPED) {
	return NoSession("XSessionArbitrationRegister -> %u");
}

DWORD XSessionSearchEx(DWORD dwProcedureIndex, DWORD /*dwUserIndex*/, DWORD dwNumResults, DWORD /*dwNumUsers*/,
	WORD /*wNumProperties*/, WORD /*wNumContexts*/, XUSER_PROPERTY*, XUSER_CONTEXT*, DWORD*,
	XSESSION_SEARCHRESULT_HEADER*, PXOVERLAPPED) {
	return NoSession("XSessionSearchEx proc %u results %u -> %u", dwProcedureIndex, dwNumResults);
}

DWORD XSessionSearchByID(XNKID, DWORD, DWORD*, XSESSION_SEARCHRESULT_HEADER*, PXOVERLAPPED) {
	return NoSession("XSessionSearchByID -> %u");
}

INT XNetQosListen(const XNKID*, const BYTE*, UINT, DWORD, DWORD) { return NoQos("XNetQosListen"); }

INT XNetQosLookup(UINT, const XNADDR*[], const XNKID*[], const XNKEY*[], UINT, const IN_ADDR[], const DWORD[], UINT,
	DWORD, DWORD, WSAEVENT, XNQOS** ppxnqos) {
	if (ppxnqos) *ppxnqos = nullptr;
	return NoQos("XNetQosLookup");
}

// Nothing here allocates an XNQOS, so there is nothing to free.
INT XNetQosRelease(XNQOS*) { return 0; }

// No LIVE service either: when this fails, OnlineStateNotifier_XLive (its only caller, C:0x7A82C0) arms no check, so
// it never raises ID_DLG_NET_0303 (XLIVE_API §7, FLOW 2026-11-08).
INT XNetQosServiceLookup(DWORD, WSAEVENT, XNQOS** ppxnqos) {
	if (ppxnqos) *ppxnqos = nullptr;
	return NoQos("XNetQosServiceLookup");
}

} // namespace xlive::api
