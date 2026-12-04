// The sidecar's build table (Sfxt.hxx Build) and the RTTI name reader.
#include <cstring>

#include "Sfxt.hxx"

namespace sfxt {

namespace {

const Build kBuilds[] = {
	// Steam SFTK.exe (SteamStub 3.1) and the same file with SteamStub removed
	// (SFTK.dbg.exe a192450d..., unpacked 662b50cd...): one link, same addresses.
	{"Steam", 0x515E967B, 0x831140, 0x7A67F0, 0x8C2D90, 0xFC5810, 0x9FC6A0},
	// GFWL retail SFTK.exe as patched by the Fix v1.1 Community edition (fc1d9604...).
	{"Community Fix v1.1", 0x515E88D7, 0x82BF50, 0x7A5F80, 0x8BDBA0, 0xFBF610, 0x9F7F40},
};

} // namespace

const Build* g_build;

const Build* DetectBuild() {
	auto* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
	auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
	// System::Update's prologue, the same in every build; a packed exe's code is encrypted.
	static const BYTE kPrologue[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x1C};
	for (const Build& b : kBuilds) {
		if (b.linkTime == nt->FileHeader.TimeDateStamp && !memcmp(reinterpret_cast<void*>(Rebase(b.systemUpdate)), kPrologue, sizeof(kPrologue))) return &b;
	}
	return nullptr;
}

const char* ClassName(const void* object) {
	const BYTE* col = reinterpret_cast<const BYTE*>((*reinterpret_cast<void** const*>(object))[-1]);
	const BYTE* typeDescriptor = *reinterpret_cast<const BYTE* const*>(col + 12);
	return reinterpret_cast<const char*>(typeDescriptor + 8);
}

} // namespace sfxt
