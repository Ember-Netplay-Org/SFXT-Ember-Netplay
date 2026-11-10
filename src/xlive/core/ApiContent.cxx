// The content ordinals (XLIVE_API §10a, package AUDIO) over the process's ContentStore (Content.hxx). Each logs its own
// line there; the user and title arguments are not read (one user, one title).
#include "Api.hxx"
#include "Content.hxx"

namespace xlive::api {

DWORD XLiveContentCreateEnumerator(DWORD cItems, XLIVE_CONTENT_RETRIEVAL_INFO* pContentRetrievalInfo,
	DWORD* pcbBuffer, HANDLE* phContent) {
	return ContentStore::Process().CreateEnumerator(cItems, pContentRetrievalInfo, pcbBuffer, phContent);
}

HRESULT XLiveContentCreateAccessHandle(DWORD dwTitleId, XLIVE_CONTENT_INFO* pContentInfo,
	DWORD dwLicenseInfoVersion, XLIVE_PROTECTED_BUFFER* pLicenseInfo, ULONG ulOffset, HANDLE* phAccess,
	PXOVERLAPPED pOverlapped) {
	(void)dwTitleId;   // the loader passes its user index here (C 0x5CEF9F); there is one title
	return ContentStore::Process().CreateAccessHandle(pContentInfo, dwLicenseInfoVersion, pLicenseInfo, ulOffset,
		phAccess, pOverlapped);
}

HRESULT XLiveContentGetPath(DWORD dwUserIndex, XLIVE_CONTENT_INFO* pContentInfo, WCHAR* pszPath, DWORD* pcchPath) {
	(void)dwUserIndex;
	return ContentStore::Process().GetPath(pContentInfo, pszPath, pcchPath);
}

} // namespace xlive::api
