// The offline LIVE services and the guide (Offline.hxx, XLIVE_API §10b): no overlay, no voice, no friend list, no
// achievements, no leaderboards, no marketplace. Each answers as the compat stub did, so the game takes the same
// "not available" path it took in every test run; the caller that decides is named on each. Game addresses are
// Community Fix v1.1 SFTK.exe fc1d9604 (Hex-Rays, fix11.i64).
#include "Api.hxx"
#include "Context.hxx"
#include "Offline.hxx"
#include "Overlapped.hxx"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>

namespace xlive {
namespace offline {

void LogFirst(int key, const char* format, ...) {
	// Before XLiveInitializeEx there is no log, and the first call with one is still the first line.
	Log& log = Context::Process().log;
	if (!log.Active()) return;
	static std::mutex lock;
	static std::set<int> logged;
	{
		std::lock_guard<std::mutex> hold(lock);
		if (!logged.insert(key).second) return;
	}
	char line[512];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof line, format, args);
	va_end(args);
	log.Printf("%s (offline, first call)", line);
}

} // namespace offline

namespace api {

// --- XNet byte order: the socket policies (C 0xAF8E80.., 0xAF9560..) and the session code (C 0x7C4180, 0x7C7220) read
// the low 16 bits only. ---
u_short XSocketNTOHS(u_short netshort) { return static_cast<u_short>((netshort >> 8) | (netshort << 8)); }
u_short XSocketHTONS(u_short hostshort) { return static_cast<u_short>((hostshort >> 8) | (hostshort << 8)); }

// --- The two network helpers that take no network: the game formats peer names and logs with 62 and tests its own
// fd_sets with 34 (__WSAFDIsSet), many times a frame. ---
INT XNetInAddrToString(const IN_ADDR ina, char* pchBuf, INT cchBuf) {
	if (!pchBuf || cchBuf <= 0) return WSAEFAULT;
	const auto& b = ina.S_un.S_un_b;
	char quad[16];   // "255.255.255.255" and its NUL
	const int n = std::snprintf(quad, sizeof quad, "%u.%u.%u.%u", b.s_b1, b.s_b2, b.s_b3, b.s_b4);
	if (n >= cchBuf) {
		pchBuf[0] = '\0';
		return WSAEMSGSIZE;
	}
	std::memcpy(pchBuf, quad, static_cast<size_t>(n) + 1);
	return 0;
}

INT XWSAFDIsSet(SOCKET fd, fd_set* set) {
	if (!set) return 0;
	const u_int count = set->fd_count > FD_SETSIZE ? FD_SETSIZE : set->fd_count;
	for (u_int i = 0; i < count; ++i) {
		if (set->fd_array[i] == fd) return 1;
	}
	return 0;
}

// --- The guide's hooks into the game's window and device: nothing to draw, no message to take. ---
HRESULT XLiveRender() { return S_OK; }   // every frame (C 0x576D80)

HRESULT XLiveUninitialize() {
	// At exit (C 0x56C7D0), after XOnlineCleanup. The log stays up to process exit (DllMain.cxx).
	offline::LogFirst(5003, "XLiveUninitialize -> 0");
	return S_OK;
}

HRESULT XLiveOnResetDevice(void* pPresentParameters) {
	(void)pPresentParameters;
	offline::LogFirst(5007, "XLiveOnResetDevice -> 0");
	return S_OK;
}

// Every window message (C 0x56C870): FALSE, so the game translates and dispatches it itself.
BOOL XLivePreTranslateMessage(const MSG* pMsg) {
	(void)pMsg;
	return FALSE;
}

// No voice engine (C 0x7A6FD0 checks < 0 and leaves voice off; the voice code checks the engine pointer before use).
HRESULT XHVCreateEngine(XHV_INIT_PARAMS* pParams, HANDLE* phWorkerThread, void** ppEngine) {
	(void)pParams;
	(void)phWorkerThread;
	if (ppEngine) *ppEngine = nullptr;
	offline::LogFirst(5008, "XHVCreateEngine -> 0x%08x (no voice)", static_cast<unsigned>(offline::kNoVoiceEngine));
	return offline::kNoVoiceEngine;
}

// --- The guide's screens: none opens. ---
DWORD XShowMessagesUI(DWORD dwUserIndex) {   // C 0x5D07A0
	(void)dwUserIndex;
	offline::LogFirst(5206, "XShowMessagesUI -> 1");
	return ERROR_INVALID_FUNCTION;
}

DWORD XShowGuideUI(DWORD dwUserIndex) {   // C 0xB33880
	(void)dwUserIndex;
	offline::LogFirst(5215, "XShowGuideUI -> 1");
	return ERROR_INVALID_FUNCTION;
}

// C 0x5D0550 waits for 997; 0 with the XOVERLAPPED untouched (the stub's) makes it give up at once (state 4).
DWORD XShowKeyboardUI(DWORD dwUserIndex, DWORD dwFlags, LPCWSTR wseDefaultText, LPCWSTR wszTitleText,
	LPCWSTR wszDescriptionText, LPWSTR wszResultText, DWORD cchResultText, PXOVERLAPPED pOverlapped) {
	(void)dwUserIndex;
	(void)dwFlags;
	(void)wseDefaultText;
	(void)wszTitleText;
	(void)wszDescriptionText;
	(void)wszResultText;
	(void)cchResultText;
	(void)pOverlapped;
	offline::LogFirst(5216, "XShowKeyboardUI -> 0 (no keyboard)");
	return ERROR_SUCCESS;
}

DWORD XShowGamerCardUI(DWORD dwUserIndex, XUID XuidPlayer) {   // C 0x5CC6E0
	(void)dwUserIndex;
	(void)XuidPlayer;
	offline::LogFirst(5252, "XShowGamerCardUI -> 0");
	return ERROR_SUCCESS;
}

// Reached only when no user is signed in (C 0x5CDEE0); Ember's user 0 always is.
DWORD XShowSigninUI(DWORD cPanes, DWORD dwFlags) {
	(void)cPanes;
	(void)dwFlags;
	offline::LogFirst(5260, "XShowSigninUI -> 0");
	return ERROR_SUCCESS;
}

DWORD XShowFriendsUI(DWORD dwUserIndex) {   // C 0x5D0770
	(void)dwUserIndex;
	offline::LogFirst(5275, "XShowFriendsUI -> 0");
	return ERROR_SUCCESS;
}

// --- Friends and mute: nobody is this user's friend; nobody is muted. ---
// A signed-in LIVE user's answers, not the stub's 1245 (not logged on): the game's session holder (SessionHolder_XLive,
// C 0x7BA250 for each remote player, 0x7B9DB0, 0x537640) asks about the players of a session, and with no session it
// never asks. The callers pass no XOVERLAPPED (sync) and read *pfResult only on 0.
DWORD XUserAreUsersFriends(DWORD dwUserIndex, const XUID* pXuids, DWORD dwXuidCount, BOOL* pfResult,
	PXOVERLAPPED pOverlapped) {
	if (dwUserIndex != 0) return ERROR_NO_SUCH_USER;
	if (!pXuids || !dwXuidCount || !pfResult) return ERROR_INVALID_PARAMETER;
	*pfResult = FALSE;
	offline::LogFirst(5264, "XUserAreUsersFriends %u xuid(s) -> 0 (no friends)", static_cast<unsigned>(dwXuidCount));
	return CompleteOverlapped(pOverlapped, ERROR_SUCCESS);
}

// The callers (C 0x536B80, 0x537530) start from FALSE: nobody is muted, said as LIVE says it.
DWORD XUserMuteListQuery(DWORD dwUserIndex, XUID XuidRemoteTalker, BOOL* pfOnMuteList) {
	(void)XuidRemoteTalker;
	if (dwUserIndex != 0) return ERROR_NO_SUCH_USER;
	if (!pfOnMuteList) return ERROR_INVALID_PARAMETER;
	*pfOnMuteList = FALSE;
	offline::LogFirst(5314, "XUserMuteListQuery -> 0 (not muted)");
	return ERROR_SUCCESS;
}
// C 0x7AE7C0: 0 and the handle -1, then XEnumerate(-1) answers 18 (ApiUser.cxx) and the friend list stays empty.
DWORD XFriendsCreateEnumerator(DWORD dwUserIndex, DWORD dwStartingIndex, DWORD dwFriendsToReturn, DWORD* pcbBuffer,
	HANDLE* ph) {
	(void)dwUserIndex;
	(void)dwStartingIndex;
	(void)dwFriendsToReturn;
	(void)pcbBuffer;
	if (ph) *ph = INVALID_HANDLE_VALUE;
	offline::LogFirst(5312, "XFriendsCreateEnumerator -> 0 (handle -1)");
	return ERROR_SUCCESS;
}

// --- Achievements: none kept. ---
// C 0x5D0C00 writes the queued ones each frame until a write is accepted; 0 with the XOVERLAPPED untouched (the
// stub's) leaves the queue as it is, and the next frame offers it again (no line per call).
DWORD XUserWriteAchievements(DWORD dwNumAchievements, const XUSER_ACHIEVEMENT* pAchievements, PXOVERLAPPED pOverlapped) {
	(void)pAchievements;
	(void)pOverlapped;
	offline::LogFirst(5278, "XUserWriteAchievements count %u -> 0", dwNumAchievements);
	return ERROR_SUCCESS;
}

// C 0x5D0F40 and 0x5D1060: a failure prints "XUserCreateAchievementEnumerator fail!" and closes the handle (-1).
DWORD XUserCreateAchievementEnumerator(DWORD dwTitleId, DWORD dwUserIndex, XUID xuid, DWORD dwDetailFlags,
	DWORD dwStartingIndex, DWORD cItem, DWORD* pcbBuffer, HANDLE* ph) {
	(void)dwTitleId;
	(void)dwUserIndex;
	(void)xuid;
	(void)dwDetailFlags;
	(void)dwStartingIndex;
	(void)cItem;
	if (pcbBuffer) *pcbBuffer = 0;
	if (ph) *ph = INVALID_HANDLE_VALUE;
	offline::LogFirst(5280, "XUserCreateAchievementEnumerator -> 1");
	return ERROR_INVALID_FUNCTION;
}

// --- Leaderboards: empty. Each reader (C 0x7AD500, 0x7AD5C0, 0x7AD720) takes anything but its success path as "no
// rows" and calls its own failure handler. ---
// The reader wants 122 with a size; 0 (the stub's, with a size of 4 and no views) is its failure path.
DWORD XUserReadStats(DWORD dwTitleId, DWORD dwNumXuids, const XUID* pXuids, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbResults, XUSER_STATS_READ_RESULTS* pResults, PXOVERLAPPED pOverlapped) {
	(void)dwTitleId;
	(void)dwNumXuids;
	(void)pXuids;
	(void)dwNumStatsSpecs;
	(void)pSpecs;
	(void)pOverlapped;
	if (pcbResults) *pcbResults = sizeof(DWORD);
	if (pResults) *reinterpret_cast<DWORD*>(pResults) = 0;   // dwNumViews
	offline::LogFirst(5281, "XUserReadStats -> 0 (no views)");
	return ERROR_SUCCESS;
}

DWORD XUserCreateStatsEnumeratorByRank(DWORD dwTitleId, DWORD dwRankStart, DWORD dwNumRows, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbBuffer, HANDLE* ph) {
	(void)dwTitleId;
	(void)dwRankStart;
	(void)dwNumRows;
	(void)dwNumStatsSpecs;
	(void)pSpecs;
	if (pcbBuffer) *pcbBuffer = 0;
	if (ph) *ph = INVALID_HANDLE_VALUE;
	offline::LogFirst(5284, "XUserCreateStatsEnumeratorByRank -> 1");
	return ERROR_INVALID_FUNCTION;
}

DWORD XUserCreateStatsEnumeratorByXuid(DWORD dwTitleId, XUID XuidPivot, DWORD dwNumRows, DWORD dwNumStatsSpecs,
	const XUSER_STATS_SPEC* pSpecs, DWORD* pcbBuffer, HANDLE* ph) {
	(void)dwTitleId;
	(void)XuidPivot;
	(void)dwNumRows;
	(void)dwNumStatsSpecs;
	(void)pSpecs;
	(void)pcbBuffer;   // the stub left it as it was
	if (ph) *ph = INVALID_HANDLE_VALUE;
	offline::LogFirst(5286, "XUserCreateStatsEnumeratorByXuid -> 1");
	return ERROR_INVALID_FUNCTION;
}

// --- Marketplace: none. Only the offline DLC store asks (C 0x5CD010, 0x5CD080, 0x5CD120); a failure there is its
// state 3, and the DLC the player owns comes from the content packages (Content.hxx). ---
DWORD XShowMarketplaceUI(DWORD dwUserIndex, DWORD dwEntryPoint, ULONGLONG qwOfferID, DWORD dwContentCategories) {
	(void)dwUserIndex;
	(void)dwEntryPoint;
	(void)qwOfferID;
	(void)dwContentCategories;
	offline::LogFirst(5365, "XShowMarketplaceUI -> 1");
	return ERROR_INVALID_FUNCTION;
}

// C 0x5CD120 wants 997.
DWORD XContentGetMarketplaceCounts(DWORD dwUserIndex, DWORD dwContentCategories, DWORD cbResults,
	XOFFERING_CONTENTAVAILABLE_RESULT* pResults, PXOVERLAPPED pOverlapped) {
	(void)dwUserIndex;
	(void)dwContentCategories;
	(void)cbResults;
	(void)pResults;
	(void)pOverlapped;
	offline::LogFirst(5367, "XContentGetMarketplaceCounts -> 1");
	return ERROR_INVALID_FUNCTION;
}

DWORD XMarketplaceCreateOfferEnumerator(DWORD dwUserIndex, DWORD dwOfferType, DWORD dwContentCategories, DWORD cItem,
	DWORD* pcbBuffer, HANDLE* phEnum) {
	(void)dwUserIndex;
	(void)dwOfferType;
	(void)dwContentCategories;
	(void)cItem;
	(void)pcbBuffer;
	(void)phEnum;
	offline::LogFirst(5372, "XMarketplaceCreateOfferEnumerator -> 1");
	return ERROR_INVALID_FUNCTION;
}

// The stub answered 0 here, writing no handle, and popped none of the six arguments (XLIVE_API §1.6): Ember refuses
// it as 5372 does, popping all six, so C 0x5CD080 takes its failure path (state 3) instead of enumerating garbage.
DWORD XMarketplaceCreateOfferEnumeratorByOffering(DWORD dwUserIndex, DWORD cItem, const ULONGLONG* pqwNumOffers,
	WORD cOfferIDs, DWORD* pcbBuffer, HANDLE* phEnum) {
	(void)dwUserIndex;
	(void)cItem;
	(void)pqwNumOffers;
	(void)cOfferIDs;
	(void)pcbBuffer;
	(void)phEnum;
	offline::LogFirst(5376, "XMarketplaceCreateOfferEnumeratorByOffering -> 1");
	return ERROR_INVALID_FUNCTION;
}

} // namespace api
} // namespace xlive
