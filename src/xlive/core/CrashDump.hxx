// Minidumps of this process without crashpad (package CR): what the launcher, the sidecar and xlive.dll write when
// a problem is not a crash crashpad sees (a pure virtual call, the CRT's invalid parameter, abort, out of memory, the
// hang watchdog, GGPO's assertion) or when the process has no crash reporter of its own (the launcher). Header-only,
// like DataDir.hxx: the launcher and the sidecar link no xlive code (D24), and each compiles this in.
//
// A dump that is not sent at once waits in <data dir>\reports\pending as <kind>.<pid>.<tick>.dmp with a .json beside
// it ({"kind","text","release","process"}); the sidecar's next start sends them (Reports.cxx). The bridge writes the
// same pair from its panic hook (rust/sfxt-bridge/src/panic.rs).
#pragma once

#include <windows.h>

#include <dbghelp.h>

#include <cstdio>
#include <string>

#include "DataDir.hxx"

namespace xlive::crash {

// The exception code a written dump carries for each kind that is not an exception of its own, so the report's
// "crashed thread" is the one that found the problem, at the place it found it. 0xE... is the customer range.
enum Code : DWORD {
	kPureCall = 0xE5F00001,
	kInvalidParameter = 0xE5F00002,
	kAbort = 0xE5F00003,
	kOutOfMemory = 0xE5F00004,
	kHang = 0xE5F00005,
	kGgpoAssertion = 0xE5F00006,
	kSelfTest = 0xE5F00007,
	kBridgePanic = 0xE5F00008,
};

// Small, with what a stack walk needs: every thread's stack and registers, the modules (with their debug ids), and
// the memory the stacks point at.
constexpr MINIDUMP_TYPE kDumpType = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo |
	MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData);

using WriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
	PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

// dbghelp.dll from System32 (never a copy beside the game), loaded once. Call it early (Install, the launcher's
// start): a dump written later must not load a library, since the thread that found the problem may hold the loader
// lock.
inline WriteDumpFn DumpWriter() {
	static const WriteDumpFn writer = [] {
		const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return dbghelp ? reinterpret_cast<WriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump")) : nullptr;
	}();
	return writer;
}

// <data dir>\reports\pending (made), or empty without a data dir.
inline std::wstring PendingDir(const std::wstring& dataDir) {
	if (dataDir.empty()) return {};
	const std::wstring dir = DataFile(dataDir, L"reports\\pending");
	CreateDirectories(dir);
	return dir;
}

// <dir>\<kind>.<pid>.<tick>.dmp (the .json's name swaps the extension).
inline std::wstring DumpPath(const std::wstring& dir, const char* kind) {
	wchar_t name[96];
	swprintf_s(name, L"%hs.%lu.%lu.dmp", kind, GetCurrentProcessId(), GetTickCount());
	return DataFile(dir, name);
}

inline std::wstring JsonPathOf(const std::wstring& dump) { return dump.substr(0, dump.size() - 4) + L".json"; }

// A JSON string's body: quotes, backslashes and control bytes escaped; other bytes as they are (the reader takes
// UTF-8 and replaces what is not).
inline std::string JsonEscape(const std::string& text) {
	std::string out;
	for (const char c : text) {
		if (c == '"' || c == '\\') out += '\\', out += c;
		else if (static_cast<unsigned char>(c) < 0x20) {
			char hex[8];
			sprintf_s(hex, "\\u%04x", c);
			out += hex;
		} else out += c;
	}
	return out;
}

// The .json beside a pending dump.
inline bool WriteDumpNote(const std::wstring& dump, const char* kind, const std::string& text, const char* release) {
	wchar_t exe[MAX_PATH];
	const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring path(exe, n);
	path = path.substr(path.find_last_of(L'\\') + 1);
	char process[MAX_PATH * 3] = "";
	WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, process, sizeof process, nullptr, nullptr);
	const std::string json = std::string("{\"kind\":\"") + JsonEscape(kind) + "\",\"text\":\"" + JsonEscape(text) +
		"\",\"release\":\"" + JsonEscape(release) + "\",\"process\":\"" + JsonEscape(process) + "\"}\n";
	const HANDLE file = CreateFileW(JsonPathOf(dump).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	DWORD written = 0;
	const bool ok = WriteFile(file, json.data(), static_cast<DWORD>(json.size()), &written, nullptr) && written == json.size();
	CloseHandle(file);
	return ok;
}

namespace detail {

struct DumpJob {
	const wchar_t* path;
	HANDLE process;
	DWORD processId;
	DWORD threadId;
	EXCEPTION_POINTERS* exception;   // in this process's memory, or null
	BOOL ok;
};

inline DWORD WINAPI DumpThread(void* raw) {
	auto* job = static_cast<DumpJob*>(raw);
	const WriteDumpFn writer = DumpWriter();
	const HANDLE file = CreateFileW(job->path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (!writer || file == INVALID_HANDLE_VALUE) {
		if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
		return 0;
	}
	MINIDUMP_EXCEPTION_INFORMATION info{job->threadId, job->exception, FALSE};
	job->ok = writer(job->process, job->processId, file, kDumpType, job->exception ? &info : nullptr, nullptr, nullptr);
	CloseHandle(file);
	if (!job->ok) DeleteFileW(job->path);
	return 0;
}

// The calling thread's registers and its exception record as a raised exception has them: what a dump's exception
// stream needs to show this thread at this place. No C++ objects here (SEH).
struct Captured {
	EXCEPTION_RECORD record;
	CONTEXT context;
	EXCEPTION_POINTERS pointers;
};

inline int CaptureFilter(EXCEPTION_POINTERS* at, Captured* out) {
	out->record = *at->ExceptionRecord;
	out->context = *at->ContextRecord;
	out->pointers = {&out->record, &out->context};
	return EXCEPTION_EXECUTE_HANDLER;
}

inline void CaptureHere(DWORD code, Captured* out) {
	__try {
		RaiseException(code, 0, 0, nullptr);
	} __except (CaptureFilter(GetExceptionInformation(), out)) {
	}
}

} // namespace detail

// Writes a minidump of this process to path, from a thread of its own (MiniDumpWriteDump cannot walk the thread that
// calls it). exception: the problem's own (a crash's), else the caller's place under `code`. threadId: the thread the
// exception belongs to (0: the caller). Waits at most timeoutMs: a thread stuck holding the heap's lock would hold the
// writer forever. False if nothing was written.
inline bool WriteDump(const std::wstring& path, DWORD code, EXCEPTION_POINTERS* exception = nullptr, DWORD threadId = 0,
	DWORD timeoutMs = 15000) {
	if (!DumpWriter()) return false;
	static detail::Captured here; // one dump at a time is all a process writes (callers serialise)
	if (!exception) {
		detail::CaptureHere(code, &here);
		exception = &here.pointers;
		threadId = GetCurrentThreadId();
	}
	auto* job = new detail::DumpJob{path.c_str(), GetCurrentProcess(), GetCurrentProcessId(), threadId ? threadId : GetCurrentThreadId(),
		exception, FALSE};
	const HANDLE thread = CreateThread(nullptr, 0, detail::DumpThread, job, 0, nullptr);
	if (!thread) {
		delete job;
		return false;
	}
	const bool done = WaitForSingleObject(thread, timeoutMs) == WAIT_OBJECT_0;
	CloseHandle(thread);
	const bool ok = done && job->ok;
	if (done) delete job; // else the writer still has it: left to the process's end
	return ok;
}

// A dump of this process with the exception stream at another thread's registers (the hang watchdog's copy of the
// stuck game thread's), under `code`.
inline bool WriteDumpOfThread(const std::wstring& path, DWORD code, DWORD threadId, const CONTEXT& context) {
	static EXCEPTION_RECORD record;
	static CONTEXT copy;
	record = {};
	record.ExceptionCode = code;
#ifdef _M_IX86
	record.ExceptionAddress = reinterpret_cast<void*>(static_cast<uintptr_t>(context.Eip));
#else
	record.ExceptionAddress = reinterpret_cast<void*>(static_cast<uintptr_t>(context.Rip));
#endif
	copy = context;
	static EXCEPTION_POINTERS pointers;
	pointers = {&record, &copy};
	return WriteDump(path, code, &pointers, threadId);
}

} // namespace xlive::crash
