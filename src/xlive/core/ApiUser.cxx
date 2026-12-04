// Sign-in and the user (XLIVE_API §4), notifications and handle routing (§5), the overlapped ordinals (§3), and the
// fixed answers for storage, UI and online start/stop (§10). User 0 is signed in to LIVE from the first call with a
// stable XUID (§1.1): the game's DLC loader and sign-in manager want that, and the save path asks for the offline XUID
// beside it (§1.2). Users 1..3 are not signed in. Nothing here reaches a network.
//
// Game addresses are Steam SFTK.exe 662b50cd (Hex-Rays, cited in XLIVE_API.md); TRANSPORT.md lists no Community port
// for the ones below.
#include "Api.hxx"
#include "Content.hxx"
#include "Context.hxx"
#include "Offline.hxx"
#include "Overlapped.hxx"

#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>

namespace xlive::api {
namespace {

bool IsPrivilegeGranted(DWORD privilege) {
	return privilege == kPrivilegeMultiplayerSessions || privilege == kPrivilegeCommunications ||
		privilege == kPrivilegeCommunicationsFriendsOnly;
}

} // namespace

// The sign-in calls are polled every frame: a line the first time only (offline::LogFirst).
DWORD XUserGetSigninState(DWORD dwUserIndex) {
	const DWORD state = dwUserIndex == 0 ? kSigninToLive : kSigninNotSignedIn;
	if (dwUserIndex == 0) offline::LogFirst(5262, "XUserGetSigninState 0 -> %u", state);
	return state;
}

DWORD XUserGetSigninInfo(DWORD dwUserIndex, DWORD dwFlags, XUSER_SIGNIN_INFO* pSigninInfo) {
	if (!pSigninInfo) return ERROR_INVALID_PARAMETER;
	std::memset(pSigninInfo, 0, sizeof *pSigninInfo);
	if (dwUserIndex != 0) return kErrorNotLoggedOn;
	const Identity& id = Context::Process().id;
	// The save path asks for the online XUID (flag 1), and the sidecar's patch makes it ask for the offline one
	// (flag 2) instead, so saves stay where the compat stub put them (XLIVE_API §1.2).
	const bool offlineXuid = (dwFlags & kSigninInfoOfflineXuidOnly) && !(dwFlags & kSigninInfoOnlineXuidOnly);
	pSigninInfo->xuid = offlineXuid ? kOfflineXuid : id.xuid;
	pSigninInfo->dwInfoFlags = kUserInfoLiveEnabled;
	pSigninInfo->UserSigninState = kSigninToLive;
	strncpy_s(pSigninInfo->szUserName, id.name.c_str(), _TRUNCATE);
	offline::LogFirst(offlineXuid ? 5267 : -5267, "XUserGetSigninInfo flags %u xuid 0x%016llx -> 0", dwFlags, pSigninInfo->xuid);
	return ERROR_SUCCESS;
}

DWORD XUserGetXUID(DWORD dwUserIndex, XUID* pxuid) {
	if (!pxuid) return ERROR_INVALID_PARAMETER;
	if (dwUserIndex != 0) {
		*pxuid = 0;
		return kErrorNotLoggedOn;
	}
	*pxuid = Context::Process().id.xuid;
	offline::LogFirst(5261, "XUserGetXUID 0 0x%016llx -> 0", *pxuid);
	return ERROR_SUCCESS;
}

DWORD XUserGetName(DWORD dwUserIndex, LPSTR szUserName, DWORD cchUserName) {
	if (!szUserName || !cchUserName) return ERROR_INVALID_PARAMETER;
	szUserName[0] = 0;
	if (dwUserIndex != 0) return kErrorNotLoggedOn;
	strncpy_s(szUserName, cchUserName, Context::Process().id.name.c_str(), _TRUNCATE);
	offline::LogFirst(5263, "XUserGetName 0 \"%s\" -> 0", szUserName);
	return ERROR_SUCCESS;
}

DWORD XUserCheckPrivilege(DWORD dwUserIndex, DWORD privilegeType, BOOL* pfResult) {
	if (!pfResult) return ERROR_INVALID_PARAMETER;
	if (dwUserIndex != 0) {
		*pfResult = FALSE;
		return kErrorNotLoggedOn;
	}
	// Only the privileges the sign-in manager and voice ask for (vf16(5) needs 254); anything else stays refused until
	// a caller shows it needs it.
	*pfResult = IsPrivilegeGranted(privilegeType);
	offline::LogFirst(5265, "XUserCheckPrivilege 0 %u (first) -> 0, %d", privilegeType, *pfResult);
	return ERROR_SUCCESS;
}

// Presence sets the same values again and again, and nothing here is advertised: accepted, not kept.
DWORD XUserSetContext(DWORD dwUserIndex, DWORD, DWORD) {
	return dwUserIndex < kMaxLocalUsers ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER;
}

DWORD XUserSetProperty(DWORD dwUserIndex, DWORD, DWORD cbValue, const void* pvValue) {
	return dwUserIndex < kMaxLocalUsers && (!cbValue || pvValue) ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER;
}

DWORD XUserEstimateRankForRating(DWORD dwNumRatingLookups, const XUSER_RANK_REQUEST*, DWORD, XUSER_ESTIMATE_RANK_RESULTS*,
	PXOVERLAPPED pXOverlapped) {
	offline::LogFirst(5346, "XUserEstimateRankForRating count %u -> %u", dwNumRatingLookups, kErrorFunctionFailed);
	return CompleteOverlapped(pXOverlapped, kErrorFunctionFailed, 0, E_FAIL);
}

HANDLE XNotifyCreateListener(ULONGLONG qwAreas) {
	Context& context = Context::Process();
	HANDLE h = context.notifications.AddListener(qwAreas);
	context.log.Printf("XNotifyCreateListener 0x%llx -> %p", qwAreas, h);
	return h;
}

BOOL XNotifyGetNext(HANDLE hNotification, DWORD dwMsgFilter, DWORD* pdwId, ULONG_PTR* pParam) {
	Context& context = Context::Process();
	DWORD id = 0;
	ULONG_PTR param = 0;
	// Drained every frame: only a delivered message is worth a line.
	if (!context.notifications.Next(hNotification, dwMsgFilter, &id, &param)) return FALSE;
	if (pdwId) *pdwId = id;
	if (pParam) *pParam = param;
	context.log.Printf("XNotifyGetNext %p id 0x%08x param 0x%x -> 1", hNotification, id, static_cast<unsigned>(param));
	return TRUE;
}

BOOL XCloseHandle(HANDLE hObject) {
	if (Context::Process().notifications.RemoveListener(hObject)) return TRUE;
	// A content package's access handle (5350) is Ember's too, a kernel object (Content.hxx).
	if (ContentStore::Process().Close(hObject)) return TRUE;
	// Nothing else is a live handle: the game closes INVALID_HANDLE_VALUE once at boot (XLLN log l.189) and the -1 of an
	// achievement enumerator it was refused (C 0x5D0F40). Refused quietly, as the compat stub did (FALSE).
	SetLastError(ERROR_INVALID_HANDLE);
	return FALSE;
}

DWORD XEnumerate(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned, PXOVERLAPPED pXOverlapped) {
	// Content enumerators are Ember's (5360, Content.hxx), and a tagged Ember handle is never one.
	if (ContentStore::Process().IsEnumerator(hEnum))
		return ContentStore::Process().Enumerate(hEnum, pvBuffer, cbBuffer, pcItemsReturned, pXOverlapped);
	if (IsEmberHandle(hEnum)) return ERROR_INVALID_HANDLE;
	// Any other handle is an offline enumerator's -1 (friends, 5312: C 0x7AE7C0 takes anything but 997 as an empty list):
	// no items and ERROR_NO_MORE_FILES at once, the XOVERLAPPED untouched, as the compat stub answered (§10b).
	if (pcItemsReturned) *pcItemsReturned = 0;
	return ERROR_NO_MORE_FILES;
}

// Polled every frame for every op in flight: no log lines.
HRESULT XGetOverlappedExtendedError(PXOVERLAPPED pOverlapped) { return OverlappedExtendedError(pOverlapped); }

DWORD XGetOverlappedResult(PXOVERLAPPED pOverlapped, DWORD* pdwResult, BOOL bWait) {
	return OverlappedResult(pOverlapped, pdwResult, bWait);
}

DWORD XCancelOverlapped(PXOVERLAPPED pOverlapped) { return CancelOverlapped(pOverlapped); }

DWORD XStorageBuildServerPathByXuid(XUID xuidUser, XSTORAGE_FACILITY, const void*, DWORD, LPCWSTR pwszItemName,
	WCHAR* pwszServerPath, DWORD* pdwServerPathLength) {
	if (!pwszItemName || !pwszServerPath || !pdwServerPathLength) return ERROR_INVALID_PARAMETER;
	// A path no server will ever serve: the download that follows fails as "file not found", which the game expects.
	wchar_t prefix[32];
	std::swprintf(prefix, std::size(prefix), L"ember:/%016llx/", xuidUser);
	std::wstring path = std::wstring(prefix) + pwszItemName;
	// The length is in characters, the NUL included (guess: the game only passes the path on to 5345).
	const DWORD need = static_cast<DWORD>(path.size() + 1);
	DWORD ret = ERROR_SUCCESS;
	if (*pdwServerPathLength < need) {
		ret = kErrorInsufficientBuffer;
	} else {
		std::memcpy(pwszServerPath, path.c_str(), need * sizeof(wchar_t));
	}
	*pdwServerPathLength = need;
	offline::LogFirst(5309, "XStorageBuildServerPathByXuid 0x%016llx -> %u", xuidUser, ret);
	return ret;
}

DWORD XStorageDownloadToMemory(DWORD, LPCWSTR, DWORD, const BYTE*, DWORD, XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS*,
	PXOVERLAPPED pXOverlapped) {
	// Title storage (sftk.xoc, validation.dat) is missing, exactly as under XLLN: the reader (Steam 0x7ACA70) checks for
	// this HRESULT and carries on.
	offline::LogFirst(5345, "XStorageDownloadToMemory -> file not found");
	return CompleteOverlapped(pXOverlapped, kErrorFunctionFailed, 0, kXOnlineStorageFileNotFound);
}

DWORD XStorageUploadFromMemory(DWORD, LPCWSTR, DWORD dwBufferSize, const BYTE*, PXOVERLAPPED pXOverlapped) {
	offline::LogFirst(5305, "XStorageUploadFromMemory size %u -> 0 (nothing is stored)", dwBufferSize);
	return CompleteOverlapped(pXOverlapped, ERROR_SUCCESS);
}

DWORD XShowMessageBoxUI(DWORD, LPCWSTR, LPCWSTR, DWORD, LPCWSTR*, DWORD, DWORD dwFlags, MESSAGEBOX_RESULT*, PXOVERLAPPED) {
	// No LIVE guide to draw the box (XLIVE_API open question 8). Ember's export pops all 9 arguments.
	offline::LogFirst(5266, "XShowMessageBoxUI flags 0x%x -> %u", dwFlags, kErrorFunctionFailed);
	return kErrorFunctionFailed;
}

// The game's own bring-up and teardown of its online services; nothing starts or stops here.
DWORD XOnlineStartup() { return ERROR_SUCCESS; }

DWORD XOnlineCleanup() { return ERROR_SUCCESS; }

} // namespace xlive::api
