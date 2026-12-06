// The sidecar's crash record (CrashRecord.hxx).
#include "CrashRecord.hxx"

#include <windows.h>
#include <dbghelp.h>

#include <intrin.h>

#include <ggponet.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <variant>

#include "CrashNote.hxx"
#include "Instance.hxx"
#include "Sfxt.hxx"
#include "StackScan.hxx"
#include "../game/PortAddresses.hxx"

#include "common/CrashDump.hxx"
#include "common/CrashReport.hxx"
#include "common/ProductIdentity.hxx"

namespace sfxt::crash {

namespace {

constexpr std::size_t kDumpsKept = 3;
constexpr DWORD kDumpWaitMs = sf4e::crash::DumpRequestWaitMs;

// Static, so a record needs neither the heap nor much stack.
wchar_t s_folder[MAX_PATH];
wchar_t s_recordPath[MAX_PATH];
wchar_t s_dumpPath[sf4e::crash::DumpPathSize];
char s_module[MAX_PATH];
char s_detail[96];
char s_header[512];
char s_text[512];
std::atomic<DWORD> s_recorder{0}; // the thread recording the process's one crash
LPTOP_LEVEL_EXCEPTION_FILTER s_previousFilter;

// The dump is written by a thread of the record's own, started at Install: a stack overflow leaves the faulting thread
// almost no stack, and a dump needs plenty.
struct DumpJob {
	HANDLE request = nullptr, done = nullptr;
	EXCEPTION_POINTERS* pointers = nullptr;
	DWORD thread = 0;
	bool written = false;
} s_dump;

DWORD WINAPI DumpThread(void*) {
	for (;;) {
		WaitForSingleObject(s_dump.request, INFINITE);
		s_dump.written = sf4e::crash::WriteDump(GetCurrentProcess(), GetCurrentProcessId(), s_folder, s_dump.thread, s_dump.pointers, false,
		                                        s_dumpPath);
		if (s_dump.written) sf4e::crash::PruneDumps(s_folder, kDumpsKept, s_dumpPath);
		SetEvent(s_dump.done);
	}
}

void Append(HANDLE file, const char* text, std::size_t length) {
	DWORD written = 0;
	if (file != INVALID_HANDLE_VALUE) WriteFile(file, text, static_cast<DWORD>(length), &written, nullptr);
}

// The module holding `address` into s_module; its base, or 0.
std::uintptr_t ModuleOf(std::uintptr_t address) {
	s_module[0] = '\0';
	HMODULE module = nullptr;
	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                        reinterpret_cast<LPCSTR>(address), &module) || !module)
		return 0;
	char path[MAX_PATH];
	if (GetModuleFileNameA(module, path, MAX_PATH)) {
		const char* name = std::strrchr(path, '\\');
		std::snprintf(s_module, sizeof s_module, "%s", name ? name + 1 : path);
	}
	return reinterpret_cast<std::uintptr_t>(module);
}

sf4e::crash::CrashFacts FactsFor(const char* kind, const EXCEPTION_POINTERS* pointers, const char* message, DWORD thread) {
	sf4e::crash::CrashFacts facts{kind, 0, 0, "", 0, thread, message ? message : ""};
	if (!pointers || !pointers->ExceptionRecord) return facts;
	const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
	facts.code = record.ExceptionCode;
	facts.address = reinterpret_cast<std::uintptr_t>(record.ExceptionAddress);
	const std::uintptr_t base = ModuleOf(static_cast<std::uintptr_t>(facts.address));
	facts.module = s_module;
	facts.moduleOffset = base ? facts.address - base : 0;
	if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
		const ULONG_PTR access = record.ExceptionInformation[0];
		std::snprintf(s_detail, sizeof s_detail, "%s of 0x%08lX", access == 0 ? "read" : access == 1 ? "write" : "execute",
		              static_cast<unsigned long>(record.ExceptionInformation[1]));
		facts.message = s_detail;
	}
	return facts;
}

// The record file, written with WriteFile from static buffers only (the heap may be what failed). The stack's esp back.
std::uintptr_t WriteRecord(const sf4e::crash::CrashFacts& facts, const EXCEPTION_POINTERS* pointers) {
	const HANDLE file = s_recordPath[0] ? CreateFileW(s_recordPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)
	                                    : INVALID_HANDLE_VALUE;
	Append(file, s_header, sf4e::crash::FormatCrashHeader(s_header, sizeof s_header, facts));
	std::uintptr_t esp = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
	if (pointers && pointers->ContextRecord) {
		const CONTEXT& c = *pointers->ContextRecord;
		esp = c.Esp;
		const sf4e::crash::CrashRegisters r{c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp, c.Eip};
		Append(file, s_text, sf4e::crash::FormatRegisters(s_text, sizeof s_text, r));
		std::uint8_t code[16];
		SIZE_T read = 0;
		const bool readable = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(c.Eip), code, sizeof code, &read) != 0;
		Append(file, s_text, sf4e::crash::FormatCodeBytes(s_text, sizeof s_text, c.Eip, readable ? code : nullptr, readable ? read : 0));
	}
	const std::uint32_t* words = nullptr;
	stack::ForEachCaller(words, stack::Words(esp, words), [&](int offset, const char* at) {
		const int n = std::snprintf(s_text, sizeof s_text, "  [esp+%x] %s\n", offset, at);
		if (n > 0) Append(file, s_text, static_cast<std::size_t>(n));
	});
	if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
	return esp;
}

// One record per process, in this order: the record file, the dump (by the dump thread), then the log's lines, which
// take the log's lock and the heap: last, once everything else is on disk.
void Record(const char* kind, EXCEPTION_POINTERS* pointers, const char* message) {
	const DWORD self = GetCurrentThreadId();
	DWORD recorder = 0;
	if (!s_recorder.compare_exchange_strong(recorder, self)) return;
	const std::uintptr_t esp = WriteRecord(FactsFor(kind, pointers, message, self), pointers);
	bool dumped = false;
	if (pointers && s_folder[0] && s_dump.request) {
		s_dump.pointers = pointers;
		s_dump.thread = self;
		SetEvent(s_dump.request);
		dumped = WaitForSingleObject(s_dump.done, kDumpWaitMs) == WAIT_OBJECT_0 && s_dump.written;
	}
	Log("crash: %.*s", static_cast<int>(std::strcspn(s_header, "\n")), s_header);
	const std::uint32_t* words = nullptr;
	stack::ForEachCaller(words, stack::Words(esp, words), [](int offset, const char* at) { Log("crash:   [esp+%x] %s", offset, at); });
	Log("crash: record %ls; %s%ls", ember::Product().crashLog, dumped ? "dump " : pointers ? "no dump written" : "no dump (no fault context)",
	    dumped ? s_dumpPath : L"");
	// The match being recorded when the game crashed: its replay ends here, and is what a report of this crash wants.
	if (const wchar_t* replay = RecordingReplay().Get()) Log("crash: this match's replay, ended early: %ls", replay);
	FlushLog(false);
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* pointers) {
	thread_local bool inside = false; // a filter set over ours that chains back would call it forever
	if (inside) return EXCEPTION_CONTINUE_SEARCH;
	inside = true;
	Record("unhandled_exception", pointers, nullptr);
	const LONG result = s_previousFilter ? s_previousFilter(pointers) : EXCEPTION_CONTINUE_SEARCH;
	inside = false;
	return result;
}

void TakeFilter(const char* when) {
	const LPTOP_LEVEL_EXCEPTION_FILTER current = SetUnhandledExceptionFilter(&OnUnhandledException);
	if (current == &OnUnhandledException) return;
	if (current) s_previousFilter = current;
	Log("crash record: the unhandled-exception filter %s%s", when, current ? ", chaining to the one that was set" : "");
}

// The first four first-chance access violations (the game may handle them itself): logged, not recorded.
void LogAccessViolation(const EXCEPTION_POINTERS& pointers) {
	static std::atomic<int> logged{0};
	if (logged++ >= 4 || s_recorder != 0) return;
	char at[160];
	stack::Name(reinterpret_cast<std::uintptr_t>(pointers.ExceptionRecord->ExceptionAddress), at, sizeof at);
	const CONTEXT& c = *pointers.ContextRecord;
	Log("crash: first-chance access violation at %s (%s %08lx), thread %lu, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx "
	    "ebp %08lx esp %08lx",
	    at, pointers.ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
	    static_cast<unsigned long>(pointers.ExceptionRecord->ExceptionInformation[1]), GetCurrentThreadId(), c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi,
	    c.Edi, c.Ebp, c.Esp);
	const std::uint32_t* words = nullptr;
	stack::ForEachCaller(words, stack::Words(c.Esp, words), [](int offset, const char* name) { Log("crash:   [esp+%x] %s", offset, name); });
	FlushLog();
}

// First chance: heap corruption and a stack overflow end the process without reaching the filter.
LONG CALLBACK OnVectoredException(EXCEPTION_POINTERS* pointers) {
	const DWORD code = pointers->ExceptionRecord->ExceptionCode;
	if (sf4e::crash::IsHeapCorruption(pointers)) Record("heap_corruption", pointers, nullptr);
	else if (code == EXCEPTION_STACK_OVERFLOW) Record("stack_overflow", pointers, nullptr);
	else if (code == EXCEPTION_ACCESS_VIOLATION) LogAccessViolation(*pointers);
	return EXCEPTION_CONTINUE_SEARCH;
}

// A pure virtual call (mostly on an object already destroyed): the record's callers name the call site (the CRT's
// _purecall frame differs between runtimes, so no single stack word is the caller).
void __cdecl OnPureCall() {
	Record("purecall", nullptr, "pure virtual call");
}

void OnTerminate() {
	Record("terminate", nullptr, "std::terminate");
	std::abort();
}

void __cdecl OnAbort(int) {
	Record("abort", nullptr, "abort()");
}

// GGPO ends the process after an assertion: the record says which.
void __cdecl OnGgpoAssertion(const char* message) {
	Record("ggpo_assertion", nullptr, message);
}

void OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
	Record("invalid_parameter", nullptr, "invalid CRT parameter");
	TerminateProcess(GetCurrentProcess(), STATUS_INVALID_CRUNTIME_PARAMETER);
}

} // namespace

void Install() {
	const std::wstring folder = instance::DataDir();
	if (!folder.empty() && folder.size() < MAX_PATH - 32) {
		wcsncpy_s(s_folder, folder.c_str(), _TRUNCATE);
		swprintf_s(s_recordPath, L"%s\\%s", s_folder, ember::Product().crashLog);
	}
	s_dump.request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	s_dump.done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	if (s_dump.request && s_dump.done) CloseHandle(CreateThread(nullptr, 0, &DumpThread, nullptr, 0, nullptr));
	ULONG reserve = 16 * 1024; // room to record a stack overflow on this (the game's main) thread
	SetThreadStackGuarantee(&reserve);
	AddVectoredExceptionHandler(1, &OnVectoredException);
	TakeFilter("is set at the start");
	std::set_terminate(&OnTerminate);
	_set_purecall_handler(&OnPureCall);
	_set_invalid_parameter_handler(&OnInvalidParameter);
	std::signal(SIGABRT, &OnAbort);
	ggpo_set_assert_handler(&OnGgpoAssertion);
	Log("crash record: %ls and %ls*.dmp in the data folder (kept here, never sent)", ember::Product().crashLog, ember::Product().crashDumpPrefix);
}

void Frame() {
	static bool first = true;
	if (!first) return;
	first = false;
	// The game's CRT writes its encoded purecall slot after DllMain; the engine may set a filter of its own.
	if (const auto* exe = std::get_if<game::ExeBuild>(&game::RunningExe()))
		*reinterpret_cast<void**>(Rebase(game::PortAddressesFor(*exe).boot.purecallHandler.va)) = EncodePointer(reinterpret_cast<void*>(&OnPureCall));
	TakeFilter("is taken back at the game's first frame");
}

} // namespace sfxt::crash
