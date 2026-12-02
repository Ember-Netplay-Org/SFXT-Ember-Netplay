#include "Reports.hxx"

#include <cstring>
#include <windows.h>

#include <bcrypt.h>
#include <new.h>
#include <share.h>

#include <intrin.h>

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <typeinfo>
#include <vector>

#include <detours/detours.h>
#include <nlohmann/json.hpp>
#include <sentry.h>

#include "BuildInfo.hxx"
#include "../xlive/core/CrashDump.hxx"
#include "Instance.hxx"
#include "Sfxt.hxx"

namespace sfxt::reports {

std::string GameExeSha();   // SHA-256 of the game's exe, hex
void ProblemAt(const char* kind, const std::string& text, const std::vector<void*>& stack);

namespace {

namespace crash = xlive::crash;

// Bugsink (Sentry's protocol), project sfxt-ember-netplay. The key in a DSN is public: it lets a client send, nothing else.
constexpr const char* kDsn = "https://93f5a04189d041f0b712eb4ca52f9b72@bugsink.fraccie.be/3";

volatile LONG g_on;
volatile LONG g_fatal; // Fatal has run: the first is the cause; what follows from it (abort after a pure call) is not reported
std::mutex g_lock;            // the SDK's captures and what the before_send hook adds to them
std::set<std::string> g_sent; // one report of each kind and text per run
std::wstring g_dir;           // <data dir>\ (the logs, reports\ and the SDK's database)
std::string g_release;
std::string g_selfTest;       // SFXT_CRASH_TEST, read once in InstallHandlers

std::mutex g_tagLock;
std::map<std::string, std::string> g_tags; // every tag set so far (applied at Install, then as they change)

std::mutex g_bridgeLock;
std::deque<std::string> g_bridgeTail; // the bridge's last lines (no RTT), for every report
constexpr size_t kBridgeTailLines = 400, kBridgeLineMax = 512;

// Address space kept back for the out-of-memory report (released before it writes its dump). Small: the game's own
// allocations do not release it, so all of it is taken from them.
void* g_reserve;
constexpr size_t kReserveBytes = 4u << 20;

// The folder this DLL was loaded from (the install folder: crashpad_handler.exe is there too).
std::wstring InstallDir() {
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                   reinterpret_cast<LPCWSTR>(&InstallDir), &self);
	wchar_t path[MAX_PATH];
	const std::wstring dll(path, GetModuleFileNameW(self, path, MAX_PATH));
	return dll.substr(0, dll.find_last_of(L'\\') + 1);
}

// Bugsink keeps no attachment of a message event or a crash, so a report carries the logs in the event itself (extra).
// A longer log keeps its start (version, setup) and its end. Bugsink's MAX_EVENT_SIZE is 16 MiB on bugsink.fraccie.be:
// sfxt.log's share leaves room for the others and JSON's escapes.
constexpr size_t kLogMax = 8u << 20, kLogHead = 1u << 20;
constexpr size_t kDesyncLogMax = 4u << 20;   // a desync's event also carries its DESYNC block (up to 6 MB)
constexpr size_t kXliveLogMax = 1u << 20, kLauncherLogMax = 64u << 10;
constexpr size_t kOutOfMemoryLogMax = 256u << 10;   // the out-of-memory report: well inside the 4 MB reserve

// Bytes that are not UTF-8 (a player's name in the game's own code page) become '?': an event with them is not JSON.
void ToUtf8(std::string& s) {
	for (size_t i = 0; i < s.size();) {
		const auto c = static_cast<unsigned char>(s[i]);
		const size_t n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
		bool ok = n && i + n <= s.size() && (n != 2 || c >= 0xc2);
		for (size_t k = 1; ok && k < n; k++) ok = (static_cast<unsigned char>(s[i + k]) & 0xc0) == 0x80;
		if (ok) { i += n; continue; }
		s[i++] = '?';
	}
}

// A log as a report carries it: whole, or its first `head` bytes and its end with what was left out said between them.
std::string LogText(const std::wstring& file, size_t max = kLogMax, size_t head = kLogHead) {
	FILE* f = _wfsopen(file.c_str(), L"rb", _SH_DENYNO); // the sidecar's own log is open for writing
	if (!f) return {};
	_fseeki64(f, 0, SEEK_END);
	const long long size = _ftelli64(f);
	std::string text;
	auto read = [&](long long at, size_t count) {
		const size_t was = text.size();
		text.resize(was + count);
		_fseeki64(f, at, SEEK_SET);
		text.resize(was + fread(&text[was], 1, count, f));
	};
	if (size <= 0) {
	} else if (static_cast<unsigned long long>(size) <= max) {
		read(0, static_cast<size_t>(size));
	} else {
		read(0, head);
		text += "\n[... " + std::to_string(size - static_cast<long long>(max)) + " bytes of the log left out ...]\n";
		read(size - static_cast<long long>(max - head), max - head);
	}
	fclose(f);
	ToUtf8(text);
	return text;
}

std::string Narrow(const std::wstring& text) { return instance::Utf8(text); }

std::string BridgeTail() {
	std::lock_guard<std::mutex> lock(g_bridgeLock);
	std::string text;
	for (const std::string& line : g_bridgeTail) text += line, text += '\n';
	ToUtf8(text);
	return text;
}

// This process's address space and the machine's memory, for every report (32 bits: the address space runs out first).
std::string MemoryText() {
	MEMORYSTATUSEX m{sizeof m};
	if (!GlobalMemoryStatusEx(&m)) return {};
	char text[160];
	sprintf_s(text, "address space free %llu MB of %llu MB; physical free %llu MB of %llu MB", m.ullAvailVirtual >> 20,
	          m.ullTotalVirtual >> 20, m.ullAvailPhys >> 20, m.ullTotalPhys >> 20);
	return text;
}

// "module+offset" per frame, the way the crash log writes them (symbolised from the uploaded PDBs by hand).
std::string FramesText(const std::vector<void*>& ips) {
	std::string text;
	for (void* ip : ips) {
		HMODULE module = nullptr;
		char path[MAX_PATH] = "?";
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                       static_cast<LPCSTR>(ip), &module))
			GetModuleFileNameA(module, path, MAX_PATH);
		const char* name = strrchr(path, '\\');
		char line[MAX_PATH + 32];
		sprintf_s(line, "%s+%lx\n", name ? name + 1 : path,
		          static_cast<unsigned long>(reinterpret_cast<uintptr_t>(ip) - reinterpret_cast<uintptr_t>(module)));
		text += line;
	}
	return text;
}

bool FromModule(void* address, const wchar_t* name) {
	HMODULE module = nullptr;
	return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                          static_cast<LPCWSTR>(address), &module) &&
	       module == GetModuleHandleW(name);
}

std::vector<void*> StackHere(int skip) {
	void* frames[48];
	const USHORT n = RtlCaptureStackBackTrace(static_cast<DWORD>(skip + 1), 48, frames, nullptr);
	return std::vector<void*>(frames, frames + n);
}

// One report: what the before_send hook adds to the SDK's event (a message event, or the one sentry_capture_minidump
// makes around a dump).
struct Report {
	std::string kind, text;
	sentry_level_t level = SENTRY_LEVEL_WARNING;
	std::wstring log;           // sfxt.log or the crashed run's sfxt.prev.log
	std::wstring xliveLog;      // xlive.log or xlive.prev.log
	size_t logMax = kLogMax;
	std::vector<void*> stack;   // the place it was found (not with a dump: the dump has it)
	std::map<std::string, std::string> tags, extra;
};

Report* g_report; // the one being captured (g_lock); null for the SDK's own crash events

void SetString(sentry_value_t object, const char* key, const std::string& value) {
	sentry_value_set_by_key(object, key, sentry_value_new_string(value.c_str()));
}

// What BeforeSend adds; it may throw (std::bad_alloc while out of memory), BeforeSend catches it.
void AddReport(sentry_value_t event, const Report* r) {
	sentry_value_t tags = sentry_value_get_by_key(event, "tags");
	if (sentry_value_is_null(tags)) {
		tags = sentry_value_new_object();
		sentry_value_set_by_key(event, "tags", tags);
	}
	SetString(tags, "kind", r->kind);
	for (const auto& [key, value] : r->tags) SetString(tags, key.c_str(), value);
	// A dump's event comes in as fatal; a hang or an invalid parameter the game went on from is not.
	static const char* const kLevels[] = {"debug", "info", "warning", "error", "fatal"};
	SetString(event, "level", kLevels[(std::min)((std::max)(static_cast<int>(r->level) + 1, 0), 4)]);
	sentry_value_t extra = sentry_value_get_by_key(event, "extra");
	if (sentry_value_is_null(extra)) {
		extra = sentry_value_new_object();
		sentry_value_set_by_key(event, "extra", extra);
	}
	SetString(extra, "problem", r->kind + ": " + r->text);
	// The head is at most a quarter of the cap (LogText needs head <= max): 1 MB for the usual 8 MB and the desync's 4 MB.
	if (!r->log.empty()) SetString(extra, "log", LogText(r->log, r->logMax, (std::min)(kLogHead, r->logMax / 4)));
	if (!r->xliveLog.empty()) SetString(extra, "xlive_log", LogText(r->xliveLog, kXliveLogMax, kXliveLogMax / 8));
	SetString(extra, "bridge", BridgeTail());
	SetString(extra, "launcher_log", LogText(g_dir + L"sfxt-launcher.log", kLauncherLogMax, kLauncherLogMax / 4));
	SetString(extra, "memory", MemoryText());
	if (!r->stack.empty()) SetString(extra, "stack", FramesText(r->stack));
	for (const auto& [key, value] : r->extra) SetString(extra, key.c_str(), value);
}

// before_send: crash-safe when no report of ours is being captured (a crash's event goes through it unchanged). No
// exception may cross the SDK's C frames: one from adding the report (out of memory) leaves the event as far as it got.
sentry_value_t BeforeSend(sentry_value_t event, void*, void*) {
	const Report* r = g_report;
	if (!r) return event;
	try {
		AddReport(event, r);
	} catch (...) {
	}
	return event;
}

// on_crash: the SDK's handler has an unhandled exception of any kind (the sidecar's own crash line is for access
// violations only). The log names it before crashpad's process takes over, so the next start's "last run crashed"
// report says what the crash was even when no dump arrives. Not for a stack overflow: the line costs more stack than
// such a thread may have left, and a second fault here would lose the dump (under Wine the overflow never comes here,
// see WatchStackOverflow).
sentry_value_t OnCrash(const sentry_ucontext_t* context, sentry_value_t event, void*) {
	static LONG logged;
	const EXCEPTION_RECORD* record = context ? context->exception_ptrs.ExceptionRecord : nullptr;
	if (!record || record->ExceptionCode == EXCEPTION_STACK_OVERFLOW || InterlockedExchange(&logged, 1)) return event;
	char path[MAX_PATH] = "?";
	HMODULE module = nullptr;
	if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                       static_cast<LPCWSTR>(record->ExceptionAddress), &module) && module) {
		const DWORD n = GetModuleFileNameA(module, path, MAX_PATH);
		if (!n || n >= MAX_PATH) strcpy_s(path, "?");
	}
	const char* slash = strrchr(path, '\\');
	Log("crash: unhandled exception %08lx at %s+%lx, thread %lu; the crash reporter has it", record->ExceptionCode, slash ? slash + 1 : path,
	    static_cast<unsigned long>(reinterpret_cast<uintptr_t>(record->ExceptionAddress) - reinterpret_cast<uintptr_t>(module)),
	    GetCurrentThreadId());
	FlushLog();
	return event;
}

// This thread is inside Capture (g_lock held): a report raised meanwhile on it (operator new failing inside the SDK
// or the hook, then std::terminate) is dropped instead of locking g_lock again.
thread_local bool t_capturing;

// A message event (no dump) or, with `dump`, the dump's own event; under g_lock, so the hook adds this report's parts.
// False, and nothing sent, when this thread is already capturing.
bool Capture(Report& r, const std::wstring& dump = {}) {
	if (t_capturing) return false;
	struct Capturing {
		Capturing() { t_capturing = true; }
		~Capturing() { t_capturing = false; }
	} capturing;
	std::lock_guard<std::mutex> lock(g_lock);
	g_report = &r;
	sentry_uuid_t id;
	if (!dump.empty()) {
		id = sentry_capture_minidump(Narrow(dump).c_str());
	} else {
		sentry_value_t event = sentry_value_new_message_event(r.level, r.kind.c_str(), r.text.c_str());
		sentry_value_t fingerprint = sentry_value_new_list();
		sentry_value_append(fingerprint, sentry_value_new_string(r.kind.c_str()));
		sentry_value_set_by_key(event, "fingerprint", fingerprint);
		if (!r.stack.empty()) {
			sentry_value_t exception = sentry_value_new_exception(r.kind.c_str(), r.text.c_str());
			sentry_value_set_stacktrace(exception, r.stack.data(), r.stack.size());
			sentry_event_add_exception(event, exception);
		}
		id = sentry_capture_event(event);
	}
	g_report = nullptr;
	return !sentry_uuid_is_nil(&id);
}

Report Current(const char* kind, const std::string& text) {
	Report r;
	r.kind = kind;
	r.text = text;
	r.log = g_dir + L"sfxt.log";
	r.xliveLog = g_dir + L"xlive.log";
	return r;
}

// Once per kind and text, at most 50 per run.
bool FirstTime(const std::string& kind, const std::string& text) {
	std::lock_guard<std::mutex> lock(g_lock);
	return g_sent.size() < 50 && g_sent.insert(kind + "|" + text).second;
}

// <data dir>\reports\ (made): dumps written here are sent at once and deleted.
std::wstring ReportsDir() {
	const std::wstring dir = g_dir + L"reports";
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

std::string Slug(const char* kind) {
	std::string s = kind;
	for (char& c : s)
		if (!isalnum(static_cast<unsigned char>(c))) c = '-';
	return s;
}

void ReleaseReserve() {
	if (void* reserve = InterlockedExchangePointer(&g_reserve, nullptr)) VirtualFree(reserve, 0, MEM_RELEASE);
}

// A dump of this process (at the caller, or at exception/thread) sent with the report, now; the dump is deleted once
// the SDK has sent it. False when no report went out.
bool SendWithDump(Report& r, DWORD code, EXCEPTION_POINTERS* exception = nullptr, const CONTEXT* thread = nullptr,
                  DWORD threadId = 0) {
	if (!g_on) return false;
	const std::wstring path = crash::DumpPath(ReportsDir(), Slug(r.kind.c_str()).c_str());
	const bool dumped = thread ? crash::WriteDumpOfThread(path, code, threadId, *thread) : crash::WriteDump(path, code, exception, threadId);
	if (!dumped) Log("reports: no dump for %s (dbghelp missing or the writer stuck)", r.kind.c_str());
	const bool sent = Capture(r, dumped ? path : std::wstring());
	const bool flushed = sentry_flush(5000) == 0;
	if (dumped && flushed) DeleteFileW(path.c_str());
	return sent;
}

// --- stack overflow under Wine ---
// On Windows the SDK's handler takes a stack overflow like any crash. Under Wine it never got there (Proton,
// 2026-12-01: the thread faulted again and again, the game stayed up at full load and nothing was reported). So under
// Wine the overflow is handed to a thread that waits with a stack of its own: it writes the log line and the report
// with the faulting thread's dump, and ends the process, reports on or off. The faulting thread only signals and
// sleeps; it ends the process itself should the reporter not have (it may hold a lock the reporter needs).
// The first overflow is taken, before any frame's own handler: code that recovers from one on purpose (none of ours
// does) would lose that under Wine. Waiting for a second is not an option: nothing shows a repeat arrives here.
constexpr DWORD kOverflowReportMs = 45000; // the dump, the upload and the log; then the process ends anyway
HANDLE g_overflowSeen;
EXCEPTION_POINTERS* g_overflow;
DWORD g_overflowThread;

DWORD WINAPI OverflowReporter(void*) {
	WaitForSingleObject(g_overflowSeen, INFINITE);
	char text[96];
	sprintf_s(text, "a thread ran out of stack at %p (thread %lu)", g_overflow->ExceptionRecord->ExceptionAddress, g_overflowThread);
	Fatal("stack overflow", text, EXCEPTION_STACK_OVERFLOW, g_overflow, g_overflowThread);
	FlushLog();
	TerminateProcess(GetCurrentProcess(), EXCEPTION_STACK_OVERFLOW);
	return 0;
}

LONG CALLBACK OverflowHandler(EXCEPTION_POINTERS* info) {
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW) return EXCEPTION_CONTINUE_SEARCH;
	static volatile LONG once;
	if (!InterlockedExchange(&once, 1)) {
		g_overflow = info;
		g_overflowThread = GetCurrentThreadId();
		SetEvent(g_overflowSeen);
	}
	Sleep(kOverflowReportMs); // the reporter ends the process
	TerminateProcess(GetCurrentProcess(), EXCEPTION_STACK_OVERFLOW);
	return EXCEPTION_CONTINUE_SEARCH;
}

void WatchStackOverflow() {
	const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	if (!ntdll || !GetProcAddress(ntdll, "wine_get_version")) return;
	g_overflowSeen = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	const HANDLE reporter = g_overflowSeen ? CreateThread(nullptr, 0, OverflowReporter, nullptr, 0, nullptr) : nullptr;
	if (!reporter) return;
	CloseHandle(reporter);
	AddVectoredExceptionHandler(1, OverflowHandler);
	Log("reports: Wine: a stack overflow is reported by a thread of its own");
}

void ApplyTag(const std::string& key, const std::string& value) {
	if (g_on) sentry_set_tag(key.c_str(), value.c_str());
}

// --- the dumps others wrote (the launcher's crash, the bridge's panic) ---

// Every <kind>.<pid>.<tick>.json in reports\pending (its .dmp beside it, or none: a note), sent and deleted.
void SendPending() {
	static std::mutex once; // the start's and a PANIC line's never send one twice
	std::lock_guard<std::mutex> lock(once);
	const std::wstring dir = crash::PendingDir(g_dir.substr(0, g_dir.size() - 1));
	if (dir.empty()) return;
	WIN32_FIND_DATAW found;
	const HANDLE find = FindFirstFileW((dir + L"\\*.json").c_str(), &found);
	if (find == INVALID_HANDLE_VALUE) return;
	std::vector<std::wstring> sent;
	int count = 0;
	do {
		const std::wstring json = dir + L"\\" + found.cFileName;
		const std::wstring dump = json.substr(0, json.size() - 5) + L".dmp";
		std::ifstream in(json, std::ios::binary);
		const nlohmann::json note = nlohmann::json::parse(in, nullptr, false);
		in.close();
		if (++count > 10 || !note.is_object()) { // a broken note, or more than a run should leave: dropped
			DeleteFileW(json.c_str());
			DeleteFileW(dump.c_str());
			continue;
		}
		const std::string kind = note.value("kind", "pending");
		Report r = Current(kind.c_str(), note.value("text", ""));
		r.level = SENTRY_LEVEL_ERROR;
		r.log.clear(); // not this run's: the writer's own lines are in its dump and its note
		r.xliveLog.clear();
		r.tags["pending_from"] = note.value("process", "?");
		r.tags["pending_release"] = note.value("release", "?");
		const bool hasDump = GetFileAttributesW(dump.c_str()) != INVALID_FILE_ATTRIBUTES;
		Log("reports: sending %s from %s (%s)", kind.c_str(), note.value("process", "?").c_str(), hasDump ? "with its dump" : "a note");
		if (Capture(r, hasDump ? dump : std::wstring())) sent.push_back(json);
	} while (FindNextFileW(find, &found));
	FindClose(find);
	if (sent.empty() || sentry_flush(10000) != 0) return; // kept for the next start
	for (const std::wstring& json : sent) {
		DeleteFileW(json.c_str());
		DeleteFileW((json.substr(0, json.size() - 5) + L".dmp").c_str());
	}
}

// --- the CRT's handlers (our modules share ucrtbase's: the sidecar, xlive.dll, GGPO, sentry) ---

void __cdecl PureCall() {
	Fatal("pure virtual call", "a pure virtual function was called (mostly an object used after its destruction)", crash::kPureCall);
	TerminateProcess(GetCurrentProcess(), 255);
}

void __cdecl InvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
	// The CRT function returns EINVAL to its caller when this returns, and the process goes on (the default handler
	// would end it). Once per place.
	// The place: the first frame past the CRT's own (the function that was given it).
	const std::vector<void*> at = StackHere(1);
	auto caller = std::find_if(at.begin(), at.end(), [](void* ip) { return !FromModule(ip, L"ucrtbase.dll"); });
	const std::string where = caller == at.end() ? "?" : FramesText({*caller});
	Log("crash: CRT invalid parameter at %s", where.c_str());
	if (!g_on || !FirstTime("invalid parameter", where)) return;
	Report r = Current("invalid parameter", "a CRT function was given an invalid parameter, at " + where);
	r.level = SENTRY_LEVEL_ERROR;
	FlushLog();
	SendWithDump(r, crash::kInvalidParameter);
}

void __cdecl Abort(int) {
	// abort(), and std::terminate (an exception nothing caught, a noexcept that threw), which calls abort.
	const char* what = std::uncaught_exceptions() ? "std::terminate with an exception in flight" : "abort() or std::terminate()";
	std::string text = what;
	if (std::exception_ptr e = std::current_exception()) {
		try {
			std::rethrow_exception(e);
		} catch (const std::exception& x) {
			text += std::string(": uncaught ") + typeid(x).name() + ": " + x.what();
		} catch (...) {
			text += ": uncaught exception of an unknown type";
		}
	}
	Fatal("abort", text, crash::kAbort);
	TerminateProcess(GetCurrentProcess(), 3);
}

int __cdecl NewHandler(size_t size) {
	// operator new failed: the reserve goes (so the dump can be written), the report once, then std::bad_alloc.
	static volatile LONG once;
	ReleaseReserve();
	if (InterlockedExchange(&once, 1)) return 0;
	Log("crash: out of memory: operator new(%zu) failed; %s", size, MemoryText().c_str());
	FlushLog();
	Report r = Current("out of memory", "operator new(" + std::to_string(size) + ") failed");
	r.level = SENTRY_LEVEL_ERROR;
	// Only the reserve's 4 MB is free: sfxt.log's tail, not its usual 8 MB, and no xlive.log (the dump has the rest).
	r.logMax = kOutOfMemoryLogMax;
	r.xliveLog.clear();
	SendWithDump(r, crash::kOutOfMemory);
	return 0;
}

// --- hooks ---

using SetFilterFn = LPTOP_LEVEL_EXCEPTION_FILTER(WINAPI*)(LPTOP_LEVEL_EXCEPTION_FILTER);
SetFilterFn g_setFilter = SetUnhandledExceptionFilter;
using GetProcFn = FARPROC(WINAPI*)(HMODULE, LPCSTR);
GetProcFn g_getProc = GetProcAddress;
// kernelbase's GetProcAddressForCaller: the lookup as the hook's caller would have made it (the compatibility shims
// and API sets answer by the calling module, which through the hook would be the sidecar). Null where it is missing.
using GetProcForCallerFn = FARPROC(WINAPI*)(HMODULE, LPCSTR, void*);
GetProcForCallerFn g_getProcForCaller;


// Once crashpad is in, a filter the game (or anything else) sets would take the crashes before it: kept out, logged.
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetFilterHook(LPTOP_LEVEL_EXCEPTION_FILTER filter) {
	void* caller = _ReturnAddress();
	if (!g_on || FromModule(caller, L"sentry.dll")) return g_setFilter(filter);
	static volatile LONG logged;
	if (InterlockedIncrement(&logged) <= 4) {
		const std::string where = FramesText({caller});
		Log("reports: %.*s set an unhandled-exception filter of its own: kept out, crashpad keeps the crashes",
		    static_cast<int>(where.size() ? where.size() - 1 : 0), where.c_str());
	}
	return nullptr;
}

// An ordinal (or name) the game asks Ember's xlive.dll for that it does not export: the game would call a null.
FARPROC WINAPI GetProcHook(HMODULE module, LPCSTR name) {
	const FARPROC found = g_getProcForCaller ? g_getProcForCaller(module, name, _ReturnAddress()) : g_getProc(module, name);
	if (found || !module || !name) return found;
	const DWORD error = GetLastError();
	if (module == GetModuleHandleW(L"xlive.dll") && g_getProc(module, "EmberNet_Version")) {
		char what[96];
		if (IS_INTRESOURCE(name)) sprintf_s(what, "ordinal %u", static_cast<unsigned>(reinterpret_cast<uintptr_t>(name)));
		else sprintf_s(what, "\"%.80s\"", name);
		Log("crash: xlive misuse: GetProcAddress(xlive.dll, %s): Ember's xlive.dll does not export it", what);
		SfxtReportProblem("xlive misuse", (std::string("GetProcAddress(xlive.dll, ") + what + "): not exported").c_str());
	}
	SetLastError(error);
	return found;
}

// --- the self-test kinds (SFXT_CRASH_TEST) ---

struct Pure {
	Pure() { Call(); } // calls the pure function through the vtable of the base under construction
	virtual ~Pure() = default;
	virtual void Function() = 0;
	__declspec(noinline) void Call() { Function(); }
};
struct Impure : Pure {
	void Function() override {}
};

#pragma warning(suppress : 4717) // it is meant to run out of stack
__declspec(noinline) int Recurse(volatile int depth) {
	volatile char pad[1024];
	pad[0] = static_cast<char>(depth);
	return Recurse(depth + 1) + pad[0];
}

// The bridge beside the sidecar (or SFXT_CRASH_TEST_BRIDGE, the tests' build folder), run with this kind in its
// environment: its output goes through BridgeLine and its end through BridgeExited, as the sidecar's bridge's do.
void BridgeSelfTest() {
	wchar_t exe[MAX_PATH];
	DWORD n = GetEnvironmentVariableW(L"SFXT_CRASH_TEST_BRIDGE", exe, MAX_PATH);
	std::wstring path = n && n < MAX_PATH ? std::wstring(exe, n) : InstallDir() + L"sfxt-bridge.exe";
	SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
	HANDLE read = nullptr, write = nullptr;
	CreatePipe(&read, &write, &sa, 0);
	SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
	STARTUPINFOW si{sizeof si};
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdOutput = si.hStdError = write;
	si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	PROCESS_INFORMATION pi{};
	std::wstring cmd = L"\"" + path + L"\" hub --link 1";
	if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
		Log("reports: self-test: no bridge at %s", Narrow(path).c_str());
		return;
	}
	CloseHandle(write);
	CloseHandle(pi.hThread);
	std::string pending;
	char buffer[4096];
	DWORD got = 0;
	bool panicked = false; // as the sidecar's reader: an exit after a PANIC line is that panic's
	while (ReadFile(read, buffer, sizeof buffer, &got, nullptr) && got) {
		pending.append(buffer, got);
		for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
			std::string line = pending.substr(0, end);
			if (!line.empty() && line.back() == '\r') line.pop_back();
			Log("bridge: %s", line.c_str());
			panicked |= line.rfind("PANIC ", 0) == 0;
			BridgeLine(line);
		}
	}
	CloseHandle(read);
	WaitForSingleObject(pi.hProcess, 10000);
	DWORD code = 0;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	if (code) Log("bridge: exited with %lu", code);
	BridgeExited(code, panicked);
}

} // namespace

void InstallHandlers() {
	if (const char* test = getenv("SFXT_CRASH_TEST"); test && *test) g_selfTest = test;
	_set_purecall_handler(PureCall);
	_set_invalid_parameter_handler(InvalidParameter);
	signal(SIGABRT, Abort);
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); // no dialog, no fast fail, should Abort return
	_set_new_handler(NewHandler);
	g_reserve = VirtualAlloc(nullptr, kReserveBytes, MEM_RESERVE, PAGE_NOACCESS);
	WatchStackOverflow(); // after the sidecar's own vectored handler, so first in line
}

void AttachHooks() {
	if (const HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll"))
		g_getProcForCaller = reinterpret_cast<GetProcForCallerFn>(GetProcAddress(kernelbase, "GetProcAddressForCaller"));
	DetourAttach(&reinterpret_cast<PVOID&>(g_setFilter), reinterpret_cast<PVOID>(SetFilterHook));
	DetourAttach(&reinterpret_cast<PVOID&>(g_getProc), reinterpret_cast<PVOID>(GetProcHook));
}

void Install(const char* release) {
	const std::wstring& data = instance::DataDir();
	if (data.empty()) {
		Log("reports: no data dir: crashes and problems are not reported"); // BETA3: said, not silent
		return;
	}
	g_dir = data + L"\\"; // the log's folder (Log.cxx OpenLog)
	g_release = release;
	wchar_t appData[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
	const std::wstring optOut = n && n < MAX_PATH ? std::wstring(appData, n) + L"\\sfxt\\sfxt-ember-no-reports.txt" : std::wstring();
	const char* off = getenv("SFXT_REPORTS");
	if ((off && off[0] == '0') || GetFileAttributesW((g_dir + L"sfxt-ember-no-reports.txt").c_str()) != INVALID_FILE_ATTRIBUTES ||
	    (!optOut.empty() && GetFileAttributesW(optOut.c_str()) != INVALID_FILE_ATTRIBUTES)) {
		Log("reports: off (SFXT_REPORTS=0 or sfxt-ember-no-reports.txt)");
		return;
	}
	const std::wstring handler = InstallDir() + L"crashpad_handler.exe";
	if (GetFileAttributesW(handler.c_str()) == INVALID_FILE_ATTRIBUTES) {
		Log("reports: crashpad_handler.exe is not beside the sidecar; crashes are not reported");
		return;
	}
	crash::DumpWriter(); // dbghelp now: a dump written later must not load a library
	const char* dsn = getenv("SFXT_REPORTS_DSN");
	sentry_options_t* options = sentry_options_new();
	sentry_options_set_dsn(options, dsn && *dsn ? dsn : kDsn);
	sentry_options_set_release(options, release);
	// BETA3: players' builds by what they are (Beta 1 and 2 said "test" for every build, players' too).
	sentry_options_set_environment(options, !g_selfTest.empty() ? "selftest" : strstr(release, "-nightly") ? "nightly" : "release");
	sentry_options_set_handler_pathw(options, handler.c_str());
	sentry_options_set_database_pathw(options, (g_dir + L"sfxt-ember-reports").c_str());
	sentry_options_set_auto_session_tracking(options, 0);
	sentry_options_set_before_send(options, BeforeSend, nullptr);
	sentry_options_set_on_crash(options, OnCrash, nullptr);
	// A crash waits for its upload: crashpad's handler ends with the game, which could cut the upload short.
	sentry_options_set_crashpad_wait_for_upload(options, 1);
	if (const char* debug = getenv("SFXT_REPORTS_DEBUG"); debug && debug[0] == '1') sentry_options_set_debug(options, 1);
	if (sentry_init(options) != 0) {
		Log("reports: the crash reporter would not start");
		return;
	}
	// crashpad takes SIGABRT for itself (an abort is its crash, with no word of why); ours sends the same dump with
	// the logs and what std::terminate had in flight.
	signal(SIGABRT, Abort);

	// This run's id (every report and crash carries it), and the last run's, which a crash report next names.
	const std::wstring runFile = ReportsDir() + L"\\run.txt";
	std::string lastRun;
	std::ifstream(runFile) >> lastRun;
	char run[32];
	sprintf_s(run, "%08lx%08lx", GetTickCount(), GetCurrentProcessId());
	std::ofstream(runFile, std::ios::trunc) << run;

	InterlockedExchange(&g_on, 1);
	sentry_set_tag("game", "sfxt");
	sentry_set_tag("commit", SFXT_EMBER_COMMIT);
	sentry_set_tag("run", run);
	sentry_set_tag("game_sha", GameExeSha().substr(0, 8).c_str());
	const char* lobby = getenv("SFXT_LOBBY");
	sentry_set_tag("lobby", lobby && !_stricmp(lobby, "flow") ? "flow" : "hooks"); // OnlineLobby sets what it chose
	const char* xliveEnv = getenv("SFXT_XLIVE");
	sentry_set_tag("xlive", xliveEnv && !_stricmp(xliveEnv, "game") ? "game" : "ember");
	if (const char* instance = getenv("SFXT_INSTANCE")) sentry_set_tag("instance", instance);
	if (!g_selfTest.empty()) sentry_set_tag("crash_test", g_selfTest.c_str());
	sentry_set_tag("room_size", "0"); // until a room has members (RoomLink)
	{
		std::lock_guard<std::mutex> lock(g_tagLock);
		for (const auto& [key, value] : g_tags) sentry_set_tag(key.c_str(), value.c_str());
	}
	SetEnvironmentVariableW(L"SFXT_REPORTS_PENDING", crash::PendingDir(data).c_str()); // where the bridge's panic dump goes
	Log("reports: crashes and problems go to Bugsink (%s, commit %s, run %s)", release, SFXT_EMBER_COMMIT, run);
	// A crash's own report keeps no log, so the next start sends the crashed run's logs (Log.cxx OpenLog keeps sfxt.log
	// as sfxt.prev.log, xlive.dll's OpenLog xlive.log as xlive.prev.log) as a report of its own: what led up to the
	// crash, and the crash line itself.
	if (sentry_get_crashed_last_run() == 1) {
		Report r = Current("last run crashed", "the last run crashed; this is its log");
		r.log = g_dir + L"sfxt.prev.log";
		r.xliveLog = g_dir + L"xlive.prev.log";
		r.tags["crashed_run"] = lastRun.empty() ? "?" : lastRun;
		Capture(r);
	}
	sentry_clear_crashed_last_run();
	SendPending();
}

std::string GameExeSha() {
	static const std::string sha = [] {
		wchar_t path[MAX_PATH];
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::string hex;
		BCRYPT_ALG_HANDLE alg = nullptr;
		BCRYPT_HASH_HANDLE hash = nullptr;
		if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) || BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0)) {
			if (alg) BCryptCloseAlgorithmProvider(alg, 0);
			return hex;
		}
		const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			std::vector<UCHAR> buffer(1 << 16);
			DWORD got = 0;
			while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr) && got) BCryptHashData(hash, buffer.data(), got, 0);
			CloseHandle(file);
			UCHAR digest[32];
			if (!BCryptFinishHash(hash, digest, sizeof digest, 0))
				for (UCHAR b : digest) {
					char two[3];
					sprintf_s(two, "%02x", b);
					hex += two;
				}
		}
		BCryptDestroyHash(hash);
		BCryptCloseAlgorithmProvider(alg, 0);
		return hex;
	}();
	return sha;
}

// A report reads the whole log (up to kLogMax) and builds its event: on the log's thread (HITCH), once the lines
// logged before it are on disk, never on the game thread that found the problem (a desync, a room match's end).
void ProblemAt(const char* kind, const std::string& text, const std::vector<void*>& stack) {
	if (g_on) PostLogJob([kind = std::string(kind), text, stack] {
		if (!FirstTime(kind, text)) return;
		Report r = Current(kind.c_str(), text);
		r.stack = stack;
		Capture(r);
	});
}

void Problem(const char* kind, const std::string& text) { ProblemAt(kind, text, {}); }

void Flush() {
	if (g_on) sentry_flush(2000);
}

void Fatal(const char* kind, const std::string& text, unsigned long code, EXCEPTION_POINTERS* exception, unsigned long threadId) {
	if (InterlockedExchange(&g_fatal, 1)) return;
	Log("crash: %s: %s", kind, text.c_str());
	FlushLog();
	ReleaseReserve();
	Report r = Current(kind, text);
	r.level = SENTRY_LEVEL_FATAL;
	SendWithDump(r, code, exception, nullptr, threadId);
}

void Hang(DWORD threadId, const CONTEXT& context, const std::string& at) {
	const std::string text = "the game thread is stuck at " + at;
	if (!g_on || g_fatal || !FirstTime("hang", text)) return; // a crash being reported stalls the game thread too
	static int dumps;
	Report r = Current("hang", text);
	r.level = SENTRY_LEVEL_ERROR;
	FlushLog();
	if (++dumps > 3) {
		Capture(r);
		return;
	}
	SendWithDump(r, crash::kHang, nullptr, &context, threadId);
}

void GamePureCall(const std::string& at) {
	Fatal("pure virtual call", "the game called a pure virtual function, from " + at, crash::kPureCall);
}

void GgpoAssertion(const char* message) {
	// GGPO exits the process on a failed assertion (its ASSERT calls exit(1)), which no crash report sees.
	Log("ggpo: %s", message);
	FlushLog(true);
	Fatal("ggpo assertion", message, crash::kGgpoAssertion);
}

void Desync(int battle, int frame, std::string block) {
	if (!g_on) return;
	PostLogJob([battle, frame, block = std::move(block)]() mutable {
		const std::string text = "the peers' checksums differ at battle " + std::to_string(battle) + " frame " + std::to_string(frame);
		if (!FirstTime("desync", text)) return;
		Report r = Current("desync", text);
		r.logMax = kDesyncLogMax;
		r.tags["desync_battle"] = std::to_string(battle);
		r.tags["desync_frame"] = std::to_string(frame);
		ToUtf8(block);   // ASCII today (sprintf, hex, class names): a no-op kept for safety
		r.extra["desync"] = std::move(block); // scripts/desync-diff.ps1 reads two of these (each peer's event)
		Capture(r);
	});
}

void SetTag(const char* key, const std::string& value) {
	{
		std::lock_guard<std::mutex> lock(g_tagLock);
		auto [it, added] = g_tags.emplace(key, value);
		if (!added && it->second == value) return;
		it->second = value;
	}
	// The SDK writes its scope to crashpad's file on every change: off the game thread.
	if (g_on) PostLogJob([key = std::string(key), value] { ApplyTag(key, value); });
}

void SetRoomSize(int members) {
	static volatile LONG last = -1;
	if (InterlockedExchange(&last, members) != members) SetTag("room_size", std::to_string(members));
}

void BridgeLine(const std::string& line) {
	{
		std::lock_guard<std::mutex> lock(g_bridgeLock);
		g_bridgeTail.push_back(line.size() > kBridgeLineMax ? line.substr(0, kBridgeLineMax) : line);
		if (g_bridgeTail.size() > kBridgeTailLines) g_bridgeTail.pop_front();
	}
	// PANIC <dump path>|- <message>: the bridge's panic hook wrote its own dump (a 64-bit process: this 32-bit one
	// cannot dump it) and the note beside it in reports\pending; sent from there now.
	if (line.rfind("PANIC ", 0) != 0 || !g_on) return;
	PostLogJob([line] { SendPending(); });
}

void BridgeExited(unsigned long code, bool expected) {
	if (expected || code == 0) return;
	char text[96];
	sprintf_s(text, "the bridge exited with %lu (0x%08lx)", code, code);
	Problem("bridge exit", text);
}

bool SelfTesting() { return !g_selfTest.empty(); }

bool SelfTest() {
	if (g_selfTest.empty()) return false;
	const std::string kind = g_selfTest;
	Log("reports: self-test %s", kind.c_str());
	FlushLog();
	auto end = [] {
		Flush();
		sentry_flush(10000);
		FlushLog();
		TerminateProcess(GetCurrentProcess(), 0);
	};
	if (kind == "1" || kind == "access") {
		*static_cast<volatile int*>(nullptr) = 0; // crashpad's
	} else if (kind == "stack") {
		Recurse(0);
	} else if (kind == "purecall") {
		Impure object;
	} else if (kind == "invalid-parameter") {
		char small[4];
		strcpy_s(small, sizeof small, "longer than four"); // returns ERANGE once the handler returns
		end();
	} else if (kind == "abort") {
		abort();
	} else if (kind == "terminate") {
		std::thread([] { throw std::runtime_error("self-test"); }).join(); // nothing catches it: std::terminate
	} else if (kind == "oom") {
		try {
			void* p = ::operator new(0x7ffff000u); // more than a 32-bit process has: new fails at once, nothing touched
			::operator delete(p);
		} catch (const std::bad_alloc&) {
		}
		end();
	} else if (kind == "hang") {
		DWORD id = 0;
		const HANDLE stuck = CreateThread(nullptr, 0, [](void*) -> DWORD { for (;;) Sleep(1000); }, nullptr, 0, &id);
		Sleep(200);
		CONTEXT c{};
		c.ContextFlags = CONTEXT_FULL;
		SuspendThread(stuck);
		GetThreadContext(stuck, &c);
		ResumeThread(stuck);
		Hang(id, c, "the self-test's sleeping thread");
		end();
	} else if (kind == "ggpo-assert") {
		GgpoAssertion("self-test assertion");
		exit(1); // as GGPO's ASSERT does
	} else if (kind == "desync") {
		Log("DESYNC: battle 1 frame 120: mine 0badf00d, theirs 0d15ea5e (0 rollbacks, 0 refused, delay 2)");
		Desync(1, 120, "DESYNC: battle 1 frame 120: mine 0badf00d, theirs 0d15ea5e\ndesync: state SelfTest 00112233\n");
		FlushLog(true);
		end();
	} else if (kind == "xlive-misuse" || kind == "xlive-ordinal") {
		HMODULE xlive = GetModuleHandleW(L"xlive.dll");
		if (!xlive) xlive = LoadLibraryW((InstallDir() + L"xlive.dll").c_str());
		if (!xlive) Log("reports: self-test: no xlive.dll beside the sidecar");
		else if (kind == "xlive-misuse") {
			using OverlappedResultFn = DWORD(__stdcall*)(void*, DWORD*, BOOL);
			if (auto result = reinterpret_cast<OverlappedResultFn>(GetProcAddress(xlive, MAKEINTRESOURCEA(1083)))) // XGetOverlappedResult
				result(nullptr, nullptr, FALSE);
		} else {
			GetProcAddress(xlive, MAKEINTRESOURCEA(9)); // between 8 and 10: not an export
		}
		FlushLog(true);
		end();
	} else if (kind == "bridge-panic" || kind == "bridge-exit") {
		BridgeSelfTest();
		FlushLog(true);
		end();
	} else if (kind == "pending") {
		end(); // Install sent them
	} else {
		Log("reports: SFXT_CRASH_TEST=%s is not a kind (access, stack, purecall, invalid-parameter, abort, terminate, oom, hang, "
		    "ggpo-assert, desync, xlive-misuse, xlive-ordinal, bridge-panic, bridge-exit, pending; launcher in the launcher)",
		    kind.c_str());
	}
	return true;
}

} // namespace sfxt::reports

extern "C" __declspec(dllexport) void __cdecl SfxtReportProblem(const char* kind, const char* text) {
	using namespace sfxt::reports;
	if (!kind || !text) return;
	// The place: the export's caller is a few frames up (the thunk, the misuse check, this).
	const std::vector<void*> stack = [] {
		void* frames[48];
		const USHORT n = RtlCaptureStackBackTrace(1, 48, frames, nullptr);
		return std::vector<void*>(frames, frames + n);
	}();
	sfxt::Log("reports: %s: %s", kind, text);
	ProblemAt(kind, text, stack);
}
