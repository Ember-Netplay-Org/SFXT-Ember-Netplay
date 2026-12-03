#include "Log.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace xlive {
namespace {

constexpr size_t kMaxLine = 1024;

} // namespace

Log::Log() : startMs_(GetTickCount()) {}

Log::~Log() { CloseFile(); }

bool Log::OpenFile(const std::wstring& path) {
	HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	std::lock_guard<std::mutex> hold(lock_);
	CloseFile();
	file_ = file;
	sink_ = nullptr;
	return true;
}

bool Log::Active() {
	std::lock_guard<std::mutex> hold(lock_);
	return file_ || sink_;
}

void Log::SetSink(Sink sink) {
	std::lock_guard<std::mutex> hold(lock_);
	CloseFile();
	sink_ = std::move(sink);
}

void Log::Printf(const char* format, ...) {
	std::lock_guard<std::mutex> hold(lock_);
	if (!file_ && !sink_) return;
	char line[kMaxLine + 2];   // room for the newline and the NUL
	int at = std::snprintf(line, kMaxLine, "[%u] xlive: ", GetTickCount() - startMs_);
	va_list args;
	va_start(args, format);
	int n = std::vsnprintf(line + at, kMaxLine - at, format, args);
	va_end(args);
	size_t size = n < 0 ? at : (std::min<size_t>)(at + static_cast<size_t>(n), kMaxLine - 1);
	if (sink_) {
		sink_(std::string(line, size));
		return;
	}
	line[size++] = '\n';
	DWORD written = 0;
	WriteFile(file_, line, static_cast<DWORD>(size), &written, nullptr);
}

void Log::CloseFile() {
	if (file_) CloseHandle(file_);
	file_ = nullptr;
}

} // namespace xlive
