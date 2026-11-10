// The game's content packages (package AUDIO, XLIVE_API §10a): the DLC licence packs, served from the player's own
// install as XLLN served them, so the DLC loader mounts them and every DLC character, costume and colour is unlocked
// (EMBER_PATCH.md, "DLC licences: everything unlocked for everyone").
//
// A package is a folder of <game>\XLiveLessNess\dlc\<title id>\ that holds a content.xbx (XLAST metadata, UTF-16 INI,
// section [All]): ContentID (20 bytes in hex), ContentPackageType and OfferingID. The Community Fix v1.1 install
// carries ten (Pack_000-099 ... Pack_900-999), each with Content\dlc_dat_99x.cfg granting every licence.
//
// The loader (CsSys::DownloadContentsWin32, Community 0x5CED00 / 0x5CEEA0, Hex-Rays) asks, in this order:
//   XUserGetSigninInfo(online XUID): 0 means no content at all (the compat stub's answer: no DLC, no dialog);
//   XLiveContentCreateEnumerator(32, type 2): 18 = none, any other failure shows ID_DLG_DLC_0001;
//   XEnumerate(..., XOVERLAPPED): must return 997, then XGetOverlappedResult and the 32-byte items;
//   per item: XLivePBufferAllocate(28), XLiveContentCreateAccessHandle(..., 1, buffer, 0, &h, NULL) == 0,
//   XLivePBufferGetDWORD(buffer, 0x18) = the licence mask (C 0x5CEFE5; XLLN answered 0xFFFFFFFF),
//   XLiveContentGetPath (cch 0x104 in), XLiveProtectedVerifyFile on each file (the compat stub's, S_OK),
//   then it mounts <path>\Content\ and reads dlc_dat_*.cfg there.
// The enumerator and access handles are real kernel objects: the loader closes the enumerator with Win32 CloseHandle
// (C 0x5CEE5B) and the access handle with XCloseHandle (5251).
#pragma once

#include "XliveTypes.hxx"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace xlive {

struct ContentPackage {
	std::wstring folder;                              // the package's folder, no trailing backslash
	std::array<BYTE, kContentIdSize> contentId{};     // content.xbx ContentID
	DWORD contentType = 0;                            // content.xbx ContentPackageType
	ULONGLONG offeringId = 0;                         // content.xbx OfferingID
};

// <dlcRoot>\*\content.xbx, sorted by folder name. A folder whose content.xbx has no valid ContentID is skipped.
std::vector<ContentPackage> FindContentPackages(const std::wstring& dlcRoot);

// <folder of the running exe>\XLiveLessNess\dlc\<title id in hex>: where the player's install keeps the packages.
std::wstring InstalledContentRoot();

// The licence every package grants (XLLN: "license mask 0xffffffff (no .LIC file, default)").
constexpr DWORD kLicenseMaskAll = 0xFFFFFFFF;
// XLiveContentCreateAccessHandle's licence info (version 1): 28 bytes, the mask at 0x18.
constexpr DWORD kLicenseInfoVersion = 1;
constexpr ULONG kLicenseInfoSize = 28;
constexpr ULONG kLicenseMaskOffset = 0x18;

// The compat stub's XLivePBufferSetDWORD (5021): the game allocates the licence buffer with the compat stub's 5016, so
// only the compat stub writes into it. XD fills it; a test points it at its own.
using PBufferSetDwordFn = HRESULT(__stdcall*)(XLIVE_PROTECTED_BUFFER* buffer, ULONG offset, DWORD value);

// Process-wide: one install, whichever Context a thread is on.
class ContentStore {
public:
	static ContentStore& Process();

	// The packages to serve. By default the installed ones (InstalledContentRoot), read at the first call that needs
	// them; tests set their own.
	void SetRoot(const std::wstring& dlcRoot);
	void SetPBufferWriter(PBufferSetDwordFn writer);

	// 5360. ERROR_NO_MORE_FILES when no package matches (the loader then goes on without DLC).
	DWORD CreateEnumerator(DWORD cItems, const XLIVE_CONTENT_RETRIEVAL_INFO* info, DWORD* pcbBuffer, HANDLE* phEnum);
	// 5256 for a handle IsEnumerator owns.
	DWORD Enumerate(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned, PXOVERLAPPED ov);
	// 5350.
	HRESULT CreateAccessHandle(const XLIVE_CONTENT_INFO* info, DWORD licenseVersion, XLIVE_PROTECTED_BUFFER* license,
		ULONG offset, HANDLE* phAccess, PXOVERLAPPED ov);
	// 5355. *pcchPath: the buffer's characters in, the path's (NUL included) out.
	HRESULT GetPath(const XLIVE_CONTENT_INFO* info, WCHAR* pszPath, DWORD* pcchPath);

	bool IsEnumerator(HANDLE h);
	bool Owns(HANDLE h);
	// 5251 for a handle Owns: closes the kernel object.
	bool Close(HANDLE h);

	// For logs and tests.
	std::vector<ContentPackage> Packages();

private:
	struct Enumerator {
		std::vector<XLIVE_CONTENT_INFO> items;
		size_t next = 0;
		HANDLE dup = nullptr;   // our own reference to the object behind the game's handle
	};
	struct Access {
		size_t package = 0;
		HANDLE dup = nullptr;
	};

	// The loader closes its enumerator with Win32 CloseHandle, which Ember never sees, and Windows may hand the value
	// out again: an entry whose handle no longer names the object it was made for is dropped.
	void PruneLocked();
	HANDLE NewHandleLocked(HANDLE* dup);
	void LoadLocked();
	const ContentPackage* FindLocked(const XLIVE_CONTENT_INFO& info);
	static XLIVE_CONTENT_INFO InfoOf(const ContentPackage& package);

	mutable std::mutex lock_;
	bool loaded_ = false;
	std::wstring root_;
	std::vector<ContentPackage> packages_;
	PBufferSetDwordFn writer_ = nullptr;
	std::map<HANDLE, Enumerator> enumerators_;
	std::map<HANDLE, Access> access_;
};

} // namespace xlive
