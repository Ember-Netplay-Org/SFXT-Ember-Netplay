// Content packages (Content.hxx): the folders of the player's install, read once, and the kernel handles the loader
// holds while it mounts them.
#include "Content.hxx"
#include "Context.hxx"
#include "Overlapped.hxx"
#include "PBuffer.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <iterator>

namespace xlive {
namespace {

std::wstring Trim(const std::wstring& s) {
	size_t b = 0, e = s.size();
	while (b < e && std::iswspace(s[b])) ++b;
	while (e > b && std::iswspace(s[e - 1])) --e;
	std::wstring out = s.substr(b, e - b);
	if (out.size() >= 2 && out.front() == L'"' && out.back() == L'"') out = out.substr(1, out.size() - 2);
	return out;
}

bool SameKey(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }

// The [All] section of a content.xbx: UTF-16LE with its BOM as XLAST writes it, else 8-bit text.
std::map<std::wstring, std::wstring> ReadXbx(const std::wstring& path) {
	std::map<std::wstring, std::wstring> keys;
	std::ifstream file(path, std::ios::binary);
	if (!file) return keys;
	const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	std::wstring text;
	if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE) {
		text.resize((bytes.size() - 2) / 2);
		std::memcpy(text.data(), bytes.data() + 2, text.size() * sizeof(wchar_t));
	} else {
		text.assign(bytes.begin(), bytes.end());
	}
	bool inAll = false;
	size_t at = 0;
	while (at < text.size()) {
		size_t end = text.find(L'\n', at);
		if (end == std::wstring::npos) end = text.size();
		const std::wstring line = Trim(text.substr(at, end - at));
		at = end + 1;
		if (line.empty() || line[0] == L';') continue;
		if (line[0] == L'[') {
			inAll = SameKey(line, L"[All]");
			continue;
		}
		const size_t eq = line.find(L'=');
		if (!inAll || eq == std::wstring::npos) continue;
		keys.emplace(Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)));
	}
	return keys;
}

const std::wstring* Key(const std::map<std::wstring, std::wstring>& keys, const wchar_t* name) {
	for (const auto& [key, value] : keys)
		if (SameKey(key, name)) return &value;
	return nullptr;
}

int HexDigit(wchar_t c) {
	if (c >= L'0' && c <= L'9') return c - L'0';
	if (c >= L'a' && c <= L'f') return c - L'a' + 10;
	if (c >= L'A' && c <= L'F') return c - L'A' + 10;
	return -1;
}

bool ParseContentId(const std::wstring& hex, std::array<BYTE, kContentIdSize>& id) {
	if (hex.size() != 2 * kContentIdSize) return false;
	for (size_t i = 0; i < kContentIdSize; ++i) {
		const int hi = HexDigit(hex[2 * i]), lo = HexDigit(hex[2 * i + 1]);
		if (hi < 0 || lo < 0) return false;
		id[i] = static_cast<BYTE>(hi << 4 | lo);
	}
	return true;
}

ULONGLONG ParseNumber(const std::wstring* text) { return text ? std::wcstoull(text->c_str(), nullptr, 0) : 0; }

void Logf(const char* format, ...) {
	Context* context = Context::Current();
	if (!context) return;
	char line[512];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof line, format, args);
	va_end(args);
	context->log.Printf("%s", line);
}

std::string Narrow(const std::wstring& s) {
	std::string out;
	for (wchar_t c : s) out += c < 0x80 ? static_cast<char>(c) : '?';
	return out;
}

// Whether two handles name one kernel object (Windows 10 1607 and Wine have it; without it every handle counts as live).
bool SameObject(HANDLE a, HANDLE b) {
	using CompareFn = BOOL(WINAPI*)(HANDLE, HANDLE);
	static const auto compare = reinterpret_cast<CompareFn>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "CompareObjectHandles"));
	return !compare || compare(a, b);
}

} // namespace

std::vector<ContentPackage> FindContentPackages(const std::wstring& dlcRoot) {
	std::vector<ContentPackage> packages;
	WIN32_FIND_DATAW found;
	const HANDLE find = FindFirstFileW((dlcRoot + L"\\*").c_str(), &found);
	if (find == INVALID_HANDLE_VALUE) return packages;
	do {
		if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || found.cFileName[0] == L'.') continue;
		ContentPackage package;
		package.folder = dlcRoot + L"\\" + found.cFileName;
		const auto keys = ReadXbx(package.folder + L"\\content.xbx");
		const std::wstring* id = Key(keys, L"ContentID");
		if (!id || !ParseContentId(*id, package.contentId)) continue;
		package.contentType = static_cast<DWORD>(ParseNumber(Key(keys, L"ContentPackageType")));
		package.offeringId = ParseNumber(Key(keys, L"OfferingID"));
		packages.push_back(std::move(package));
	} while (FindNextFileW(find, &found));
	FindClose(find);
	std::sort(packages.begin(), packages.end(), [](const ContentPackage& a, const ContentPackage& b) {
		return _wcsicmp(a.folder.c_str(), b.folder.c_str()) < 0;
	});
	return packages;
}

std::wstring InstalledContentRoot() {
	wchar_t exe[MAX_PATH];
	const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	if (!n || n >= MAX_PATH) return {};
	std::wstring dir(exe, n);
	dir.resize(dir.find_last_of(L"\\/") == std::wstring::npos ? 0 : dir.find_last_of(L"\\/"));
	wchar_t title[16];
	std::swprintf(title, std::size(title), L"%08X", kTitleId);
	// The install's XLiveLessNess\dlc, where the Community release keeps them and XLiveLessNess reads them. Only when it
	// lacks this title's packs, SFXT_DLC_DIR (the drop-in's and the launcher's <Ember folder>\dlc): where drop-ins up to
	// 1.0.0-beta.13 moved them, until Install-DropIn.ps1 moves them back.
	const std::wstring installed = dir + L"\\XLiveLessNess\\dlc\\" + title;
	if (GetFileAttributesW(installed.c_str()) != INVALID_FILE_ATTRIBUTES) return installed;
	wchar_t env[MAX_PATH];
	const DWORD e = GetEnvironmentVariableW(L"SFXT_DLC_DIR", env, MAX_PATH);
	if (e && e < MAX_PATH) {
		const std::wstring moved = std::wstring(env, e) + L"\\" + title;
		if (GetFileAttributesW(moved.c_str()) != INVALID_FILE_ATTRIBUTES) return moved;
	}
	return installed;
}

ContentStore& ContentStore::Process() {
	static ContentStore store;
	return store;
}

void ContentStore::SetRoot(const std::wstring& dlcRoot) {
	std::lock_guard<std::mutex> hold(lock_);
	root_ = dlcRoot;
	loaded_ = false;
}

HANDLE ContentStore::NewHandleLocked(HANDLE* dup) {
	*dup = nullptr;
	const HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (h && !DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), dup, 0, FALSE, DUPLICATE_SAME_ACCESS)) *dup = nullptr;
	return h;
}

void ContentStore::PruneLocked() {
	auto prune = [](auto& handles) {
		for (auto it = handles.begin(); it != handles.end();) {
			if (it->second.dup && !SameObject(it->first, it->second.dup)) {
				CloseHandle(it->second.dup);
				it = handles.erase(it);
			} else {
				++it;
			}
		}
	};
	prune(enumerators_);
	prune(access_);
}

void ContentStore::LoadLocked() {
	if (loaded_) return;
	loaded_ = true;
	if (root_.empty()) root_ = InstalledContentRoot();
	packages_ = FindContentPackages(root_);
	// A copy of the game without its XLiveLessNess\dlc\43430FA5 folder loads no DLC and the game says nothing
	// (XLIVE_API 10a): the log does.
	if (packages_.empty()) Logf("content: warning: no DLC packs in %s (DLC characters stay locked)", Narrow(root_).c_str());
	else Logf("content: %u packages in %s", static_cast<unsigned>(packages_.size()), Narrow(root_).c_str());
	for (const ContentPackage& p : packages_)
		Logf("content: package %s type %u offering 0x%016llx", Narrow(p.folder.substr(p.folder.find_last_of(L'\\') + 1)).c_str(),
			p.contentType, p.offeringId);
}

XLIVE_CONTENT_INFO ContentStore::InfoOf(const ContentPackage& package) {
	XLIVE_CONTENT_INFO info{};
	info.dwContentAPIVersion = 1;
	info.dwTitleID = kTitleId;
	info.dwContentType = package.contentType;
	std::copy(package.contentId.begin(), package.contentId.end(), info.abContentID);
	return info;
}

const ContentPackage* ContentStore::FindLocked(const XLIVE_CONTENT_INFO& info) {
	LoadLocked();
	for (const ContentPackage& p : packages_)
		if (std::equal(p.contentId.begin(), p.contentId.end(), info.abContentID)) return &p;
	return nullptr;
}

DWORD ContentStore::CreateEnumerator(DWORD cItems, const XLIVE_CONTENT_RETRIEVAL_INFO* info, DWORD* pcbBuffer,
	HANDLE* phEnum) {
	if (!info || !pcbBuffer || !phEnum || !cItems) return ERROR_INVALID_PARAMETER;
	std::lock_guard<std::mutex> hold(lock_);
	LoadLocked();
	Enumerator e;
	for (const ContentPackage& p : packages_)
		if (!info->dwContentType || p.contentType == info->dwContentType) e.items.push_back(InfoOf(p));
	DWORD ret = ERROR_SUCCESS;
	if (e.items.empty()) {
		ret = ERROR_NO_MORE_FILES;
	} else {
		PruneLocked();
		*phEnum = NewHandleLocked(&e.dup);
		if (!*phEnum) ret = GetLastError();
	}
	if (ret == ERROR_SUCCESS) {
		*pcbBuffer = cItems * static_cast<DWORD>(sizeof(XLIVE_CONTENT_INFO));
		enumerators_[*phEnum] = std::move(e);
	}
	Logf("XLiveContentCreateEnumerator items %u mask 0x%x type %u -> %u (%u packages)", cItems, info->dwRetrievalMask,
		info->dwContentType, ret, ret == ERROR_SUCCESS ? static_cast<unsigned>(enumerators_[*phEnum].items.size()) : 0u);
	return ret;
}

DWORD ContentStore::Enumerate(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned, PXOVERLAPPED ov) {
	std::lock_guard<std::mutex> hold(lock_);
	PruneLocked();
	auto it = enumerators_.find(hEnum);
	if (it == enumerators_.end()) return ERROR_INVALID_HANDLE;
	Enumerator& e = it->second;
	const size_t room = pvBuffer ? cbBuffer / sizeof(XLIVE_CONTENT_INFO) : 0;
	const size_t n = (std::min)(room, e.items.size() - e.next);
	DWORD ret = ERROR_SUCCESS;
	if (e.next == e.items.size()) ret = ERROR_NO_MORE_FILES;
	else if (!n) ret = kErrorInsufficientBuffer;
	else std::memcpy(pvBuffer, &e.items[e.next], n * sizeof(XLIVE_CONTENT_INFO));
	if (ret == ERROR_SUCCESS) e.next += n;
	const DWORD count = ret == ERROR_SUCCESS ? static_cast<DWORD>(n) : 0;
	if (pcItemsReturned) *pcItemsReturned = count;
	Logf("XEnumerate content %p items %u -> %u", hEnum, count, ret);
	return CompleteOverlapped(ov, ret, count, ret == ERROR_SUCCESS ? S_OK : HRESULT_FROM_WIN32(ret));
}

HRESULT ContentStore::CreateAccessHandle(const XLIVE_CONTENT_INFO* info, DWORD licenseVersion,
	XLIVE_PROTECTED_BUFFER* license, ULONG offset, HANDLE* phAccess, PXOVERLAPPED ov) {
	std::lock_guard<std::mutex> hold(lock_);
	HRESULT hr = S_OK;
	const ContentPackage* package = info ? FindLocked(*info) : nullptr;
	if (!info || !phAccess) hr = E_INVALIDARG;
	else if (!package) hr = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	else if (license && licenseVersion != kLicenseInfoVersion) hr = E_INVALIDARG;
	else if (DWORD size = 0; license && (!pbuffer::SizeOf(license, &size) || offset > size || size - offset < kLicenseInfoSize))
		hr = E_INVALIDARG;   // not a buffer of XLivePBufferAllocate's, or too small for the licence
	if (SUCCEEDED(hr) && license) {
		// Every field, so the licence does not depend on what the buffer held.
		for (ULONG at = 0; at < kLicenseInfoSize; at += sizeof(DWORD))
			pbuffer::SetDword(license, offset + at, at == kLicenseMaskOffset ? kLicenseMaskAll : 0);
	}
	if (SUCCEEDED(hr)) {
		PruneLocked();
		Access access{static_cast<size_t>(package - packages_.data())};
		*phAccess = NewHandleLocked(&access.dup);
		if (*phAccess) access_[*phAccess] = access;
		else hr = HRESULT_FROM_WIN32(GetLastError());
	}
	Logf("XLiveContentCreateAccessHandle %s license 0x%08x -> 0x%08x",
		package ? Narrow(package->folder.substr(package->folder.find_last_of(L'\\') + 1)).c_str() : "?", kLicenseMaskAll,
		static_cast<unsigned>(hr));
	// The loader passes no XOVERLAPPED; one given still finishes before the return (D11).
	CompleteOverlapped(ov, SUCCEEDED(hr) ? ERROR_SUCCESS : ERROR_FUNCTION_FAILED, 0, hr);
	return hr;
}

HRESULT ContentStore::GetPath(const XLIVE_CONTENT_INFO* info, WCHAR* pszPath, DWORD* pcchPath) {
	std::lock_guard<std::mutex> hold(lock_);
	HRESULT hr = S_OK;
	const ContentPackage* package = info ? FindLocked(*info) : nullptr;
	if (!info || !pcchPath) hr = E_INVALIDARG;
	else if (!package) hr = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	if (SUCCEEDED(hr)) {
		const DWORD need = static_cast<DWORD>(package->folder.size() + 1);
		if (!pszPath || *pcchPath < need) hr = HRESULT_FROM_WIN32(kErrorInsufficientBuffer);
		else std::memcpy(pszPath, package->folder.c_str(), need * sizeof(WCHAR));
		*pcchPath = need;
	}
	Logf("XLiveContentGetPath %s -> 0x%08x", package ? Narrow(package->folder).c_str() : "?", static_cast<unsigned>(hr));
	return hr;
}

bool ContentStore::IsEnumerator(HANDLE h) {
	std::lock_guard<std::mutex> hold(lock_);
	PruneLocked();
	return enumerators_.count(h) != 0;
}

bool ContentStore::Owns(HANDLE h) {
	std::lock_guard<std::mutex> hold(lock_);
	PruneLocked();
	return enumerators_.count(h) || access_.count(h);
}

bool ContentStore::Close(HANDLE h) {
	std::lock_guard<std::mutex> hold(lock_);
	PruneLocked();
	HANDLE dup = nullptr;
	if (auto e = enumerators_.find(h); e != enumerators_.end()) dup = e->second.dup, enumerators_.erase(e);
	else if (auto a = access_.find(h); a != access_.end()) dup = a->second.dup, access_.erase(a);
	else return false;
	if (dup) CloseHandle(dup);
	CloseHandle(h);
	return true;
}

std::vector<ContentPackage> ContentStore::Packages() {
	std::lock_guard<std::mutex> hold(lock_);
	LoadLocked();
	return packages_;
}

} // namespace xlive
