// The content ordinals (package AUDIO, XLIVE_API §10a): the game's DLC loader, call for call as it runs at the title
// (Content.hxx), gets every licence pack of the install, each with a licence mask of all ones and its own folder:
//   - the enumeration lists the packs of the type asked, in folder order, and none without a valid content.xbx;
//   - XEnumerate finishes before it returns (997, then the items), and a second call says no more;
//   - the access handle writes the licence into the game's XLivePBufferAllocate buffer, every dword of it, and closes
//     with XCloseHandle; a buffer that is not one, or is too small, is refused;
//   - XLiveContentGetPath answers the package's folder, and refuses a buffer too small;
//   - no packs at all is ERROR_NO_MORE_FILES (the loader then carries on without DLC and shows no dialog);
//   - the enumerator the loader closes with Win32 CloseHandle is forgotten;
//   - the install on this PC, when it is here, lists its ten packs.
#include "Api.hxx"
#include "Content.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace xlive;

namespace {

std::wstring TempRoot() {
	wchar_t base[MAX_PATH];
	GetTempPathW(MAX_PATH, base);
	const std::wstring root = std::wstring(base) + L"sfxt-content-test-" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(root.c_str(), nullptr);
	return root;
}

// A content.xbx as XLAST writes it: UTF-16LE with a BOM, CRLF lines.
void WriteXbx(const std::wstring& folder, const std::wstring& body) {
	CreateDirectoryW(folder.c_str(), nullptr);
	const HANDLE f = CreateFileW((folder + L"\\content.xbx").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	CHECK(f != INVALID_HANDLE_VALUE);
	DWORD written = 0;
	const unsigned char bom[] = {0xFF, 0xFE};
	WriteFile(f, bom, 2, &written, nullptr);
	WriteFile(f, body.c_str(), static_cast<DWORD>(body.size() * sizeof(wchar_t)), &written, nullptr);
	CloseHandle(f);
}

std::wstring Xbx(const wchar_t* contentId, const wchar_t* type, const wchar_t* offering) {
	return std::wstring(L";\r\n; Xbox 360 Submission Metadata File\r\n;\r\n\r\n[All]\r\nPremium=Yes\r\nTitleID=0x43430FA5\r\n") +
		L"ContentPackageType=" + type + L"\r\nLicenseBits=0x00000000\r\nOfferingID=" + offering + L"\r\nContentID=" + contentId +
		L"\r\nDefaultDisplayName=\"All-in-One DLC Package\"\r\n\r\n[Other]\r\nContentID=00\r\n";
}

const wchar_t kIdA[] = L"FFEEDD1E5F5E23604F3FA3639395BAF7715CF300";
const wchar_t kIdB[] = L"ffeedd1e5f5e23604f3fa3639395baf7715cf301";
const wchar_t kIdC[] = L"0102030405060708090A0B0C0D0E0F1011121314";

struct Fixture {
	std::wstring root = TempRoot();
	Fixture() {
		WriteXbx(root + L"\\Pack_100-199", Xbx(kIdB, L"0x00000002", L"0x43430FA50ECF0991"));
		WriteXbx(root + L"\\Pack_000-099", Xbx(kIdA, L"0x00000002", L"0x43430FA50ECF0990"));
		WriteXbx(root + L"\\Theme", Xbx(kIdC, L"0x00000005", L"0x1"));
		WriteXbx(root + L"\\Broken", Xbx(L"FFEE", L"0x00000002", L"0x2"));   // no valid ContentID
		CreateDirectoryW((root + L"\\Empty").c_str(), nullptr);              // no content.xbx
		ContentStore::Process().SetRoot(root);
	}
};

// The loader's licence buffer (C 0x5CEF89: XLivePBufferAllocate(28)), filled with a pattern so a dword the licence
// leaves alone shows.
XLIVE_PROTECTED_BUFFER* LicenseBuffer(DWORD size = kLicenseInfoSize) {
	XLIVE_PROTECTED_BUFFER* buffer = nullptr;
	CHECK_EQ(api::XLivePBufferAllocate(size, &buffer), S_OK);
	for (DWORD at = 0; at + 4 <= size; at += 4) CHECK_EQ(api::XLivePBufferSetDWORD(buffer, at, 0xA5A5A5A5u), S_OK);
	return buffer;
}

XLIVE_CONTENT_RETRIEVAL_INFO GameRetrievalInfo() {
	XLIVE_CONTENT_RETRIEVAL_INFO info{};   // as C 0x5CED59 builds it
	info.dwContentAPIVersion = 1;
	info.dwRetrievalMask = 2;
	info.dwUserIndex = 0;
	info.dwContentType = 2;
	return info;
}

void FindsThePacksInFolderOrder(const Fixture& f) {
	const std::vector<ContentPackage> packs = FindContentPackages(f.root);
	CHECK_EQ(packs.size(), size_t{3});
	CHECK(packs[0].folder == f.root + L"\\Pack_000-099");
	CHECK(packs[1].folder == f.root + L"\\Pack_100-199");
	CHECK(packs[2].folder == f.root + L"\\Theme");
	CHECK_EQ(packs[0].contentId[0], BYTE{0xFF});
	CHECK_EQ(packs[0].contentId[19], BYTE{0x00});
	CHECK_EQ(packs[1].contentId[19], BYTE{0x01});
	CHECK_EQ(packs[0].contentType, DWORD{2});
	CHECK_EQ(packs[2].contentType, DWORD{5});
	CHECK_EQ(packs[1].offeringId, 0x43430FA50ECF0991ull);
}

void TheLoaderGetsEveryPackWithAllLicences(const Fixture& f) {
	XLIVE_CONTENT_RETRIEVAL_INFO info = GameRetrievalInfo();
	DWORD cb = 0;
	HANDLE en = nullptr;
	CHECK_EQ(api::XLiveContentCreateEnumerator(32, &info, &cb, &en), DWORD{ERROR_SUCCESS});
	CHECK_EQ(cb, DWORD{32 * sizeof(XLIVE_CONTENT_INFO)});   // the loader's 0x400-byte buffer
	CHECK(en != nullptr);

	std::vector<XLIVE_CONTENT_INFO> items(32);
	XOVERLAPPED ov{};
	ov.hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	CHECK_EQ(api::XEnumerate(en, items.data(), cb, nullptr, &ov), DWORD{ERROR_IO_PENDING});
	CHECK_EQ(WaitForSingleObject(ov.hEvent, 0), DWORD{WAIT_OBJECT_0});
	DWORD count = 0;
	CHECK_EQ(api::XGetOverlappedResult(&ov, &count, TRUE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(count, DWORD{2});   // the type-2 packs only
	CHECK_EQ(items[0].dwTitleID, kTitleId);
	CHECK_EQ(items[0].dwContentAPIVersion, DWORD{1});
	CHECK_EQ(items[0].dwContentType, DWORD{2});
	CHECK_EQ(items[1].abContentID[19], BYTE{0x01});
	CHECK_EQ(items[2].dwTitleID, DWORD{0});   // where the loader stops

	// A second call has nothing more.
	XOVERLAPPED again{};
	CHECK_EQ(api::XEnumerate(en, items.data(), cb, nullptr, &again), DWORD{ERROR_IO_PENDING});
	CHECK_EQ(api::XGetOverlappedResult(&again, &count, TRUE), DWORD{ERROR_NO_MORE_FILES});
	CHECK_EQ(static_cast<WORD>(api::XGetOverlappedExtendedError(&again)), WORD{ERROR_NO_MORE_FILES});

	for (int i = 0; i < 2; ++i) {
		XLIVE_PROTECTED_BUFFER* license = LicenseBuffer();
		HANDLE access = nullptr;
		CHECK_EQ(api::XLiveContentCreateAccessHandle(0, &items[i], 1, license, 0, &access, nullptr), S_OK);
		CHECK(access != nullptr);
		for (DWORD at = 0; at < kLicenseInfoSize; at += 4) {   // every dword of the 28-byte licence
			DWORD value = 1;
			CHECK_EQ(api::XLivePBufferGetDWORD(license, at, &value), S_OK);   // the loader's read, C 0x5CEFE5
			CHECK_EQ(value, at == kLicenseMaskOffset ? 0xFFFFFFFFu : 0u);
		}
		CHECK_EQ(api::XLivePBufferFree(license), S_OK);

		WCHAR path[0x104];
		DWORD cch = 0x104;
		CHECK_EQ(api::XLiveContentGetPath(0, &items[i], path, &cch), S_OK);
		const std::wstring want = f.root + (i ? L"\\Pack_100-199" : L"\\Pack_000-099");
		CHECK(want == path);
		CHECK_EQ(cch, static_cast<DWORD>(want.size() + 1));
		DWORD small = 4;
		CHECK_EQ(api::XLiveContentGetPath(0, &items[i], path, &small), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
		CHECK_EQ(small, static_cast<DWORD>(want.size() + 1));

		CHECK(api::XCloseHandle(access));
		CHECK(!ContentStore::Process().Owns(access));
	}
	// The loader closes its enumerator with Win32 CloseHandle (C 0x5CEE5B): Ember forgets it.
	CHECK(ContentStore::Process().IsEnumerator(en));
	CHECK(CloseHandle(en));
	CHECK(!ContentStore::Process().IsEnumerator(en));
	CloseHandle(ov.hEvent);
}

void AnUnknownPackageIsRefused() {
	XLIVE_CONTENT_INFO unknown{};
	unknown.dwTitleID = kTitleId;
	WCHAR path[64];
	DWORD cch = 64;
	CHECK(FAILED(api::XLiveContentGetPath(0, &unknown, path, &cch)));
	XLIVE_PROTECTED_BUFFER* license = LicenseBuffer();
	HANDLE access = nullptr;
	CHECK(FAILED(api::XLiveContentCreateAccessHandle(0, &unknown, 1, license, 0, &access, nullptr)));
	// Not a protected buffer, or one too small for the 28 bytes: refused rather than written past.
	const std::vector<ContentPackage> packs = ContentStore::Process().Packages();
	XLIVE_CONTENT_INFO known{};
	known.dwTitleID = kTitleId;
	std::memcpy(known.abContentID, packs[0].contentId.data(), kContentIdSize);
	DWORD notABuffer[16] = {};
	CHECK(FAILED(api::XLiveContentCreateAccessHandle(0, &known, 1, reinterpret_cast<XLIVE_PROTECTED_BUFFER*>(notABuffer),
		0, &access, nullptr)));
	XLIVE_PROTECTED_BUFFER* small = LicenseBuffer(24);
	CHECK(FAILED(api::XLiveContentCreateAccessHandle(0, &known, 1, small, 0, &access, nullptr)));
	CHECK(FAILED(api::XLiveContentCreateAccessHandle(0, &known, 1, license, 4, &access, nullptr)));
	CHECK_EQ(api::XLivePBufferFree(small), S_OK);
	CHECK_EQ(api::XLivePBufferFree(license), S_OK);
}

void NoPacksIsNoMoreFiles() {
	ContentStore::Process().SetRoot(TempRoot() + L"\\missing");
	XLIVE_CONTENT_RETRIEVAL_INFO info = GameRetrievalInfo();
	DWORD cb = 0;
	HANDLE en = nullptr;
	CHECK_EQ(api::XLiveContentCreateEnumerator(32, &info, &cb, &en), DWORD{ERROR_NO_MORE_FILES});
	CHECK(en == nullptr);
}

// The install the AUDIO runs used: the Community Fix v1.1 package keeps ten licence packs (VERSIONS.md, "DLC").
void TheInstallListsItsTenPacks() {
	const std::wstring install =
		L"D:\\GAMES\\Street Fighter X Tekken PC Fix v1.1\\Street Fighter X Tekken\\XLiveLessNess\\dlc\\43430FA5";
	if (GetFileAttributesW(install.c_str()) == INVALID_FILE_ATTRIBUTES) {
		std::printf("the install is not on this PC: its ten packs are not checked\n");
		return;
	}
	const std::vector<ContentPackage> packs = FindContentPackages(install);
	CHECK_EQ(packs.size(), size_t{10});
	for (size_t i = 0; i < packs.size(); ++i) {
		CHECK_EQ(packs[i].contentType, DWORD{2});
		CHECK_EQ(packs[i].contentId[19], static_cast<BYTE>(i));   // FFEEDD...CF300 ... CF309
		CHECK_EQ(packs[i].offeringId, 0x43430FA50ECF0990ull + i);
	}
}

} // namespace

int main() {
	const Fixture f;
	FindsThePacksInFolderOrder(f);
	TheLoaderGetsEveryPackWithAllLicences(f);
	AnUnknownPackageIsRefused();
	NoPacksIsNoMoreFiles();
	TheInstallListsItsTenPacks();
	return 0;
}
