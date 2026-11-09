// Every ordinal Ember's xlive.dll answers itself (XLIVE_API §10 classes I and S, plus ordinal 8, D22), with the exact
// Win32 parameter list, in the default calling convention. XC1 and XC2 implement them on Context::Current(); XD wraps
// each in a __stdcall thunk whose parameter bytes are checked against the ordinal table (Ordinals.inc). The F
// ordinals (40 since AUDIO) are .def forwarders to sfxt_xlive_compat.dll and never reach this code (D23).
//
// Frozen (BUILD_PLAN §5): a change here needs a plan update. The owner of each group is named on it.
#pragma once

#include "XliveTypes.hxx"

namespace xlive::api {

// --- XC1: user and sign-in (XLIVE_API §4) ---
DWORD XUserGetSigninState(DWORD dwUserIndex);                                                         // 5262
DWORD XUserGetSigninInfo(DWORD dwUserIndex, DWORD dwFlags, XUSER_SIGNIN_INFO* pSigninInfo);           // 5267
DWORD XUserGetXUID(DWORD dwUserIndex, XUID* pxuid);                                                   // 5261
DWORD XUserGetName(DWORD dwUserIndex, LPSTR szUserName, DWORD cchUserName);                           // 5263
DWORD XUserCheckPrivilege(DWORD dwUserIndex, DWORD privilegeType, BOOL* pfResult);                    // 5265
DWORD XUserSetContext(DWORD dwUserIndex, DWORD dwContextId, DWORD dwContextValue);                    // 5277
DWORD XUserSetProperty(DWORD dwUserIndex, DWORD dwPropertyId, DWORD cbValue, const void* pvValue);    // 5276
DWORD XUserFindUsers(XUID xuidIssuer, DWORD dwNumFindUsers, const FIND_USER_INFO* pFindUsers, DWORD cbResults,
	FIND_USERS_RESPONSE* pResults, PXOVERLAPPED pXOverlapped);                                         // 5377 S
DWORD XUserEstimateRankForRating(DWORD dwNumRatingLookups, const XUSER_RANK_REQUEST* pRatingLookups, DWORD cbResults,
	XUSER_ESTIMATE_RANK_RESULTS* pResults, PXOVERLAPPED pXOverlapped);                                 // 5346 S
DWORD XInviteGetAcceptedInfo(DWORD dwUserIndex, XINVITE_INFO* pInfo);                                 // 5315 S

// --- XC1: notifications and handles (§5) ---
HANDLE XNotifyCreateListener(ULONGLONG qwAreas);                                                      // 5270
BOOL XNotifyGetNext(HANDLE hNotification, DWORD dwMsgFilter, DWORD* pdwId, ULONG_PTR* pParam);        // 651
BOOL XCloseHandle(HANDLE hObject);                                                                    // 5251 routed
DWORD XEnumerate(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned,
	PXOVERLAPPED pXOverlapped);                                                                        // 5256 routed

// --- XC1: overlapped results (§3) ---
HRESULT XGetOverlappedExtendedError(PXOVERLAPPED pOverlapped);                                        // 1082
DWORD XGetOverlappedResult(PXOVERLAPPED pOverlapped, DWORD* pdwResult, BOOL bWait);                   // 1083
DWORD XCancelOverlapped(PXOVERLAPPED pOverlapped);                                                    // 5254

// --- XC1: sessions and search (§6): no session, the game's online flow is gone (ApiSession.cxx) ---
DWORD XSessionCreate(DWORD dwFlags, DWORD dwUserIndex, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots,
	ULONGLONG* pqwSessionNonce, XSESSION_INFO* pSessionInfo, PXOVERLAPPED pXOverlapped, HANDLE* ph);  // 5300
DWORD XSessionJoinLocal(HANDLE hSession, DWORD dwUserCount, const DWORD* pdwUserIndexes, const BOOL* pfPrivateSlots,
	PXOVERLAPPED pXOverlapped);                                                                        // 5327
DWORD XSessionJoinRemote(HANDLE hSession, DWORD dwXuidCount, const XUID* pXuids, const BOOL* pfPrivateSlots,
	PXOVERLAPPED pXOverlapped);                                                                        // 5326
DWORD XSessionLeaveRemote(HANDLE hSession, DWORD dwXuidCount, const XUID* pXuids, PXOVERLAPPED pXOverlapped);   // 5336
DWORD XSessionLeaveLocal(HANDLE hSession, DWORD dwUserCount, const DWORD* pdwUserIndexes,
	PXOVERLAPPED pXOverlapped);                                                                        // 5325
DWORD XSessionModify(HANDLE hSession, DWORD dwFlags, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots,
	PXOVERLAPPED pXOverlapped);                                                                        // 5322
DWORD XSessionStart(HANDLE hSession, DWORD dwFlags, PXOVERLAPPED pXOverlapped);                       // 5318
DWORD XSessionEnd(HANDLE hSession, PXOVERLAPPED pXOverlapped);                                        // 5332
DWORD XSessionDelete(HANDLE hSession, PXOVERLAPPED pXOverlapped);                                     // 5330
DWORD XSessionWriteStats(HANDLE hSession, XUID xuid, DWORD dwNumViews, const XSESSION_VIEW_PROPERTIES* pViews,
	PXOVERLAPPED pXOverlapped);                                                                        // 5317 S
DWORD XSessionSearchEx(DWORD dwProcedureIndex, DWORD dwUserIndex, DWORD dwNumResults, DWORD dwNumUsers,
	WORD wNumProperties, WORD wNumContexts, XUSER_PROPERTY* pSearchProperties, XUSER_CONTEXT* pSearchContexts,
	DWORD* pcbResultsBuffer, XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped);   // 5319
DWORD XSessionSearchByID(XNKID sessionID, DWORD dwUserIndex, DWORD* pcbResultsBuffer,
	XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped);                          // 5320
DWORD XSessionMigrateHost(HANDLE hSession, DWORD dwUserIndex, XSESSION_INFO* pSessionInfo,
	PXOVERLAPPED pXOverlapped);                                                                        // 5323
DWORD XSessionArbitrationRegister(HANDLE hSession, DWORD dwFlags, ULONGLONG qwSessionNonce, DWORD* pcbResultsBuffer,
	XSESSION_REGISTRATION_RESULTS* pRegistrationResults, PXOVERLAPPED pXOverlapped);                   // 5333 S

// --- XC1: QoS (§7): no session to measure (ApiSession.cxx) ---
INT XNetQosListen(const XNKID* pxnkid, const BYTE* pb, UINT cb, DWORD dwBitsPerSec, DWORD dwFlags);   // 69
INT XNetQosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], UINT cina,
	const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes, DWORD dwBitsPerSec, DWORD dwFlags, WSAEVENT hEvent,
	XNQOS** ppxnqos);                                                                                  // 70
INT XNetQosRelease(XNQOS* pxnqos);                                                                    // 72
INT XNetQosServiceLookup(DWORD dwFlags, WSAEVENT hEvent, XNQOS** ppxnqos);                            // 71 S

// --- XC1: storage, UI and online start/stop (§10) ---
DWORD XStorageBuildServerPathByXuid(XUID xuidUser, XSTORAGE_FACILITY StorageFacility,
	const void* pvStorageFacilityInfo, DWORD dwStorageFacilityInfoSize, LPCWSTR pwszItemName, WCHAR* pwszServerPath,
	DWORD* pdwServerPathLength);                                                                       // 5309 S
DWORD XStorageDownloadToMemory(DWORD dwUserIndex, LPCWSTR wszServerPath, DWORD dwBufferSize, const BYTE* pbBuffer,
	DWORD cbResults, XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS* pResults, PXOVERLAPPED pXOverlapped);        // 5345 S
DWORD XStorageUploadFromMemory(DWORD dwUserIndex, LPCWSTR wszServerPath, DWORD dwBufferSize, const BYTE* pbBuffer,
	PXOVERLAPPED pXOverlapped);                                                                        // 5305 S
DWORD XShowMessageBoxUI(DWORD dwUserIndex, LPCWSTR wszTitle, LPCWSTR wszText, DWORD cButtons, LPCWSTR* pwszButtons,
	DWORD dwFocusButton, DWORD dwFlags, MESSAGEBOX_RESULT* pResult, PXOVERLAPPED pXOverlapped);        // 5266 S
DWORD XOnlineStartup();                                                                               // 5310
DWORD XOnlineCleanup();                                                                               // 5311

// --- XC2: XNet addresses (§7): the title's own; no peer maps (ApiNet.cxx) ---
INT XNetStartup(const XNetStartupParams* pxnsp);                                                      // 51
INT XNetCleanup();                                                                                    // 52
DWORD XNetGetTitleXnAddr(XNADDR* pxna);                                                               // 73
INT XNetXnAddrToInAddr(const XNADDR* pxna, const XNKID* pxnkid, IN_ADDR* pina);                       // 57
INT XNetInAddrToXnAddr(const IN_ADDR ina, XNADDR* pxna, XNKID* pxnkid);                               // 60
INT XNetInAddrToString(const IN_ADDR ina, char* pchBuf, INT cchBuf);                                  // 62
INT XNetUnregisterInAddr(const IN_ADDR ina);                                                          // 63
INT XNetConnect(const IN_ADDR ina);                                                                   // 65
DWORD XNetGetConnectStatus(const IN_ADDR ina);                                                        // 66
DWORD XNetGetEthernetLinkStatus();                                                                    // 75 S

// --- XC2: XSockets (§8): the title's sockets, which reach no one (Sockets.hxx) ---
INT XWSAStartup(WORD wVersionRequested, LPWSADATA lpWSAData);                                         // 1
INT XWSACleanup();                                                                                    // 2
SOCKET XSocketCreate(INT af, INT type, INT protocol);                                                 // 3
INT XSocketClose(SOCKET s);                                                                           // 4
INT XSocketIOCTLSocket(SOCKET s, LONG cmd, ULONG* argp);                                              // 6
INT XSocketSetSockOpt(SOCKET s, INT level, INT optname, const char* optval, INT optlen);              // 7
INT XSocketGetSockOpt(SOCKET s, INT level, INT optname, char* optval, INT* optlen);                   // 8 (D22)
INT XSocketGetPeerName(SOCKET s, sockaddr* name, INT* namelen);                                       // 10
INT XSocketBind(SOCKET s, const sockaddr* name, INT namelen);                                         // 11
INT XSocketConnect(SOCKET s, const sockaddr* name, INT namelen);                                      // 12
INT XSocketListen(SOCKET s, INT backlog);                                                             // 13
SOCKET XSocketAccept(SOCKET s, sockaddr* addr, INT* addrlen);                                         // 14
INT XSocketSelect(INT nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds, const timeval* timeout);   // 15
INT XSocketRecv(SOCKET s, char* buf, INT len, INT flags);                                             // 18
INT XSocketRecvFrom(SOCKET s, char* buf, INT len, INT flags, sockaddr* from, INT* fromlen);           // 20
INT XSocketSend(SOCKET s, const char* buf, INT len, INT flags);                                       // 22
INT XSocketSendTo(SOCKET s, const char* buf, INT len, INT flags, const sockaddr* to, INT tolen);      // 24
INT XSocketWSAGetLastError();                                                                         // 27
INT XWSAFDIsSet(SOCKET fd, fd_set* set);                                                              // 34

// --- AUDIO: content packages (§10a): the DLC licence packs of the player's install (Content.hxx) ---
DWORD XLiveContentCreateEnumerator(DWORD cItems, XLIVE_CONTENT_RETRIEVAL_INFO* pContentRetrievalInfo,
	DWORD* pcbBuffer, HANDLE* phContent);                                                              // 5360
HRESULT XLiveContentCreateAccessHandle(DWORD dwTitleId, XLIVE_CONTENT_INFO* pContentInfo,
	DWORD dwLicenseInfoVersion, XLIVE_PROTECTED_BUFFER* pLicenseInfo, ULONG ulOffset, HANDLE* phAccess,
	PXOVERLAPPED pOverlapped);                                                                         // 5350
HRESULT XLiveContentGetPath(DWORD dwUserIndex, XLIVE_CONTENT_INFO* pContentInfo, WCHAR* pszPath,
	DWORD* pcchPath);                                                                                  // 5355

// --- XD: bring-up (§10, D24) ---
HRESULT XLiveInitializeEx(XLIVE_INITIALIZE_INFO* pXii, DWORD dwTitleXLiveVersion);                    // 5297

} // namespace xlive::api
