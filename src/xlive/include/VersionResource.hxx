#pragma once

// One string of a file's version resource ("ProductName", "ProductVersion": Ember's binaries carry ProductName
// "SFxT Ember" and their release as ProductVersion), read without loading the file's code; empty when it has none. The
// launcher, the drop-in and the sidecar read Ember's files by it. Header-only; its users link version.lib.

#include <windows.h>

#include <string>
#include <vector>

namespace xlive::version_resource {

inline std::wstring Read(const std::wstring& path, const wchar_t* name) {
	DWORD handle = 0;
	const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
	if (!size) return {};
	std::vector<BYTE> info(size);
	if (!GetFileVersionInfoW(path.c_str(), 0, size, info.data())) return {};
	struct Translation {
		WORD language, codePage;
	};
	Translation* translations = nullptr;
	UINT bytes = 0;
	std::vector<Translation> tried;
	if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes))
		tried.assign(translations, translations + bytes / sizeof(Translation));
	tried.push_back({0x0409, 0x04b0});
	for (const Translation& t : tried) {
		wchar_t query[96];
		swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%s", t.language, t.codePage, name);
		wchar_t* value = nullptr;
		UINT chars = 0;
		if (VerQueryValueW(info.data(), query, reinterpret_cast<void**>(&value), &chars) && value && chars) return value;
	}
	return {};
}

} // namespace xlive::version_resource
