// The network ordinals and the LIVE services, answered as a title sees them with no network and no LIVE (XLIVE_API §6-§8).
// SFxT Ember plays matches as offline Versus battles under GGPO; rooms and transport belong to the Ember library, so the
// game's own online mode has nothing to run on. Every ordinal it could use to reach one is answered here and nowhere else:
//
//   boot      XNetStartup, XNetCleanup, XWSAStartup, XWSACleanup, XNetGetTitleXnAddr, XNetGetEthernetLinkStatus succeed,
//             because the game's boot does not go on if they fail (and XNetGetTitleXnAddr must not say "pending"): a
//             machine with a network card and no peers.
//   XNet      no peer is known (WSAEINVAL), no connection exists (LOST, which ends a connect at once), QoS and the
//             socket table are down (WSAENETDOWN).
//   LIVE      sessions, search, invites and gamertags fail as ERROR_NOT_LOGGED_ON, in the XOVERLAPPED when there is one
//             (the call then returns 997 and the game reads the failure from the struct), else as the result.
//
// None of them waits on anything. The first call of each is logged.
#include "Api.hxx"
#include "Offline.hxx"
#include "Overlapped.hxx"

#include <cstring>

namespace xlive::api {
namespace {

// A LIVE service while not signed in to LIVE.
DWORD NotLoggedOn(int ordinal, const char* name, PXOVERLAPPED ov = nullptr) {
	offline::LogFirst(ordinal, "%s -> %u (not signed in to LIVE)", name, kErrorNotLoggedOn);
	return CompleteOverlapped(ov, kErrorNotLoggedOn);
}

// The network subsystem is down: Winsock's own word for it, 10050, the code every XSocket* call leaves behind.
INT NetworkDown(int ordinal, const char* name) {
	offline::LogFirst(ordinal, "%s -> %d (network down)", name, WSAENETDOWN);
	return WSAENETDOWN;
}

// A socket call on a table that has none: the failure and, through XSocketWSAGetLastError, why.
INT SocketFailed(int ordinal, const char* name) {
	NetworkDown(ordinal, name);
	return SOCKET_ERROR;
}

} // namespace

// --- boot: these succeed ---

// Anything but 0 aborts the game's boot (C 0xBDE9C0).
INT XNetStartup(const XNetStartupParams*) {
	offline::LogFirst(51, "XNetStartup -> 0");
	return 0;
}

INT XNetCleanup() { return 0; }

// The game polls this every tick until it is not PENDING (0) and keeps the answer in its own member record without
// reading it (C 0x7B92A0); the stub's loopback address with the flags every boot with a signed-in user has had.
DWORD XNetGetTitleXnAddr(XNADDR* pxna) {
	if (pxna) {
		*pxna = XNADDR{};
		pxna->ina.S_un.S_addr = pxna->inaOnline.S_un.S_addr = 0x0100007F;   // 127.0.0.1
	}
	offline::LogFirst(73, "XNetGetTitleXnAddr -> 0x%x (loopback)", kTitleXnAddrFlags);
	return kTitleXnAddrFlags;
}

DWORD XNetGetEthernetLinkStatus() { return kEthernetLinkStatus; }

INT XWSAStartup(WORD wVersionRequested, LPWSADATA lpWSAData) {
	if (lpWSAData) {
		std::memset(lpWSAData, 0, sizeof *lpWSAData);
		lpWSAData->wVersion = lpWSAData->wHighVersion = MAKEWORD(2, 2);
	}
	offline::LogFirst(1, "XWSAStartup 0x%x -> 0", wVersionRequested);
	return 0;
}

INT XWSACleanup() { return 0; }

// --- XNet addresses and QoS ---

INT XNetXnAddrToInAddr(const XNADDR*, const XNKID*, IN_ADDR* pina) {
	if (pina) pina->S_un.S_addr = 0;
	return WSAEINVAL;
}

INT XNetInAddrToXnAddr(const IN_ADDR, XNADDR* pxna, XNKID* pxnkid) {
	if (pxna) *pxna = XNADDR{};
	if (pxnkid) *pxnkid = XNKID{};
	return WSAEINVAL;
}

INT XNetUnregisterInAddr(const IN_ADDR) { return 0; }

INT XNetConnect(const IN_ADDR) { return 0; }

DWORD XNetGetConnectStatus(const IN_ADDR) { return kConnectLost; }

INT XNetQosListen(const XNKID*, const BYTE*, UINT, DWORD, DWORD) { return NetworkDown(69, "XNetQosListen"); }

INT XNetQosLookup(UINT, const XNADDR*[], const XNKID*[], const XNKEY*[], UINT, const IN_ADDR[], const DWORD[], UINT, DWORD,
	DWORD, WSAEVENT, XNQOS** ppxnqos) {
	if (ppxnqos) *ppxnqos = nullptr;
	return NetworkDown(70, "XNetQosLookup");
}

INT XNetQosServiceLookup(DWORD, WSAEVENT, XNQOS** ppxnqos) {
	if (ppxnqos) *ppxnqos = nullptr;
	return NetworkDown(71, "XNetQosServiceLookup");
}

// Nothing was handed out, so there is nothing to give back.
INT XNetQosRelease(XNQOS*) { return 0; }

// --- XSockets ---

SOCKET XSocketCreate(INT, INT, INT) {
	NetworkDown(3, "XSocketCreate");
	return INVALID_SOCKET;
}

INT XSocketClose(SOCKET) { return SocketFailed(4, "XSocketClose"); }
INT XSocketIOCTLSocket(SOCKET, LONG, ULONG*) { return SocketFailed(6, "XSocketIOCTLSocket"); }
INT XSocketSetSockOpt(SOCKET, INT, INT, const char*, INT) { return SocketFailed(7, "XSocketSetSockOpt"); }
INT XSocketGetSockOpt(SOCKET, INT, INT, char*, INT*) { return SocketFailed(8, "XSocketGetSockOpt"); }
INT XSocketGetPeerName(SOCKET, sockaddr*, INT*) { return SocketFailed(10, "XSocketGetPeerName"); }
INT XSocketBind(SOCKET, const sockaddr*, INT) { return SocketFailed(11, "XSocketBind"); }
INT XSocketConnect(SOCKET, const sockaddr*, INT) { return SocketFailed(12, "XSocketConnect"); }
INT XSocketListen(SOCKET, INT) { return SocketFailed(13, "XSocketListen"); }

SOCKET XSocketAccept(SOCKET, sockaddr*, INT*) {
	NetworkDown(14, "XSocketAccept");
	return INVALID_SOCKET;
}

INT XSocketSelect(INT, fd_set*, fd_set*, fd_set*, const timeval*) { return SocketFailed(15, "XSocketSelect"); }
INT XSocketRecv(SOCKET, char*, INT, INT) { return SocketFailed(18, "XSocketRecv"); }
INT XSocketRecvFrom(SOCKET, char*, INT, INT, sockaddr*, INT*) { return SocketFailed(20, "XSocketRecvFrom"); }
INT XSocketSend(SOCKET, const char*, INT, INT) { return SocketFailed(22, "XSocketSend"); }
INT XSocketSendTo(SOCKET, const char*, INT, INT, const sockaddr*, INT) { return SocketFailed(24, "XSocketSendTo"); }

INT XSocketWSAGetLastError() { return WSAENETDOWN; }

// --- LIVE: sessions, search, invites, gamertags ---

DWORD XSessionCreate(DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, PXOVERLAPPED pXOverlapped, HANDLE* ph) {
	if (ph) *ph = INVALID_HANDLE_VALUE;   // the game closes what it is handed: XCloseHandle(-1) is refused quietly
	return NotLoggedOn(5300, "XSessionCreate", pXOverlapped);
}

DWORD XSessionJoinLocal(HANDLE, DWORD, const DWORD*, const BOOL*, PXOVERLAPPED ov) { return NotLoggedOn(5327, "XSessionJoinLocal", ov); }
DWORD XSessionJoinRemote(HANDLE, DWORD, const XUID*, const BOOL*, PXOVERLAPPED ov) { return NotLoggedOn(5326, "XSessionJoinRemote", ov); }
DWORD XSessionLeaveRemote(HANDLE, DWORD, const XUID*, PXOVERLAPPED ov) { return NotLoggedOn(5336, "XSessionLeaveRemote", ov); }
DWORD XSessionLeaveLocal(HANDLE, DWORD, const DWORD*, PXOVERLAPPED ov) { return NotLoggedOn(5325, "XSessionLeaveLocal", ov); }
DWORD XSessionModify(HANDLE, DWORD, DWORD, DWORD, PXOVERLAPPED ov) { return NotLoggedOn(5322, "XSessionModify", ov); }
DWORD XSessionStart(HANDLE, DWORD, PXOVERLAPPED ov) { return NotLoggedOn(5318, "XSessionStart", ov); }
DWORD XSessionEnd(HANDLE, PXOVERLAPPED ov) { return NotLoggedOn(5332, "XSessionEnd", ov); }
DWORD XSessionDelete(HANDLE, PXOVERLAPPED ov) { return NotLoggedOn(5330, "XSessionDelete", ov); }
DWORD XSessionWriteStats(HANDLE, XUID, DWORD, const XSESSION_VIEW_PROPERTIES*, PXOVERLAPPED ov) { return NotLoggedOn(5317, "XSessionWriteStats", ov); }
DWORD XSessionMigrateHost(HANDLE, DWORD, XSESSION_INFO*, PXOVERLAPPED ov) { return NotLoggedOn(5323, "XSessionMigrateHost", ov); }

DWORD XSessionArbitrationRegister(HANDLE, DWORD, ULONGLONG, DWORD* pcbResultsBuffer, XSESSION_REGISTRATION_RESULTS*,
	PXOVERLAPPED ov) {
	if (pcbResultsBuffer) *pcbResultsBuffer = 0;
	return NotLoggedOn(5333, "XSessionArbitrationRegister", ov);
}

// A search that fails has no results, and says so: the size the game reads back is 0.
DWORD XSessionSearchEx(DWORD, DWORD, DWORD, DWORD, WORD, WORD, XUSER_PROPERTY*, XUSER_CONTEXT*, DWORD* pcbResultsBuffer,
	XSESSION_SEARCHRESULT_HEADER*, PXOVERLAPPED ov) {
	if (pcbResultsBuffer) *pcbResultsBuffer = 0;
	return NotLoggedOn(5319, "XSessionSearchEx", ov);
}

DWORD XSessionSearchByID(XNKID, DWORD, DWORD* pcbResultsBuffer, XSESSION_SEARCHRESULT_HEADER*, PXOVERLAPPED ov) {
	if (pcbResultsBuffer) *pcbResultsBuffer = 0;
	return NotLoggedOn(5320, "XSessionSearchByID", ov);
}

// The compat stub's answer: no invite was accepted (C 0x5D0CA0 needs a 0 to read one).
DWORD XInviteGetAcceptedInfo(DWORD, XINVITE_INFO*) {
	offline::LogFirst(5315, "XInviteGetAcceptedInfo -> %u (no invite)", ERROR_INVALID_FUNCTION);
	return ERROR_INVALID_FUNCTION;
}

// The game's gamertag cache (replay names in the Battle Log and My Collection): no names to give. Ember's export pops
// all 7 arguments, unlike the compat one.
DWORD XUserFindUsers(XUID, DWORD, const FIND_USER_INFO*, DWORD, FIND_USERS_RESPONSE*, PXOVERLAPPED ov) {
	return NotLoggedOn(5377, "XUserFindUsers", ov);
}

} // namespace xlive::api
