#include "XliveRedirect.hxx"

#include <cstddef>
#include <cstring>
#include <vector>

namespace sfxt::launcher {
namespace {

constexpr size_t kMaxImportName = MAX_PATH;
constexpr uintptr_t kAllocationGranularity = 0x10000;
// How far past the image to look for a free page for the new name. RVAs are 32-bit and the loader adds them to the
// image base, so the name must sit above the base; the first free 64 KiB block after the image is the usual find.
constexpr uintptr_t kNameSearchSpan = 0x10000000;

bool Read(HANDLE process, uintptr_t at, void* out, size_t size) {
	SIZE_T done = 0;
	return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(at), out, size, &done) && done == size;
}

bool Write(HANDLE process, uintptr_t at, const void* bytes, size_t size) {
	DWORD old = 0;
	if (!VirtualProtectEx(process, reinterpret_cast<LPVOID>(at), size, PAGE_READWRITE, &old)) return false;
	SIZE_T done = 0;
	const bool ok = WriteProcessMemory(process, reinterpret_cast<LPVOID>(at), bytes, size, &done) && done == size;
	VirtualProtectEx(process, reinterpret_cast<LPVOID>(at), size, old, &old);
	return ok;
}

// The exe's image in the child: the first image mapping that is not a DLL, found the way Detours finds it (so it
// works wherever Detours' own injection does, Wine included). In a child that has not run, the only other image is
// ntdll.
bool FindExe(HANDLE process, uintptr_t& base, IMAGE_NT_HEADERS32& nt) {
	MEMORY_BASIC_INFORMATION mbi{};
	for (uintptr_t at = kAllocationGranularity; VirtualQueryEx(process, reinterpret_cast<LPCVOID>(at), &mbi, sizeof mbi);) {
		const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
		if (mbi.Type == MEM_IMAGE && mbi.BaseAddress == mbi.AllocationBase) {
			const uintptr_t candidate = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
			IMAGE_DOS_HEADER dos{};
			if (Read(process, candidate, &dos, sizeof dos) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
				Read(process, candidate + dos.e_lfanew, &nt, sizeof nt) && nt.Signature == IMAGE_NT_SIGNATURE &&
				nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC && !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL)) {
				base = candidate;
				return true;
			}
		}
		if (next <= at) break;
		at = next;
	}
	return false;
}

// An import descriptor's name. One read of the longest name covers nearly all of them; a name that ends near the end
// of its mapping (Detours' own descriptor names live in its allocation, not the image) is read a byte at a time.
// Unreadable is empty: such a descriptor is not the one looked for.
void ReadName(HANDLE process, uintptr_t at, char (&name)[kMaxImportName + 1]) {
	if (Read(process, at, name, kMaxImportName)) {
		name[kMaxImportName] = '\0';
		return;
	}
	size_t i = 0;
	while (i < kMaxImportName && Read(process, at + i, &name[i], 1) && name[i]) ++i;
	name[i] = '\0';
}

// The import loader reads names as ANSI. A path the ANSI code page cannot spell goes by its 8.3 form.
bool AnsiPath(const std::wstring& path, std::string& out) {
	auto convert = [&out](const std::wstring& wide) {
		BOOL lossy = FALSE;
		const int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.c_str(), -1, nullptr, 0, nullptr, &lossy);
		if (n <= 0 || lossy) return false;
		out.assign(static_cast<size_t>(n), '\0');
		WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.c_str(), -1, &out[0], n, nullptr, &lossy);
		out.pop_back();   // the NUL; it is written with the name
		return !lossy;
	};
	if (convert(path)) return true;
	wchar_t shortPath[MAX_PATH];
	const DWORD n = GetShortPathNameW(path.c_str(), shortPath, MAX_PATH);
	return n && n < MAX_PATH && convert(shortPath);
}

// A read-only page in the child, above the image, holding the name; its RVA from the image base.
bool PlaceName(HANDLE process, uintptr_t base, DWORD imageSize, const std::string& name, DWORD& rva) {
	const uintptr_t start = (base + imageSize + kAllocationGranularity - 1) & ~(kAllocationGranularity - 1);
	for (uintptr_t at = start; at - start < kNameSearchSpan && at > base; at += kAllocationGranularity) {
		void* page = VirtualAllocEx(process, reinterpret_cast<LPVOID>(at), name.size() + 1, MEM_RESERVE | MEM_COMMIT,
			PAGE_READWRITE);
		if (!page) continue;
		SIZE_T done = 0;
		DWORD old = 0;
		if (WriteProcessMemory(process, page, name.c_str(), name.size() + 1, &done) && done == name.size() + 1 &&
			VirtualProtectEx(process, page, name.size() + 1, PAGE_READONLY, &old)) {
			rva = static_cast<DWORD>(reinterpret_cast<uintptr_t>(page) - base);
			return true;
		}
		VirtualFreeEx(process, page, 0, MEM_RELEASE);
		return false;
	}
	return false;
}

} // namespace

bool RedirectImport(HANDLE process, const char* module, const std::wstring& path, std::wstring& error) {
	uintptr_t base = 0;
	IMAGE_NT_HEADERS32 nt{};
	if (!FindExe(process, base, nt)) {
		error = L"the game's image was not found in the new process";
		return false;
	}
	const IMAGE_DATA_DIRECTORY imports = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	std::vector<uintptr_t> matches;   // the Name field of each descriptor to rewrite
	for (uintptr_t at = base + imports.VirtualAddress;; at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
		IMAGE_IMPORT_DESCRIPTOR descriptor{};
		if (!imports.VirtualAddress || !Read(process, at, &descriptor, sizeof descriptor)) {
			error = L"the game's import table could not be read";
			return false;
		}
		if (!descriptor.Name && !descriptor.FirstThunk) break;
		char name[kMaxImportName + 1] = {};
		ReadName(process, base + descriptor.Name, name);
		if (!_stricmp(name, module)) matches.push_back(at + offsetof(IMAGE_IMPORT_DESCRIPTOR, Name));
	}
	if (matches.empty()) {
		error = L"the game does not import xlive.dll";
		return false;
	}
	std::string ansi;
	if (!AnsiPath(path, ansi)) {
		error = L"the path of xlive.dll cannot be passed to the loader: " + path;
		return false;
	}
	DWORD rva = 0;
	if (!PlaceName(process, base, nt.OptionalHeader.SizeOfImage, ansi, rva)) {
		error = L"no room for the new import name in the game's memory";
		return false;
	}
	for (uintptr_t field : matches) {
		if (!Write(process, field, &rva, sizeof rva)) {
			error = L"the game's import table could not be written";
			return false;
		}
	}
	return true;
}

} // namespace sfxt::launcher
