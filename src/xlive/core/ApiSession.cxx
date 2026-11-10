// The XSession ordinals (XLIVE_API §6) over SessionModule, with their I10 log lines. Search is in Search.cxx.
//
// Completion (D11): an op that ran completes its XOVERLAPPED and returns 997, or returns 0 without one. An op refused
// before it ran (a bad handle or argument) returns its error and leaves the overlapped untouched, as a Win32 call that
// fails before queuing does; the game's wrappers treat any return other than 0 or 997 as a failed op.
#include "Api.hxx"
#include "Overlapped.hxx"
#include "Session.hxx"

#include <algorithm>

namespace xlive::api {
namespace {

DWORD Finish(DWORD result, PXOVERLAPPED ov) { return result == ERROR_SUCCESS ? CompleteOverlapped(ov, result) : result; }

} // namespace

DWORD XSessionCreate(DWORD dwFlags, DWORD dwUserIndex, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots,
	ULONGLONG* pqwSessionNonce, XSESSION_INFO* pSessionInfo, PXOVERLAPPED pXOverlapped, HANDLE* ph) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->Create(dwFlags, dwUserIndex, dwMaxPublicSlots, dwMaxPrivateSlots, pqwSessionNonce, pSessionInfo,
		ph), pXOverlapped);
	m->log().Printf("XSessionCreate flags 0x%08x public %u private %u host %d -> %u", dwFlags, dwMaxPublicSlots,
		dwMaxPrivateSlots, (dwFlags & kSessionHost) ? 1 : 0, ret);
	return ret;
}

DWORD XSessionJoinLocal(HANDLE hSession, DWORD dwUserCount, const DWORD* pdwUserIndexes, const BOOL* pfPrivateSlots,
	PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->JoinLocal(hSession, dwUserCount, pdwUserIndexes, pfPrivateSlots), pXOverlapped);
	m->log().Printf("XSessionJoinLocal %p count %u -> %u", hSession, dwUserCount, ret);
	return ret;
}

DWORD XSessionJoinRemote(HANDLE hSession, DWORD dwXuidCount, const XUID* pXuids, const BOOL* pfPrivateSlots,
	PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->JoinRemote(hSession, dwXuidCount, pXuids, pfPrivateSlots), pXOverlapped);
	m->log().Printf("XSessionJoinRemote count %u -> %u", dwXuidCount, ret);
	return ret;
}

DWORD XSessionLeaveRemote(HANDLE hSession, DWORD dwXuidCount, const XUID* pXuids, PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->LeaveRemote(hSession, dwXuidCount, pXuids), pXOverlapped);
	m->log().Printf("XSessionLeaveRemote count %u -> %u", dwXuidCount, ret);
	return ret;
}

DWORD XSessionLeaveLocal(HANDLE hSession, DWORD dwUserCount, const DWORD* pdwUserIndexes, PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->LeaveLocal(hSession, dwUserCount, pdwUserIndexes), pXOverlapped);
	m->log().Printf("XSessionLeaveLocal count %u -> %u", dwUserCount, ret);
	return ret;
}

DWORD XSessionModify(HANDLE hSession, DWORD dwFlags, DWORD dwMaxPublicSlots, DWORD dwMaxPrivateSlots,
	PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->Modify(hSession, dwFlags, dwMaxPublicSlots, dwMaxPrivateSlots), pXOverlapped);
	m->log().Printf("XSessionModify flags 0x%08x public %u private %u -> %u", dwFlags, dwMaxPublicSlots, dwMaxPrivateSlots,
		ret);
	return ret;
}

DWORD XSessionStart(HANDLE hSession, DWORD dwFlags, PXOVERLAPPED pXOverlapped) {
	(void)dwFlags;   // always 0 from the game
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->Start(hSession), pXOverlapped);
	m->log().Printf("XSessionStart -> %u", ret);
	return ret;
}

DWORD XSessionEnd(HANDLE hSession, PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->End(hSession), pXOverlapped);
	m->log().Printf("XSessionEnd -> %u", ret);
	return ret;
}

DWORD XSessionDelete(HANDLE hSession, PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	// During shutdown the game passes no overlapped (byte_11C781C): Finish then answers synchronously.
	DWORD ret = Finish(m->Delete(hSession), pXOverlapped);
	m->log().Printf("XSessionDelete -> %u", ret);
	return ret;
}

DWORD XSessionWriteStats(HANDLE hSession, XUID xuid, DWORD dwNumViews, const XSESSION_VIEW_PROPERTIES* pViews,
	PXOVERLAPPED pXOverlapped) {
	(void)hSession;
	(void)pViews;
	// Stats are not kept (no leaderboards); the game only needs the op to finish.
	SessionModule* m = CurrentSessions();
	DWORD ret = CompleteOverlapped(pXOverlapped, ERROR_SUCCESS);
	if (m) m->log().Printf("XSessionWriteStats xuid 0x%016llx views %u -> %u", xuid, dwNumViews, ret);
	return ret;
}

DWORD XSessionMigrateHost(HANDLE hSession, DWORD dwUserIndex, XSESSION_INFO* pSessionInfo, PXOVERLAPPED pXOverlapped) {
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	DWORD ret = Finish(m->MigrateHost(hSession, dwUserIndex, pSessionInfo), pXOverlapped);
	m->log().Printf("XSessionMigrateHost user %u -> %u", dwUserIndex, ret);
	return ret;
}

DWORD XSessionArbitrationRegister(HANDLE hSession, DWORD dwFlags, ULONGLONG qwSessionNonce, DWORD* pcbResultsBuffer,
	XSESSION_REGISTRATION_RESULTS* pRegistrationResults, PXOVERLAPPED pXOverlapped) {
	(void)dwFlags;
	(void)qwSessionNonce;
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if (!pcbResultsBuffer) return ERROR_INVALID_PARAMETER;
	if (!m->Owns(hSession)) return ERROR_INVALID_HANDLE;
	// Ranked only, which the Ember UI hides until the registrant layout the game reads is known (XLIVE_API open
	// question 2). Until then: every member registers as its own machine (guess), so the two-call protocol works.
	std::vector<XUID> xuids = m->MemberXuids(hSession);
	auto need = [](size_t n) {
		return sizeof(XSESSION_REGISTRATION_RESULTS) + n * (sizeof(XSESSION_REGISTRANT) + sizeof(XUID));
	};
	DWORD ret;
	if (!pRegistrationResults || *pcbResultsBuffer < need(xuids.size())) {
		// Sized for a full room, as members may join before the second call.
		*pcbResultsBuffer = static_cast<DWORD>(need((std::max)(xuids.size(), static_cast<size_t>(kMaxMembers))));
		ret = kErrorInsufficientBuffer;
	} else {
		auto* registrants = reinterpret_cast<XSESSION_REGISTRANT*>(pRegistrationResults + 1);
		auto* users = reinterpret_cast<XUID*>(registrants + xuids.size());
		pRegistrationResults->wNumRegistrants = static_cast<DWORD>(xuids.size());
		pRegistrationResults->rgRegistrants = xuids.empty() ? nullptr : registrants;
		for (size_t i = 0; i < xuids.size(); ++i) {
			users[i] = xuids[i];
			registrants[i] = XSESSION_REGISTRANT{xuids[i], 1, 1, &users[i]};
		}
		ret = CompleteOverlapped(pXOverlapped, ERROR_SUCCESS);
	}
	m->log().Printf("XSessionArbitrationRegister registrants %u -> %u", static_cast<unsigned>(xuids.size()), ret);
	return ret;
}

} // namespace xlive::api
