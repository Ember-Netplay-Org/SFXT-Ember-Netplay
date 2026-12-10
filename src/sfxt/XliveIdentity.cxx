// The xlive.dll this game runs on (XliveIdentity.hxx).
#include "XliveIdentity.hxx"

#include <windows.h>

#include "LeftOvers.hxx"
#include "../xlive/include/VersionResource.hxx"

namespace sfxt::xlive_identity {

Xlive FromProductName(const std::wstring& product) {
	return product == leftovers::kProduct ? Xlive::Embers : Xlive::Games;
}

Xlive Running() {
	static const Xlive running = [] {
		wchar_t path[MAX_PATH];
		const HMODULE xlive = GetModuleHandleW(leftovers::kXlive);
		const DWORD length = xlive ? GetModuleFileNameW(xlive, path, MAX_PATH) : 0;
		if (!length || length >= MAX_PATH) return Xlive::Games;
		return FromProductName(::xlive::version_resource::Read(path, L"ProductName"));
	}();
	return running;
}

const char* Name(Xlive xlive) {
	return xlive == Xlive::Embers ? "ember" : "game";
}

} // namespace sfxt::xlive_identity
