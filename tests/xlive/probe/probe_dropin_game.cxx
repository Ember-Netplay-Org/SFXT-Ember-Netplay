// A stand-in for SFTK.exe in the drop-in tests (tests/xlive/dropin_start_test.cxx): it imports xlive.dll by ordinal
// only (6001, EmberNet_Version in Ember's; the decoy's import library, as SfxtProbeGame), and its entry point is its
// own (ProbeEntry, /ENTRY), which looks for the sidecar before anything else runs, the C runtime's start included.
//   SfxtProbeDropInGame.exe <report file>
// The report, one "key value" per line:
//   entry 1      SfxtSidecar.dll was loaded when the entry point ran
//   sidecar 1    it is loaded now
//   seen <text>  what the sidecar saw in its DllMain (SfxtProbeSidecar: PROBE_SIDECAR_SEEN)
//   restored 1   the entry point's first bytes are the exe file's again
// Exit code: EmberNet_Version() (1 with Ember's xlive.dll), 100 when the report cannot be written.
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <vector>

extern "C" __declspec(dllimport) int __cdecl ProbeVersion(void);   // ordinal 6001
extern "C" int __cdecl wmainCRTStartup(void*);

namespace {

bool g_sidecarAtEntry;

// The exe file's bytes at the entry point (no relocation: linked /FIXED), to compare with the running image's.
bool EntryRestored() {
	auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
	const DWORD rva = nt->OptionalHeader.AddressOfEntryPoint;
	const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
	DWORD offset = 0;
	for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
		if (rva >= section->VirtualAddress && rva < section->VirtualAddress + section->Misc.VirtualSize)
			offset = rva - section->VirtualAddress + section->PointerToRawData;
	wchar_t self[MAX_PATH];
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	FILE* file = _wfopen(self, L"rb");
	if (!file || !offset) return false;
	uint8_t bytes[5] = {};
	const bool read = !fseek(file, static_cast<long>(offset), SEEK_SET) && fread(bytes, 1, sizeof bytes, file) == sizeof bytes;
	fclose(file);
	return read && !std::memcmp(bytes, base + rva, sizeof bytes);
}

} // namespace

extern "C" int __cdecl ProbeEntry(void* peb) {
	g_sidecarAtEntry = GetModuleHandleW(L"SfxtSidecar.dll") != nullptr;
	return wmainCRTStartup(peb);
}

int wmain(int argc, wchar_t** argv) {
	const int version = ProbeVersion();
	if (argc < 2) return version;
	FILE* report = _wfopen(argv[1], L"w");
	if (!report) return 100;
	wchar_t seen[2048] = {};
	GetEnvironmentVariableW(L"PROBE_SIDECAR_SEEN", seen, 2048);
	std::fwprintf(report, L"entry %d\nsidecar %d\nseen %s\nrestored %d\n", g_sidecarAtEntry ? 1 : 0,
		GetModuleHandleW(L"SfxtSidecar.dll") ? 1 : 0, seen, EntryRestored() ? 1 : 0);
	std::fclose(report);
	return version;
}
