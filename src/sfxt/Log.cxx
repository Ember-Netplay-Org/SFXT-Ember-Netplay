// The sidecar's log (Sfxt.hxx): <data dir>\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\sfxt; Instance.cxx), opened by
// DllMain (OpenLog) before any other thread of the sidecar runs.
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

#include "AsyncWriter.hxx"
#include "Hitch.hxx"
#include "Instance.hxx"
#include "LogStamp.hxx"
#include "Sfxt.hxx"

namespace sfxt {

namespace {
// Written by a thread of its own (HITCH): a line is formatted and queued on the caller's thread, so a disk that
// stalls holds no battle frame. Set once in DllMain, before any other thread of the sidecar runs.
std::shared_ptr<AsyncWriter> g_log;
std::atomic<unsigned> g_logDropped; // lines refused since the last note (the queue was full: the disk is stuck)
std::atomic<std::uint64_t> g_stampedAt; // GetTickCount64 of the last `time:` line (LogStamp.hxx), 0 none yet
constexpr size_t kLogQueueMax = 32u << 20;
} // namespace

void Log(const char* fmt, ...) {
	const hitch::Timer timer(net::FramePart::Log);
	AsyncWriter* const log = g_log.get();
	if (!log) return;
	char shortLine[1024];
	std::string big;
	const char* text = shortLine;
	va_list args;
	va_start(args, fmt);
	va_list again;
	va_copy(again, args);
	const int n = vsnprintf(shortLine, sizeof shortLine, fmt, args);
	if (n >= static_cast<int>(sizeof shortLine)) {
		big.resize(static_cast<size_t>(n) + 1);
		vsnprintf(big.data(), big.size(), fmt, again);
		big.resize(static_cast<size_t>(n));
		text = big.c_str();
	}
	va_end(again);
	va_end(args);
	if (n < 0) return;
	// As the text-mode FILE wrote it before: CRLF on disk, for every line break in the text too.
	std::string line;
	line.reserve(static_cast<size_t>(n) + 8);
	for (const char* c = text; *c; ++c) {
		if (*c == '\n') line += '\r';
		line += *c;
	}
	line += "\r\n";
	// The wall clock before this line once a second has passed (one thread wins the stamp; the others write on).
	const std::uint64_t now = GetTickCount64();
	if (std::uint64_t last = g_stampedAt.load(std::memory_order_relaxed); logstamp::Due(now, last) && g_stampedAt.compare_exchange_strong(last, now)) {
		SYSTEMTIME utc;
		GetSystemTime(&utc);
		if (!log->Write(logstamp::Line(utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds))) ++g_logDropped;
	}
	if (const unsigned dropped = g_logDropped.exchange(0)) {
		char note[96];
		sprintf_s(note, "log: %u lines dropped (the log's disk did not keep up)\r\n", dropped);
		if (!log->Write(note)) g_logDropped += dropped;
	}
	if (!log->Write(line)) ++g_logDropped;
}

void FlushLog(bool jobs, bool wait) {
	if (g_log) g_log->Drain(jobs, wait);
}

void PostLogJob(std::function<void()> job) {
	if (g_log) g_log->Post(std::move(job));
	else job();
}

void OpenLog() {
	if (instance::DataDir().empty()) return;
	const std::wstring path = instance::DataPath(L"sfxt.log");
	// The last run's log survives a relaunch after a crash.
	MoveFileExW(path.c_str(), instance::DataPath(L"sfxt.prev.log").c_str(), MOVEFILE_REPLACE_EXISTING);
	// Shared for reading and writing, as the FILE was: the reports and the e2e harness read it while it is written.
	const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
	                                FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	if (!(g_log = AsyncWriter::ForHandle(file, kLogQueueMax))) CloseHandle(file);
}

} // namespace sfxt
