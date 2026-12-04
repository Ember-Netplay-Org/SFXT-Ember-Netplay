// Every ordinal of Ember's xlive.dll (XLIVE_API §10, plus ordinal 8, D22): all 114, with the exact Win32 parameter
// list, in the default calling convention. The game runs offline Versus battles, so xlive only has to let it boot and
// run: one local user is signed in, the saves and DLC answer as they always did, and every ordinal that would reach the
// network answers as a title sees it when LIVE is unavailable (ApiNotAvailable.cxx). dll/Exports.cxx wraps each in a
// __stdcall thunk whose parameter bytes are checked against the ordinal table (Ordinals.inc). Nothing is forwarded to
// another DLL.
//
// Frozen (BUILD_PLAN §5): a change here needs a plan update. The file that answers each group is named on it.
#pragma once

#include "XliveTypes.hxx"

namespace xlive::api {

// --- ApiUser.cxx: the local user, notifications and handles, overlapped results (XLIVE_API §3-§5) ---
DWORD XUserGetSigninState(DWORD dwUserIndex);                                                         // 5262
DWORD XUserGetSigninInfo(DWORD dwUserIndex, DWORD dwFlags, XUSER_SIGNIN_INFO* pSigninInfo);           // 5267
DWORD XUserGetXUID(DWORD dwUserIndex, XUID* pxuid);                                                   // 5261
DWORD XUserGetName(DWORD dwUserIndex, LPSTR szUserName, DWORD cchUserName);                           // 5263
DWORD XUserCheckPrivilege(DWORD dwUserIndex, DWORD privilegeType, BOOL* pfResult);                    // 5265
DWORD XUserSetContext(DWORD dwUserIndex, DWORD dwContextId, DWORD dwContextValue);                    // 5277
DWORD XUserSetProperty(DWORD dwUserIndex, DWORD dwPropertyId, DWORD cbValue, const void* pvValue);    // 5276
DWORD XUserEstimateRankForRating(DWORD dwNumRatingLookups, const XUSER_RANK_REQUEST* pRatingLookups, DWORD cbResults,
	XUSER_ESTIMATE_RANK_RESULTS* pResults, PXOVERLAPPED pXOverlapped);                                 // 5346 S
HANDLE XNotifyCreateListener(ULONGLONG qwAreas);                                                      // 5270
BOOL XNotifyGetNext(HANDLE hNotification, DWORD dwMsgFilter, DWORD* pdwId, ULONG_PTR* pParam);        // 651
BOOL XCloseHandle(HANDLE hObject);                                                                    // 5251 routed
DWORD XEnumerate(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned,
	PXOVERLAPPED pXOverlapped);                                                                        // 5256 routed
HRESULT XGetOverlappedExtendedError(PXOVERLAPPED pOverlapped);                                        // 1082
DWORD XGetOverlappedResult(PXOVERLAPPED pOverlapped, DWORD* pdwResult, BOOL bWait);                   // 1083
DWORD XCancelOverlapped(PXOVERLAPPED pOverlapped);                                                    // 5254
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

// --- ApiNotAvailable.cxx: the network and the LIVE services, with no network and no LIVE (XLIVE_API §6-§8) ---
// The calls the game makes at boot succeed, so its boot goes on.
INT XNetStartup(const XNetStartupParams* pxnsp);                                                      // 51
INT XNetCleanup();                                                                                    // 52
DWORD XNetGetTitleXnAddr(XNADDR* pxna);                                                               // 73
DWORD XNetGetEthernetLinkStatus();                                                                    // 75 S
INT XWSAStartup(WORD wVersionRequested, LPWSADATA lpWSAData);                                         // 1
INT XWSACleanup();                                                                                    // 2
// XNet addresses and QoS: no peer, no network.
INT XNetXnAddrToInAddr(const XNADDR* pxna, const XNKID* pxnkid, IN_ADDR* pina);                       // 57
INT XNetInAddrToXnAddr(const IN_ADDR ina, XNADDR* pxna, XNKID* pxnkid);                               // 60
INT XNetUnregisterInAddr(const IN_ADDR ina);                                                          // 63
INT XNetConnect(const IN_ADDR ina);                                                                   // 65
DWORD XNetGetConnectStatus(const IN_ADDR ina);                                                        // 66
INT XNetQosListen(const XNKID* pxnkid, const BYTE* pb, UINT cb, DWORD dwBitsPerSec, DWORD dwFlags);   // 69
INT XNetQosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], UINT cina,
	const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes, DWORD dwBitsPerSec, DWORD dwFlags, WSAEVENT hEvent,
	XNQOS** ppxnqos);                                                                                  // 70
INT XNetQosServiceLookup(DWORD dwFlags, WSAEVENT hEvent, XNQOS** ppxnqos);                            // 71
INT XNetQosRelease(XNQOS* pxnqos);                                                                    // 72
// XSockets: the network subsystem is down.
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
// LIVE sessions, search, invites and gamertags: not signed in to LIVE.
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
	PXOVERLAPPED pXOverlapped);                                                                        // 5317
DWORD XSessionSearchEx(DWORD dwProcedureIndex, DWORD dwUserIndex, DWORD dwNumResults, DWORD dwNumUsers,
	WORD wNumProperties, WORD wNumContexts, XUSER_PROPERTY* pSearchProperties, XUSER_CONTEXT* pSearchContexts,
	DWORD* pcbResultsBuffer, XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped);   // 5319
DWORD XSessionSearchByID(XNKID sessionID, DWORD dwUserIndex, DWORD* pcbResultsBuffer,
	XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped);                          // 5320
DWORD XSessionMigrateHost(HANDLE hSession, DWORD dwUserIndex, XSESSION_INFO* pSessionInfo,
	PXOVERLAPPED pXOverlapped);                                                                        // 5323
DWORD XSessionArbitrationRegister(HANDLE hSession, DWORD dwFlags, ULONGLONG qwSessionNonce, DWORD* pcbResultsBuffer,
	XSESSION_REGISTRATION_RESULTS* pRegistrationResults, PXOVERLAPPED pXOverlapped);                   // 5333
DWORD XInviteGetAcceptedInfo(DWORD dwUserIndex, XINVITE_INFO* pInfo);                                 // 5315
DWORD XUserFindUsers(XUID xuidIssuer, DWORD dwNumFindUsers, const FIND_USER_INFO* pFindUsers, DWORD cbResults,
	FIND_USERS_RESPONSE* pResults, PXOVERLAPPED pXOverlapped);                                         // 5377

// --- ApiContent.cxx: content packages (§10a): the DLC licence packs of the player's install (Content.hxx) ---
DWORD XLiveContentCreateEnumerator(DWORD cItems, XLIVE_CONTENT_RETRIEVAL_INFO* pContentRetrievalInfo,
	DWORD* pcbBuffer, HANDLE* phContent);                                                              // 5360
HRESULT XLiveContentCreateAccessHandle(DWORD dwTitleId, XLIVE_CONTENT_INFO* pContentInfo,
	DWORD dwLicenseInfoVersion, XLIVE_PROTECTED_BUFFER* pLicenseInfo, ULONG ulOffset, HANDLE* phAccess,
	PXOVERLAPPED pOverlapped);                                                                         // 5350
HRESULT XLiveContentGetPath(DWORD dwUserIndex, XLIVE_CONTENT_INFO* pContentInfo, WCHAR* pszPath,
	DWORD* pcchPath);                                                                                  // 5355

// --- DllMain.cxx: bring-up (§10, D24) ---
HRESULT XLiveInitializeEx(XLIVE_INITIALIZE_INFO* pXii, DWORD dwTitleXLiveVersion);                    // 5297

// --- ApiProfile.cxx: the data of the player's saves (§10b) ---
// Protected buffers (PBuffer.hxx): the DLC purchase flags and the content licence.
HRESULT XLivePBufferAllocate(DWORD dwSize, XLIVE_PROTECTED_BUFFER** pxebBuffer);                      // 5016
HRESULT XLivePBufferFree(XLIVE_PROTECTED_BUFFER* xebBuffer);                                           // 5017
HRESULT XLivePBufferGetByte(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE* pucValue);        // 5018
HRESULT XLivePBufferSetByte(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE ucValue);          // 5019
HRESULT XLivePBufferGetDWORD(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, DWORD* pdwValue);      // 5020
HRESULT XLivePBufferSetDWORD(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, DWORD dwValue);        // 5021
HRESULT XLivePBufferGetByteArray(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE* pbValues,
	DWORD dwSize);                                                                                     // 5294
HRESULT XLivePBufferSetByteArray(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, const BYTE* pbValues,
	DWORD dwSize);                                                                                     // 5295
// Protected data: the save envelope's checksum (save.dat, LIST and the slot files; SAVES.md §1a).
HRESULT XLiveProtectData(const BYTE* pabDataToProtect, DWORD dwSizeOfDataToProtect, BYTE* pabProtectedData,
	DWORD* pdwSizeOfProtectedData, HANDLE hProtectedData);                                             // 5034
HRESULT XLiveUnprotectData(const BYTE* pabProtectedData, DWORD dwSizeOfProtectedData, BYTE* pabData,
	DWORD* pdwSizeOfData, HANDLE* phProtectedData);                                                    // 5035
HRESULT XLiveCreateProtectedDataContext(XLIVE_PROTECTED_DATA_INFORMATION* pProtectedDataInfo,
	HANDLE* phProtectedData);                                                                          // 5036
HRESULT XLiveQueryProtectedDataInformation(HANDLE hProtectedData,
	XLIVE_PROTECTED_DATA_INFORMATION* pProtectedDataInfo);                                             // 5037
HRESULT XLiveCloseProtectedDataContext(HANDLE hProtectedData);                                        // 5038
HRESULT XLiveProtectedVerifyFile(HANDLE hContentAccess, void* pvReserved, LPCWSTR pszFilePath);       // 5349
// Profile settings: the region (C 0x7A86E0).
DWORD XUserReadProfileSettings(DWORD dwTitleId, DWORD dwUserIndex, DWORD dwNumSettingIds, const DWORD* pdwSettingIds,
	DWORD* pcbResults, XUSER_READ_PROFILE_SETTING_RESULT* pResults, PXOVERLAPPED pXOverlapped);        // 5331

// --- ApiOffline.cxx: byte order, the guide, and the offline LIVE services (§10b): every one answers "not available" ---
u_short XSocketNTOHS(u_short netshort);                                                               // 38
u_short XSocketHTONS(u_short hostshort);                                                              // 40
INT XNetInAddrToString(const IN_ADDR ina, char* pchBuf, INT cchBuf);                                  // 62
INT XWSAFDIsSet(SOCKET fd, fd_set* set);                                                              // 34
HRESULT XLiveRender();                                                                                // 5002
HRESULT XLiveUninitialize();                                                                          // 5003
HRESULT XLiveOnResetDevice(void* pPresentParameters);                                                 // 5007
HRESULT XHVCreateEngine(XHV_INIT_PARAMS* pParams, HANDLE* phWorkerThread, void** ppEngine);           // 5008
BOOL XLivePreTranslateMessage(const MSG* pMsg);                                                       // 5030
DWORD XShowMessagesUI(DWORD dwUserIndex);                                                             // 5206
DWORD XShowGuideUI(DWORD dwUserIndex);                                                                // 5215
DWORD XShowKeyboardUI(DWORD dwUserIndex, DWORD dwFlags, LPCWSTR wseDefaultText, LPCWSTR wszTitleText,
	LPCWSTR wszDescriptionText, LPWSTR wszResultText, DWORD cchResultText, PXOVERLAPPED pOverlapped);  // 5216
DWORD XShowGamerCardUI(DWORD dwUserIndex, XUID XuidPlayer);                                           // 5252
DWORD XShowSigninUI(DWORD cPanes, DWORD dwFlags);                                                     // 5260
DWORD XUserAreUsersFriends(DWORD dwUserIndex, const XUID* pXuids, DWORD dwXuidCount, BOOL* pfResult,
	PXOVERLAPPED pOverlapped);                                                                         // 5264
DWORD XShowFriendsUI(DWORD dwUserIndex);                                                              // 5275
DWORD XUserWriteAchievements(DWORD dwNumAchievements, const XUSER_ACHIEVEMENT* pAchievements,
	PXOVERLAPPED pOverlapped);                                                                         // 5278
DWORD XUserCreateAchievementEnumerator(DWORD dwTitleId, DWORD dwUserIndex, XUID xuid, DWORD dwDetailFlags,
	DWORD dwStartingIndex, DWORD cItem, DWORD* pcbBuffer, HANDLE* ph);                                 // 5280
DWORD XUserReadStats(DWORD dwTitleId, DWORD dwNumXuids, const XUID* pXuids, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbResults, XUSER_STATS_READ_RESULTS* pResults,
	PXOVERLAPPED pOverlapped);                                                                         // 5281
DWORD XUserCreateStatsEnumeratorByRank(DWORD dwTitleId, DWORD dwRankStart, DWORD dwNumRows, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbBuffer, HANDLE* ph);                                     // 5284
DWORD XUserCreateStatsEnumeratorByXuid(DWORD dwTitleId, XUID XuidPivot, DWORD dwNumRows, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbBuffer, HANDLE* ph);                                     // 5286
DWORD XFriendsCreateEnumerator(DWORD dwUserIndex, DWORD dwStartingIndex, DWORD dwFriendsToReturn, DWORD* pcbBuffer,
	HANDLE* ph);                                                                                       // 5312
DWORD XUserMuteListQuery(DWORD dwUserIndex, XUID XuidRemoteTalker, BOOL* pfOnMuteList);               // 5314
DWORD XShowMarketplaceUI(DWORD dwUserIndex, DWORD dwEntryPoint, ULONGLONG qwOfferID,
	DWORD dwContentCategories);                                                                        // 5365
DWORD XContentGetMarketplaceCounts(DWORD dwUserIndex, DWORD dwContentCategories, DWORD cbResults,
	XOFFERING_CONTENTAVAILABLE_RESULT* pResults, PXOVERLAPPED pOverlapped);                            // 5367
DWORD XMarketplaceCreateOfferEnumerator(DWORD dwUserIndex, DWORD dwOfferType, DWORD dwContentCategories,
	DWORD cItem, DWORD* pcbBuffer, HANDLE* phEnum);                                                    // 5372
DWORD XMarketplaceCreateOfferEnumeratorByOffering(DWORD dwUserIndex, DWORD cItem, const ULONGLONG* pqwNumOffers,
	WORD cOfferIDs, DWORD* pcbBuffer, HANDLE* phEnum);                                                 // 5376

} // namespace xlive::api
