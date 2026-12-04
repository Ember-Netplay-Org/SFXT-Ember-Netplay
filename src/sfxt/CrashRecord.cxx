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

#include "Instance.hxx"
#include "Sfxt.hxx"
#include "game/ModulePlace.hxx"

#include "common/CrashDump.hxx"
#include "common/CrashReport.hxx"
#include "common/ProductIdentity.hxx"

namespace sfxt::crash {

namespace {

constexpr std::size_t kDumpsKept = 3;
constexpr int kStackWords = 2048;   // the stack scanned for code addresses, from esp
constexpr int kCallersShown = 24;

// Static, so a record needs neither the heap nor much stack.
wchar_t s_folder[MAX_PATH];
wchar_t s_recordPath[MAX_PATH];
wchar_t s_dumpPath[sf4e::crash::DumpPathSize];
char s_module[MAX_PATH];
char s_detail[96];
char s_text[512];
char s_where[160];
std::atomic<DWORD> s_recorder{0}; // the thread recording the process's one crash
LPTOP_LEVEL_EXCEPTION_FILTER s_previousFilter;

void Append(HANDLE file, const char* text, std::size_t length) {
	DWORD written = 0;
	if (file != INVALID_HANDLE_VALUE) WriteFile(file, text, static_cast<DWORD>(length), &written, nullptr);
}

// The text as a log line (without its newline) and into the record.
void Line(HANDLE file, const char* text, std::size_t length) {
	Append(file, text, length);
	Log("crash: %.*s", static_cast<int>(length && text[length - 1] == '\n' ? length - 1 : length), text);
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

bool IsCode(std::uintptr_t address) {
	MEMORY_BASIC_INFORMATION region{};
	return VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof region) &&
	       (region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE));
}

// The code addresses on the stack from esp, each as module+offset: not an unwind, a scan (which code called in).
void Callers(HANDLE file, std::uintptr_t esp) {
	MEMORY_BASIC_INFORMATION region{};
	if (!esp || !VirtualQuery(reinterpret_cast<void*>(esp), &region, sizeof region)) return;
	const auto* stack = reinterpret_cast<const DWORD*>(esp);
	const auto* end = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
	for (int i = 0, shown = 0; stack + i < end && i < kStackWords && shown < kCallersShown; ++i) {
		if (!IsCode(stack[i])) continue;
		game::Where(stack[i], s_where, sizeof s_where);
		const int n = std::snprintf(s_text, sizeof s_text, "  [esp+%x] %s\n", i * 4, s_where);
		if (n > 0) Line(file, s_text, static_cast<std::size_t>(n));
		++shown;
	}
}

void Record(const char* kind, EXCEPTION_POINTERS* pointers, const char* message) {
	const DWORD self = GetCurrentThreadId();
	DWORD recorder = 0;
	if (!s_recorder.compare_exchange_strong(recorder, self)) return; // one record per process
	const HANDLE file = s_recordPath[0] ? CreateFileW(s_recordPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)
	                                    : INVALID_HANDLE_VALUE;
	const sf4e::crash::CrashFacts facts = FactsFor(kind, pointers, message, self);
	Line(file, s_text, sf4e::crash::FormatCrashHeader(s_text, sizeof s_text, facts));
	std::uintptr_t esp = 0;
	if (pointers && pointers->ContextRecord) {
		const CONTEXT& c = *pointers->ContextRecord;
		esp = c.Esp;
		const sf4e::crash::CrashRegisters r{c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp, c.Eip};
		Line(file, s_text, sf4e::crash::FormatRegisters(s_text, sizeof s_text, r));
		std::uint8_t code[16];
		SIZE_T read = 0;
		const bool readable = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(c.Eip), code, sizeof code, &read) != 0;
		Line(file, s_text, sf4e::crash::FormatCodeBytes(s_text, sizeof s_text, c.Eip, readable ? code : nullptr, readable ? read : 0));
	} else {
		CONTEXT c{};
		RtlCaptureContext(&c);
		esp = c.Esp;
	}
	Callers(file, esp);
	if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
	FlushLog(false, false); // on disk before anything that may fault again
	if (!pointers || !s_folder[0]) return;
	const bool dumped = sf4e::crash::WriteDump(GetCurrentProcess(), GetCurrentProcessId(), s_folder, self, pointers, false, s_dumpPath);
	if (dumped) sf4e::crash::PruneDumps(s_folder, kDumpsKept, s_dumpPath);
	Log("crash: %s %ls", dumped ? "dump written:" : "no dump written", dumped ? s_dumpPath : L"");
	FlushLog(false, false);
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

// First chance: heap corruption and a stack overflow end the process without reaching the filter; an access violation
// the game may handle itself is logged (the first four), not recorded.
LONG CALLBACK OnVectoredException(EXCEPTION_POINTERS* pointers) {
	const DWORD code = pointers->ExceptionRecord->ExceptionCode;
	if (sf4e::crash::IsHeapCorruption(pointers)) Record("heap_corruption", pointers, nullptr);
	else if (code == EXCEPTION_STACK_OVERFLOW) Record("stack_overflow", pointers, nullptr);
	else if (code == EXCEPTION_ACCESS_VIOLATION) {
		static std::atomic<int> logged{0};
		if (logged++ < 4 && s_recorder == 0) {
			game::Where(reinterpret_cast<std::uintptr_t>(pointers->ExceptionRecord->ExceptionAddress), s_where, sizeof s_where);
			const CONTEXT& c = *pointers->ContextRecord;
			Log("crash: first-chance access violation at %s (%s %08lx), thread %lu, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx "
			    "ebp %08lx esp %08lx",
			    s_where, pointers->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
			    static_cast<unsigned long>(pointers->ExceptionRecord->ExceptionInformation[1]), GetCurrentThreadId(), c.Eax, c.Ebx, c.Ecx, c.Edx,
			    c.Esi, c.Edi, c.Ebp, c.Esp);
			Callers(INVALID_HANDLE_VALUE, c.Esp);
			FlushLog();
		}
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

// The CRT calls a purecall handler from _purecall with no frame of its own: the return address past ours is the code
// that called a pure virtual, mostly on an object already destroyed.
void __cdecl OnPureCall() {
	game::Where(static_cast<std::uintptr_t*>(_AddressOfReturnAddress())[1], s_where, sizeof s_where);
	std::snprintf(s_detail, sizeof s_detail, "pure virtual call from %s", s_where);
	Record("purecall", nullptr, s_detail);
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

// SFXT_DEV_FAULT.
enum class Fault { None, Av, Thread, Heap, Stack, Abort, Terminate, PureCall, Parameter, Hang };

struct DevFault {
	Fault fault = Fault::None;
	unsigned long dueMs = 0;
};

DevFault ReadDevFault() {
	const char* value = std::getenv("SFXT_DEV_FAULT");
	if (!value || !*value) return {};
	char name[16] = {};
	int seconds = 20;
	std::sscanf(value, "%15[a-z],%d", name, &seconds);
	static const struct { const char* name; Fault fault; } kinds[] = {
		{"av", Fault::Av}, {"thread", Fault::Thread}, {"heap", Fault::Heap}, {"stack", Fault::Stack}, {"abort", Fault::Abort},
		{"terminate", Fault::Terminate}, {"purecall", Fault::PureCall}, {"parameter", Fault::Parameter}, {"hang", Fault::Hang}};
	for (const auto& k : kinds)
		if (!std::strcmp(k.name, name)) return {k.fault, static_cast<unsigned long>(seconds) * 1000};
	Log("crash record: SFXT_DEV_FAULT=%s is not one of av, thread, heap, stack, abort, terminate, purecall, parameter, hang", value);
	return {};
}

void WriteNowhere() {
	*reinterpret_cast<volatile int*>(static_cast<std::uintptr_t>(0x10)) = 1;
}

int Deeper(volatile int depth) {
	volatile char frame[4096];
	frame[0] = static_cast<char>(depth);
	return Deeper(depth + 1) + frame[0];
}

struct Pure {
	Pure() { Call(); }
	virtual ~Pure() = default;
	virtual void Act() = 0;
	void Call() { Act(); } // from the constructor: the pure slot
};
struct Impure final : Pure {
	void Act() override {}
};

void RaiseDevFault(Fault fault) {
	Log("crash record: SFXT_DEV_FAULT: faulting on purpose");
	FlushLog();
	switch (fault) {
	case Fault::Av: WriteNowhere(); break;
	case Fault::Thread: CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return WriteNowhere(), 0; }, nullptr, 0, nullptr)); break;
	case Fault::Heap: {
		// A heap that ends the process on corruption, a block freed twice; ntdll raises 0xC0000374 on Windows. Wine's heap
		// may not notice: the code is raised as ntdll raises it.
		const HANDLE heap = HeapCreate(0, 0, 0);
		HeapSetInformation(heap, HeapEnableTerminationOnCorruption, nullptr, 0);
		void* block = HeapAlloc(heap, 0, 64);
		HeapFree(heap, 0, block);
		HeapFree(heap, 0, block);
		RaiseException(sf4e::crash::HeapCorruptionCode, EXCEPTION_NONCONTINUABLE, 0, nullptr);
		break;
	}
	case Fault::Stack: Deeper(0); break;
	case Fault::Abort: std::abort();
	case Fault::Terminate: std::terminate();
	case Fault::PureCall: { Impure impure; break; }
	case Fault::Parameter: {
		char small[2];
		strcpy_s(small, "too long for it");
		break;
	}
	case Fault::Hang: Sleep(8000); break;
	case Fault::None: break;
	}
}

} // namespace

void Install() {
	const std::wstring folder = instance::DataDir();
	if (!folder.empty() && folder.size() < MAX_PATH - 32) {
		wcsncpy_s(s_folder, folder.c_str(), _TRUNCATE);
		swprintf_s(s_recordPath, L"%s\\%s", s_folder, ember::Product().crashLog);
	}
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
	static const DevFault fault = ReadDevFault();
	static const ULONGLONG firstFrame = GetTickCount64();
	static bool first = true;
	if (first) {
		first = false;
		// The game's CRT writes its encoded purecall slot after DllMain; the engine may set a filter of its own.
		if (g_build) *reinterpret_cast<void**>(Rebase(g_build->purecallHandler)) = EncodePointer(reinterpret_cast<void*>(&OnPureCall));
		TakeFilter("is taken back at the game's first frame");
	}
	static bool raised = false;
	if (fault.fault != Fault::None && !raised && GetTickCount64() - firstFrame >= fault.dueMs) {
		raised = true;
		RaiseDevFault(fault.fault);
	}
}

} // namespace sfxt::crash
