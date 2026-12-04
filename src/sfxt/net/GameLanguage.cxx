// Where SFTK.exe reads its language from (GameLanguage.hxx).
#include "GameLanguage.hxx"

#include <windows.h>

#include <cstdio>

#include "VoiceLanguage.hxx"

namespace sfxt::net {

LanguageSources ReadLanguageSources(const std::wstring& game) {
	LanguageSources sources;
	if (FILE* f = _wfopen((game + L"\\" + kLanguageFile).c_str(), L"rb")) {
		char cfg[4] = {};
		if (fread(cfg, 1, 3, f) == 3) sources.cfg = cfg;
		fclose(f);
	}
	HKEY key = nullptr;
	if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\CAPCOM\\Street Fighter X Tekken", 0, KEY_QUERY_VALUE, &key)) {
		char registry[256] = {};
		DWORD type = 0, size = sizeof registry - 1;
		if (!RegQueryValueExA(key, "Language", nullptr, &type, reinterpret_cast<BYTE*>(registry), &size)) sources.registry = registry;
		RegCloseKey(key);
	}
	return sources;
}

} // namespace sfxt::net
