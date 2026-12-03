// SfxtXliveExports: Ember's built xlive.dll exports what the game imports, as Ordinals.inc says (BUILD_PLAN §3 XD).
//   - exactly the 114 ordinals of the table, nothing else (the game's online mode is gone: no EmberNet exports);
//   - no row is a forwarder (BUILD_PLAN D23): every one is code in xlive.dll, read from the export directory;
//   - the seven exports whose cleanup the compat stub got wrong, the 40 offline ordinals COMPAT took over from it
//     (§10b), the boot calls and the not-available group pop exactly their arguments: called through a raw __stdcall
//     pointer, ESP is where it was (checked in inline asm, so the compiler cannot repair it);
//   - the not-available group (class N in Ordinals.inc: the network and LIVE services, ApiNotAvailable.cxx) is
//     exactly the ordinals listed below, and each answers its documented code to a call with no arguments.
#include "XliveTypes.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>

namespace {

struct Row {
	const char* name;
	unsigned argBytes;
	char cls;   // Ordinals.inc: I, S or N
};

// The not-available group and what each answers to a call with no arguments (ApiNotAvailable.cxx): the compat stub's
// success for the calls that hold nothing (63, 65, 72), WSAEINVAL for an address no peer has, LOST for a connection,
// WSAENETDOWN for the network, SOCKET_ERROR and INVALID_SOCKET for the sockets, ERROR_NOT_LOGGED_ON for every LIVE
// service, and the stub's ERROR_INVALID_FUNCTION for the invite nobody accepted.
struct Answer {
	unsigned ordinal;
	DWORD result;
};
constexpr DWORD kSocketError = static_cast<DWORD>(SOCKET_ERROR);
constexpr DWORD kNoSocket = static_cast<DWORD>(INVALID_SOCKET);
const Answer kNotAvailable[] = {
	{3, kNoSocket}, {4, kSocketError}, {6, kSocketError}, {7, kSocketError}, {8, kSocketError}, {10, kSocketError},
	{11, kSocketError}, {12, kSocketError}, {13, kSocketError}, {14, kNoSocket}, {15, kSocketError}, {18, kSocketError},
	{20, kSocketError}, {22, kSocketError}, {24, kSocketError}, {27, WSAENETDOWN},
	{57, WSAEINVAL}, {60, WSAEINVAL}, {63, 0}, {65, 0}, {66, xlive::kConnectLost}, {69, WSAENETDOWN}, {70, WSAENETDOWN},
	{71, WSAENETDOWN}, {72, 0},
	{5300, ERROR_NOT_LOGGED_ON}, {5315, ERROR_INVALID_FUNCTION}, {5317, ERROR_NOT_LOGGED_ON}, {5318, ERROR_NOT_LOGGED_ON},
	{5319, ERROR_NOT_LOGGED_ON}, {5320, ERROR_NOT_LOGGED_ON}, {5322, ERROR_NOT_LOGGED_ON}, {5323, ERROR_NOT_LOGGED_ON},
	{5325, ERROR_NOT_LOGGED_ON}, {5326, ERROR_NOT_LOGGED_ON}, {5327, ERROR_NOT_LOGGED_ON}, {5330, ERROR_NOT_LOGGED_ON},
	{5332, ERROR_NOT_LOGGED_ON}, {5333, ERROR_NOT_LOGGED_ON}, {5336, ERROR_NOT_LOGGED_ON}, {5377, ERROR_NOT_LOGGED_ON},
};

// The calls the game makes at boot, which succeed (nonzero for 73 and 75: 0 is PENDING and the game asks again).
const unsigned kBoot[] = {1, 2, 51, 52, 73, 75};

// The ordinals the compat stub answered before COMPAT (XLIVE_API §10b), every one safe to call with zero arguments.
const unsigned kOffline[] = {38, 40, 5002, 5003, 5007, 5008, 5016, 5017, 5018, 5019, 5020, 5021, 5030, 5034, 5035, 5036,
	5037, 5038, 5206, 5215, 5216, 5252, 5260, 5264, 5275, 5278, 5280, 5281, 5284, 5286, 5294, 5295, 5312, 5314, 5331, 5349,
	5365, 5367, 5372, 5376};

const std::map<unsigned, Row>& Table() {
	static const std::map<unsigned, Row> table = [] {
		std::map<unsigned, Row> rows;
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) rows[ord] = Row{#Name, argBytes, #cls[0]};
#include "Ordinals.inc"
#undef XLIVE_ORDINAL
		return rows;
	}();
	return table;
}

template <typename T>
const T* At(HMODULE module, DWORD rva) {
	return reinterpret_cast<const T*>(reinterpret_cast<const BYTE*>(module) + rva);
}

struct Export {
	DWORD rva = 0;
	std::string name;        // empty when exported by ordinal only
	std::string forwardTo;   // the forwarder string, empty for code
};

std::map<unsigned, Export> ReadExports(HMODULE module) {
	const auto* dos = At<IMAGE_DOS_HEADER>(module, 0);
	const auto* nt = At<IMAGE_NT_HEADERS32>(module, dos->e_lfanew);
	const IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
	CHECK(dir.VirtualAddress != 0);
	const auto* exports = At<IMAGE_EXPORT_DIRECTORY>(module, dir.VirtualAddress);
	const DWORD* functions = At<DWORD>(module, exports->AddressOfFunctions);
	const DWORD* names = At<DWORD>(module, exports->AddressOfNames);
	const WORD* nameOrdinals = At<WORD>(module, exports->AddressOfNameOrdinals);
	std::map<unsigned, Export> out;
	for (DWORD i = 0; i < exports->NumberOfFunctions; ++i) {
		if (!functions[i]) continue;   // a hole in the ordinal range
		Export e;
		e.rva = functions[i];
		// A forwarder's "address" is its string, inside the export directory (PE format).
		if (e.rva >= dir.VirtualAddress && e.rva < dir.VirtualAddress + dir.Size) e.forwardTo = At<char>(module, e.rva);
		out[exports->Base + i] = e;
	}
	for (DWORD i = 0; i < exports->NumberOfNames; ++i) out[exports->Base + nameOrdinals[i]].name = At<char>(module, names[i]);
	return out;
}

// Calls fn as __stdcall with count DWORD arguments and returns how far ESP moved over the call: 0 when the callee
// popped exactly what was pushed. EAX goes to *result.
int EspDrift(const void* fn, const DWORD* args, int count, DWORD* result = nullptr) {
	int drift = 0;
	__asm {
		mov esi, args
		mov ecx, count
		mov edi, esp
		lea eax, [esi + ecx * 4]
	push_next:
		test ecx, ecx
		jz call_it
		sub eax, 4
		push dword ptr [eax]
		dec ecx
		jmp push_next
	call_it:
		call fn
		mov ecx, result
		test ecx, ecx
		jz skip_result
		mov dword ptr [ecx], eax
	skip_result:
		mov eax, esp
		sub eax, edi
		mov drift, eax
		mov esp, edi
	}
	return drift;
}

void CheckTable(HMODULE module) {
	const std::map<unsigned, Export> exports = ReadExports(module);
	for (const auto& [ordinal, e] : exports) {
		auto row = Table().find(ordinal);
		if (row == Table().end()) {
			std::fprintf(stderr, "unexpected export ordinal %u (%s)\n", ordinal, e.name.c_str());
			CHECK(false);
		}
		CHECK_EQ(e.name, std::string(row->second.name));
		if (!e.forwardTo.empty()) std::fprintf(stderr, "ordinal %u forwards to %s\n", ordinal, e.forwardTo.c_str());
		CHECK(e.forwardTo.empty());
		CHECK(GetProcAddress(module, MAKEINTRESOURCEA(ordinal)) != nullptr);
	}
	CHECK_EQ(exports.size(), Table().size());
	CHECK_EQ(Table().size(), size_t{114});
	for (const auto& [ordinal, row] : Table()) CHECK(exports.count(ordinal));
}

void CheckStack(HMODULE module) {
	auto fn = [module](unsigned ordinal) {
		const void* f = reinterpret_cast<const void*>(GetProcAddress(module, MAKEINTRESOURCEA(ordinal)));
		CHECK(f != nullptr);
		return f;
	};
	auto argDwords = [](unsigned ordinal) { return static_cast<int>(Table().at(ordinal).argBytes / 4); };

	char text[32] = {};
	const DWORD inAddrToString[] = {0x0100007F, reinterpret_cast<DWORD>(text), sizeof text};   // 62
	CHECK_EQ(argDwords(62), 3);
	CHECK_EQ(EspDrift(fn(62), inAddrToString, 3), 0);
	CHECK_EQ(std::string(text), "127.0.0.1");

	fd_set set{};
	set.fd_count = 1;
	set.fd_array[0] = 42;
	const DWORD fdIsSet[] = {42, reinterpret_cast<DWORD>(&set)};   // 34
	CHECK_EQ(argDwords(34), 2);
	CHECK_EQ(EspDrift(fn(34), fdIsSet, 2), 0);

	WCHAR path[64] = {};
	DWORD pathLength = 64;
	const wchar_t* item = L"sftk.xoc";
	// 5309: XUID (two DWORDs), facility, info, info size, item, path, length.
	const DWORD buildPath[] = {0x1000, 0x0009, 2, 0, 0, reinterpret_cast<DWORD>(item), reinterpret_cast<DWORD>(path),
		reinterpret_cast<DWORD>(&pathLength)};
	CHECK_EQ(argDwords(5309), 8);
	CHECK_EQ(EspDrift(fn(5309), buildPath, 8), 0);
	CHECK(std::wcsstr(path, L"sftk.xoc") != nullptr);

	const DWORD findUsers[7] = {};   // 5377: XUID (two DWORDs) and five more, all empty
	CHECK_EQ(argDwords(5377), 7);
	CHECK_EQ(EspDrift(fn(5377), findUsers, 7), 0);
	const DWORD estimateRank[5] = {};   // 5346
	CHECK_EQ(argDwords(5346), 5);
	CHECK_EQ(EspDrift(fn(5346), estimateRank, 5), 0);
	const DWORD messageBox[9] = {};   // 5266
	CHECK_EQ(argDwords(5266), 9);
	CHECK_EQ(EspDrift(fn(5266), messageBox, 9), 0);

	// The offline ordinals: 5376's stub popped none of its six; every one of them now pops what the table says.
	const DWORD zeros[16] = {};
	CHECK_EQ(argDwords(5376), 6);
	for (unsigned ordinal : kOffline) {
		CHECK(argDwords(ordinal) <= 16);
		const int drift = EspDrift(fn(ordinal), zeros, argDwords(ordinal));
		if (drift) std::fprintf(stderr, "ordinal %u: ESP moved by %d\n", ordinal, drift);
		CHECK_EQ(drift, 0);
	}
	CHECK_EQ(std::size(kOffline), size_t{40});

	// The boot calls, called with nothing (the game's own calls pass buffers, and the exports tolerate none).
	for (unsigned ordinal : kBoot) {
		DWORD result = 0;
		CHECK_EQ(EspDrift(fn(ordinal), zeros, argDwords(ordinal), &result), 0);
		if (ordinal == 73 || ordinal == 75) CHECK(result != 0);   // never PENDING
		else CHECK_EQ(result, DWORD{0});
	}
}

// The not-available group is the class N rows of the table and no others, and each answers what kNotAvailable says to a
// call with no arguments, popping what it was given.
void CheckNotAvailable(HMODULE module) {
	std::set<unsigned> classN;
	for (const auto& [ordinal, row] : Table())
		if (row.cls == 'N') classN.insert(ordinal);
	std::set<unsigned> listed;
	for (const Answer& answer : kNotAvailable) CHECK(listed.insert(answer.ordinal).second);
	CHECK(listed == classN);

	const DWORD zeros[16] = {};
	for (const Answer& answer : kNotAvailable) {
		const unsigned words = Table().at(answer.ordinal).argBytes / 4;
		CHECK(words <= 16);
		const void* fn = reinterpret_cast<const void*>(GetProcAddress(module, MAKEINTRESOURCEA(answer.ordinal)));
		CHECK(fn != nullptr);
		DWORD result = 0xDEADBEEF;
		const int drift = EspDrift(fn, zeros, static_cast<int>(words), &result);
		if (drift || result != answer.result)
			std::fprintf(stderr, "ordinal %u (%s): ESP moved by %d, answered 0x%08x, wanted 0x%08x\n", answer.ordinal,
				Table().at(answer.ordinal).name, drift, result, answer.result);
		CHECK_EQ(drift, 0);
		CHECK_EQ(result, answer.result);
	}
}

} // namespace

int main() {
	// Loading it runs only DllMain, which does nothing: nothing starts before XLiveInitializeEx, and it imports no other
	// xlive (no compat stub anywhere is needed).
	HMODULE module = LoadLibraryW(L"" SFXT_XLIVE_DLL);
	CHECK(module != nullptr);
	CheckTable(module);
	CheckStack(module);
	CheckNotAvailable(module);
	std::puts("SfxtXliveExports: ok");
	return 0;
}
