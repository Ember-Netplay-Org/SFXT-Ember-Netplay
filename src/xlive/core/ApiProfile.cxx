// The offline ordinals that hold the player's data (Offline.hxx, XLIVE_API §10b): protected buffers, protected data
// and profile settings. Game addresses are Community Fix v1.1 SFTK.exe fc1d9604 (Hex-Rays, fix11.i64).
#include "Api.hxx"
#include "Offline.hxx"
#include "Overlapped.hxx"
#include "PBuffer.hxx"

#include <cstring>

namespace xlive::api {

// --- Protected buffers (PBuffer.hxx). Called often (the DLC flags); no log lines. ---

HRESULT XLivePBufferAllocate(DWORD dwSize, XLIVE_PROTECTED_BUFFER** pxebBuffer) {
	return pbuffer::Allocate(dwSize, pxebBuffer);
}

HRESULT XLivePBufferFree(XLIVE_PROTECTED_BUFFER* xebBuffer) { return pbuffer::Free(xebBuffer); }

HRESULT XLivePBufferGetByte(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE* pucValue) {
	return pbuffer::GetByte(xebBuffer, dwOffset, pucValue);
}

HRESULT XLivePBufferSetByte(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE ucValue) {
	return pbuffer::SetByte(xebBuffer, dwOffset, ucValue);
}

HRESULT XLivePBufferGetDWORD(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, DWORD* pdwValue) {
	return pbuffer::GetDword(xebBuffer, dwOffset, pdwValue);
}

HRESULT XLivePBufferSetDWORD(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, DWORD dwValue) {
	return pbuffer::SetDword(xebBuffer, dwOffset, dwValue);
}

HRESULT XLivePBufferGetByteArray(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, BYTE* pbValues, DWORD dwSize) {
	return pbuffer::GetBytes(xebBuffer, dwOffset, pbValues, dwSize);
}

HRESULT XLivePBufferSetByteArray(XLIVE_PROTECTED_BUFFER* xebBuffer, DWORD dwOffset, const BYTE* pbValues, DWORD dwSize) {
	return pbuffer::SetBytes(xebBuffer, dwOffset, pbValues, dwSize);
}

// --- Protected data: the save envelope (SAVES.md §1a). ---
// Every save file is [u32 size][size bytes][4 protected bytes], the protected bytes being the CRC-32 of the data
// through XLiveProtectData (C 0x5CBDE0). Loading (C 0x5CBEE0) unprotects them, needs exactly 4 bytes back and the CRC to
// match, and rejects the file when XLiveQueryProtectedDataInformation reports flag 1 while the online XUID is nonzero.
// The stub, XLLN and Ember all protect by copying, so every save any of them wrote loads under the others.

HRESULT XLiveProtectData(const BYTE* pabDataToProtect, DWORD dwSizeOfDataToProtect, BYTE* pabProtectedData,
	DWORD* pdwSizeOfProtectedData, HANDLE hProtectedData) {
	(void)hProtectedData;
	if (!pdwSizeOfProtectedData || (dwSizeOfDataToProtect && !pabDataToProtect)) return E_POINTER;
	// The size question (no output) and a buffer too small: the size, and HRESULT_FROM_WIN32(122) as XLLN and GFWL
	// answer. The stub said S_OK to the question and copied past a short buffer; the game ignores the question's result
	// and always passes the size it was told (C 0x5CBDE0).
	const bool fits = pabProtectedData && *pdwSizeOfProtectedData >= dwSizeOfDataToProtect;
	if (fits && dwSizeOfDataToProtect) std::memcpy(pabProtectedData, pabDataToProtect, dwSizeOfDataToProtect);
	*pdwSizeOfProtectedData = dwSizeOfDataToProtect;
	offline::LogFirst(5034, "XLiveProtectData size %u -> 0x%08x", dwSizeOfDataToProtect,
		static_cast<unsigned>(fits ? S_OK : HRESULT_FROM_WIN32(kErrorInsufficientBuffer)));
	return fits ? S_OK : HRESULT_FROM_WIN32(kErrorInsufficientBuffer);
}

HRESULT XLiveUnprotectData(const BYTE* pabProtectedData, DWORD dwSizeOfProtectedData, BYTE* pabData,
	DWORD* pdwSizeOfData, HANDLE* phProtectedData) {
	// As the stub: both out pointers are required (E_FAIL), and the context comes back whatever the data.
	if (!pdwSizeOfData || !phProtectedData) return E_FAIL;
	if (dwSizeOfProtectedData && !pabProtectedData) return E_POINTER;
	*phProtectedData = offline::ProtectedDataContext();
	// The whole blob comes back. The stub cut it to 12 bytes; the loader rejects anything but 4 either way, so a blob it
	// could tell apart (over 12 bytes) is refused by both.
	const bool fits = pabData && *pdwSizeOfData >= dwSizeOfProtectedData;
	if (fits && dwSizeOfProtectedData) std::memcpy(pabData, pabProtectedData, dwSizeOfProtectedData);
	*pdwSizeOfData = dwSizeOfProtectedData;
	offline::LogFirst(5035, "XLiveUnprotectData size %u -> 0x%08x", dwSizeOfProtectedData,
		static_cast<unsigned>(fits ? S_OK : HRESULT_FROM_WIN32(kErrorInsufficientBuffer)));
	return fits ? S_OK : HRESULT_FROM_WIN32(kErrorInsufficientBuffer);
}

HRESULT XLiveCreateProtectedDataContext(XLIVE_PROTECTED_DATA_INFORMATION* pProtectedDataInfo, HANDLE* phProtectedData) {
	if (!phProtectedData) return E_POINTER;
	*phProtectedData = offline::ProtectedDataContext();
	offline::LogFirst(5036, "XLiveCreateProtectedDataContext flags 0x%x -> 0",
		pProtectedDataInfo ? static_cast<unsigned>(pProtectedDataInfo->dwFlags) : 0u);
	return S_OK;
}

HRESULT XLiveQueryProtectedDataInformation(HANDLE hProtectedData, XLIVE_PROTECTED_DATA_INFORMATION* pProtectedDataInfo) {
	(void)hProtectedData;
	// Flags 0, always: flag 1 with Ember's nonzero online XUID would make the loader refuse every save (C 0x5CBEE0).
	// The stub wrote nothing; the loader zeroes the field first, so the game reads the same 0.
	if (pProtectedDataInfo && pProtectedDataInfo->cbSize >= sizeof *pProtectedDataInfo) pProtectedDataInfo->dwFlags = 0;
	offline::LogFirst(5037, "XLiveQueryProtectedDataInformation -> 0 (flags 0)");
	return S_OK;
}

HRESULT XLiveCloseProtectedDataContext(HANDLE hProtectedData) {
	(void)hProtectedData;
	return S_OK;
}

// Every file of a content package (C 0x5CEEA0): Ember serves the player's own packs, which are not signed.
HRESULT XLiveProtectedVerifyFile(HANDLE hContentAccess, void* pvReserved, LPCWSTR pszFilePath) {
	(void)hContentAccess;
	(void)pvReserved;
	(void)pszFilePath;
	offline::LogFirst(5349, "XLiveProtectedVerifyFile -> 0");
	return S_OK;
}

// --- Profile settings ---
// The game reads one setting, the region 0x10040005 (C 0x7A86E0): the size first (*pcb 0, no buffer), then the
// settings, from which it takes the first one's nData and maps it through its region table; 0 is not in it, so the
// region is 0 on every peer, as under the stub and under XLLN (its file was missing, XLIVE_API §11). Nothing is stored:
// the game never writes a profile setting (5337 is not imported).
//
// The stub answered a fixed 2 KB and 2040 zeroed "settings"; Ember answers the settings asked for, each with its id and
// a zero of its type. The value the game reads is the same 0.
DWORD XUserReadProfileSettings(DWORD dwTitleId, DWORD dwUserIndex, DWORD dwNumSettingIds, const DWORD* pdwSettingIds,
	DWORD* pcbResults, XUSER_READ_PROFILE_SETTING_RESULT* pResults, PXOVERLAPPED pXOverlapped) {
	(void)dwTitleId;
	if (!pcbResults || (dwNumSettingIds && !pdwSettingIds) || dwNumSettingIds > 0x10000) return ERROR_INVALID_PARAMETER;
	const DWORD need = static_cast<DWORD>(sizeof(XUSER_READ_PROFILE_SETTING_RESULT) +
		dwNumSettingIds * sizeof(XUSER_PROFILE_SETTING));
	if (!pResults || *pcbResults < need) {
		*pcbResults = need;
		offline::LogFirst(5331, "XUserReadProfileSettings %u settings, size %u -> 122", dwNumSettingIds, need);
		return kErrorInsufficientBuffer;
	}
	std::memset(pResults, 0, need);
	auto* settings = reinterpret_cast<XUSER_PROFILE_SETTING*>(pResults + 1);
	pResults->dwSettingsLen = dwNumSettingIds;
	pResults->pSettings = settings;
	for (DWORD i = 0; i < dwNumSettingIds; ++i) {
		settings[i].source = offline::kSourceDefault;
		settings[i].user.dwUserIndex = dwUserIndex;
		settings[i].dwSettingId = pdwSettingIds[i];
		settings[i].data.type = offline::SettingType(pdwSettingIds[i]);
	}
	*pcbResults = need;
	// The region reader passes no XOVERLAPPED; one given still finishes before the return (D11).
	const DWORD ret = CompleteOverlapped(pXOverlapped, ERROR_SUCCESS, dwNumSettingIds);
	offline::LogFirst(-5331, "XUserReadProfileSettings %u settings (first 0x%08x) -> %u", dwNumSettingIds,
		dwNumSettingIds ? static_cast<unsigned>(pdwSettingIds[0]) : 0u, ret);
	return ret;
}

} // namespace xlive::api
