// The xlive.dll this game runs on (RunningXlive.hxx).
#include "RunningXlive.hxx"

#include <windows.h>

#include "../xlive/include/EmberSidecar.hxx"
#include "../xlive/include/VersionResource.hxx"

namespace sfxt::running_xlive {

Xlive FromProductName(const std::wstring& product) {
	return product == ::xlive::sidecar::kProduct ? Xlive::Embers : Xlive::Games;
}

Xlive Running() {
	static const Xlive running = [] {
		wchar_t path[MAX_PATH];
		const HMODULE xlive = GetModuleHandleW(L"xlive.dll"); // the name the game imports it by, whichever file it is
		const DWORD length = xlive ? GetModuleFileNameW(xlive, path, MAX_PATH) : 0;
		if (!length || length >= MAX_PATH) return Xlive::Games;
		return FromProductName(::xlive::version_resource::Read(path, L"ProductName"));
	}();
	return running;
}

const char* Name(Xlive xlive) {
	return xlive == Xlive::Embers ? "ember" : "game";
}

} // namespace sfxt::running_xlive
