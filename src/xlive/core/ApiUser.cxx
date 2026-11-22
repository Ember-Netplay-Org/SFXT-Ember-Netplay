// Sign-in and the user (XLIVE_API §4), notifications and handle routing (§5), the overlapped ordinals (§3), and the
// fixed answers for storage, UI and online start/stop (§10). User 0 is signed in to LIVE from the first call with a
// stable XUID (§1.1); users 1..3 are not signed in.
//
// Game addresses are Steam SFTK.exe 662b50cd (Hex-Rays, cited in XLIVE_API.md); TRANSPORT.md lists no Community port
// for the ones below.
#include "Api.hxx"
#include "Content.hxx"
#include "FindUsers.hxx"
#include "Overlapped.hxx"
#include "Session.hxx"

#include <algorithm>
#include <cstring>
#include <ctime>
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

DWORD XUserGetSigninState(DWORD dwUserIndex) {
	SessionModule* m = CurrentSessions();
	DWORD state = m && dwUserIndex == 0 ? kSigninToLive : kSigninNotSignedIn;
	if (m && m->PollChanged(PollKey::SigninState, dwUserIndex, state)) {
		m->log().Printf("XUserGetSigninState %u -> %u", dwUserIndex, state);
	}
	return state;
}

DWORD XUserGetSigninInfo(DWORD dwUserIndex, DWORD dwFlags, XUSER_SIGNIN_INFO* pSigninInfo) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (!pSigninInfo) return ERROR_INVALID_PARAMETER;
	std::memset(pSigninInfo, 0, sizeof *pSigninInfo);
	DWORD ret = kErrorNotSignedIn;
	if (dwUserIndex == 0) {
		const Identity& id = m->context().id;
		// The save path asks for the online XUID (flag 1), and the sidecar's patch makes it ask for the offline one
		// (flag 2) instead, so saves stay where the compat stub put them (XLIVE_API §1.2).
		const bool offline = (dwFlags & kSigninInfoOfflineXuidOnly) && !(dwFlags & kSigninInfoOnlineXuidOnly);
		pSigninInfo->xuid = offline ? id.offlineXuid : id.xuid;
		pSigninInfo->dwInfoFlags = kUserInfoLiveEnabled;
		pSigninInfo->UserSigninState = kSigninToLive;
		strncpy_s(pSigninInfo->szUserName, m->context().Name().c_str(), _TRUNCATE);
		ret = ERROR_SUCCESS;
	}
	if (m->PollChanged(PollKey::SigninInfo, dwUserIndex, (static_cast<uint64_t>(dwFlags) << 32) | ret)) {
		m->log().Printf("XUserGetSigninInfo %u flags %u xuid 0x%016llx -> %u", dwUserIndex, dwFlags, pSigninInfo->xuid, ret);
	}
	return ret;
}

DWORD XUserGetXUID(DWORD dwUserIndex, XUID* pxuid) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (!pxuid) return ERROR_INVALID_PARAMETER;
	DWORD ret = dwUserIndex == 0 ? ERROR_SUCCESS : kErrorNotSignedIn;
	*pxuid = ret == ERROR_SUCCESS ? m->context().id.xuid : 0;
	if (m->PollChanged(PollKey::Xuid, dwUserIndex, ret)) {
		m->log().Printf("XUserGetXUID %u 0x%016llx -> %u", dwUserIndex, *pxuid, ret);
	}
	return ret;
}

DWORD XUserGetName(DWORD dwUserIndex, LPSTR szUserName, DWORD cchUserName) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (!szUserName || !cchUserName) return ERROR_INVALID_PARAMETER;
	szUserName[0] = 0;
	DWORD ret = kErrorNotSignedIn;
	if (dwUserIndex == 0) {
		strncpy_s(szUserName, cchUserName, m->context().Name().c_str(), _TRUNCATE);
		ret = ERROR_SUCCESS;
	}
	if (m->PollChanged(PollKey::Name, dwUserIndex, ret)) {
		m->log().Printf("XUserGetName %u \"%s\" -> %u", dwUserIndex, szUserName, ret);
	}
	return ret;
}

DWORD XUserCheckPrivilege(DWORD dwUserIndex, DWORD privilegeType, BOOL* pfResult) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (!pfResult) return ERROR_INVALID_PARAMETER;
	DWORD ret = dwUserIndex == 0 ? ERROR_SUCCESS : kErrorNotSignedIn;
	// Only the privileges the online entry and voice need (vf16(5) needs 254); anything else stays refused until a
	// caller shows it needs it.
	*pfResult = ret == ERROR_SUCCESS && IsPrivilegeGranted(privilegeType);
	if (m->PollChanged(PollKey::Privilege, dwUserIndex, (static_cast<uint64_t>(privilegeType) << 32) | *pfResult)) {
		m->log().Printf("XUserCheckPrivilege %u %u %d -> %u", dwUserIndex, privilegeType, *pfResult, ret);
	}
	return ret;
}

DWORD XUserSetContext(DWORD dwUserIndex, DWORD dwContextId, DWORD dwContextValue) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (dwUserIndex >= kMaxLocalUsers) return ERROR_INVALID_PARAMETER;
	// Presence sets the same values again and again; a line per change is enough.
	if (m->SetContext(dwUserIndex, dwContextId, dwContextValue)) {
		m->log().Printf("XUserSetContext %u 0x%x %u -> 0", dwUserIndex, dwContextId, dwContextValue);
	}
	return ERROR_SUCCESS;
}

DWORD XUserSetProperty(DWORD dwUserIndex, DWORD dwPropertyId, DWORD cbValue, const void* pvValue) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (dwUserIndex >= kMaxLocalUsers || (cbValue && !pvValue)) return ERROR_INVALID_PARAMETER;
	if (m->SetProperty(dwUserIndex, PropertyFromBytes(dwPropertyId, cbValue, pvValue))) {
		DWORD first = 0;
		if (pvValue) std::memcpy(&first, pvValue, (std::min)(cbValue, static_cast<DWORD>(sizeof first)));
		m->log().Printf("XUserSetProperty %u 0x%08x size %u value %u -> 0", dwUserIndex, dwPropertyId, cbValue, first);
	}
	return ERROR_SUCCESS;
}

DWORD XUserFindUsers(XUID xuidIssuer, DWORD dwNumFindUsers, const FIND_USER_INFO* pFindUsers, DWORD cbResults,
	FIND_USERS_RESPONSE* pResults, PXOVERLAPPED pXOverlapped) {
	(void)xuidIssuer;
	// The game's gamertag cache (replay names: Battle Log, My Collection, gamertag search): this PC's own name, then the
	// room's members (those who left included), then the name book (NameBook.hxx). Ember's export pops all 7 arguments,
	// unlike the compat one.
	SessionModule* m = CurrentSessions();
	if (!m) return CompleteOverlapped(pXOverlapped, kErrorNotInitialised);
	Context& context = m->context();
	const std::string self = context.Name();
	m->names().Note(context.id.xuid, self, static_cast<int64_t>(time(nullptr)));
	const auto nameOf = [&](uint64_t xuid) -> std::optional<std::string> {
		if (xuid == context.id.xuid) return self;
		if (auto name = context.members.NameOf(xuid)) return name;
		return m->names().Find(xuid);
	};
	const auto xuidOf = [&](const std::string& name) -> std::optional<uint64_t> {
		if (_stricmp(name.c_str(), self.c_str()) == 0) return context.id.xuid;
		return m->names().FindByName(name);
	};
	const DWORD win32 = AnswerFindUsers(dwNumFindUsers, pFindUsers, cbResults, pResults, nameOf, xuidOf);
	const DWORD ret = CompleteOverlapped(pXOverlapped, win32);
	m->log().Printf("XUserFindUsers count %u -> found %u, %u", dwNumFindUsers, win32 == ERROR_SUCCESS ? pResults->dwResults : 0, ret);
	return ret;
}

DWORD XUserEstimateRankForRating(DWORD dwNumRatingLookups, const XUSER_RANK_REQUEST* pRatingLookups, DWORD cbResults,
	XUSER_ESTIMATE_RANK_RESULTS* pResults, PXOVERLAPPED pXOverlapped) {
	(void)pRatingLookups;
	(void)cbResults;
	(void)pResults;
	DWORD ret = CompleteOverlapped(pXOverlapped, kErrorFunctionFailed, 0, E_FAIL);
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XUserEstimateRankForRating count %u -> %u", dwNumRatingLookups, ret);
	return ret;
}

// XInviteGetAcceptedInfo is the room host's invite's (Invite.cxx, HOOKS).

HANDLE XNotifyCreateListener(ULONGLONG qwAreas) {
	SessionModule* m = CurrentSessions();
	if (!m) return nullptr;
	HANDLE h = m->CreateListener(qwAreas);
	m->log().Printf("XNotifyCreateListener 0x%llx -> %p", qwAreas, h);
	return h;
}

BOOL XNotifyGetNext(HANDLE hNotification, DWORD dwMsgFilter, DWORD* pdwId, ULONG_PTR* pParam) {
	SessionModule* m = CurrentSessions();
	if (!m) return FALSE;
	DWORD id = 0;
	ULONG_PTR param = 0;
	// Drained every frame: only a delivered message is worth a line.
	if (!m->NotifyNext(hNotification, dwMsgFilter, &id, &param)) return FALSE;
	if (pdwId) *pdwId = id;
	if (pParam) *pParam = param;
	m->log().Printf("XNotifyGetNext %p id 0x%08x param 0x%x -> 1", hNotification, id, static_cast<unsigned>(param));
	return TRUE;
}

BOOL XCloseHandle(HANDLE hObject) {
	SessionModule* m = CurrentSessions();
	if (IsEmberHandle(hObject)) {
		const bool closed = m && m->Close(hObject);
		if (m) m->log().Printf("XCloseHandle %p -> %d", hObject, closed ? 1 : 0);
		if (!closed) SetLastError(ERROR_INVALID_HANDLE);
		return closed ? TRUE : FALSE;
	}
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

DWORD XCancelOverlapped(PXOVERLAPPED pOverlapped) {
	// A search waiting for the room host is told first, so its waiter writes nothing once this returns (the game then
	// memsets and reissues the same XOVERLAPPED, XLIVE_API §3); then the pending op is marked 1223.
	SessionModule* m = CurrentSessions();
	if (m) m->CancelSearch(pOverlapped);
	DWORD ret = CancelOverlapped(pOverlapped);
	if (m) m->log().Printf("XCancelOverlapped -> %u", ret);
	return ret;
}

DWORD XStorageBuildServerPathByXuid(XUID xuidUser, XSTORAGE_FACILITY StorageFacility, const void* pvStorageFacilityInfo,
	DWORD dwStorageFacilityInfoSize, LPCWSTR pwszItemName, WCHAR* pwszServerPath, DWORD* pdwServerPathLength) {
	(void)StorageFacility;
	(void)pvStorageFacilityInfo;
	(void)dwStorageFacilityInfoSize;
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
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XStorageBuildServerPathByXuid 0x%016llx -> %u", xuidUser, ret);
	return ret;
}

DWORD XStorageDownloadToMemory(DWORD dwUserIndex, LPCWSTR wszServerPath, DWORD dwBufferSize, const BYTE* pbBuffer,
	DWORD cbResults, XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS* pResults, PXOVERLAPPED pXOverlapped) {
	(void)dwUserIndex;
	(void)wszServerPath;
	(void)dwBufferSize;
	(void)pbBuffer;
	(void)cbResults;
	(void)pResults;
	// Title storage (sftk.xoc, validation.dat) is missing, exactly as under XLLN: the reader (Steam 0x7ACA70) checks for
	// this HRESULT and carries on.
	DWORD ret = CompleteOverlapped(pXOverlapped, kErrorFunctionFailed, 0, kXOnlineStorageFileNotFound);
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XStorageDownloadToMemory -> %u", ret);
	return ret;
}

DWORD XStorageUploadFromMemory(DWORD dwUserIndex, LPCWSTR wszServerPath, DWORD dwBufferSize, const BYTE* pbBuffer,
	PXOVERLAPPED pXOverlapped) {
	(void)dwUserIndex;
	(void)wszServerPath;
	(void)pbBuffer;
	DWORD ret = CompleteOverlapped(pXOverlapped, ERROR_SUCCESS);   // nothing is stored
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XStorageUploadFromMemory size %u -> %u", dwBufferSize, ret);
	return ret;
}

DWORD XShowMessageBoxUI(DWORD dwUserIndex, LPCWSTR wszTitle, LPCWSTR wszText, DWORD cButtons, LPCWSTR* pwszButtons,
	DWORD dwFocusButton, DWORD dwFlags, MESSAGEBOX_RESULT* pResult, PXOVERLAPPED pXOverlapped) {
	(void)dwUserIndex;
	(void)wszTitle;
	(void)wszText;
	(void)cButtons;
	(void)pwszButtons;
	(void)dwFocusButton;
	(void)pResult;
	(void)pXOverlapped;
	// No LIVE guide to draw the box (XLIVE_API open question 8). Ember's export pops all 9 arguments.
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XShowMessageBoxUI flags 0x%x -> %u", dwFlags, kErrorFunctionFailed);
	return kErrorFunctionFailed;
}

// The link to the bridge starts in XLiveInitializeEx (XD, D24); these only mark the game's own bring-up and teardown.
DWORD XOnlineStartup() {
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XOnlineStartup -> 0");
	return ERROR_SUCCESS;
}

DWORD XOnlineCleanup() {
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XOnlineCleanup -> 0");
	return ERROR_SUCCESS;
}

} // namespace xlive::api
