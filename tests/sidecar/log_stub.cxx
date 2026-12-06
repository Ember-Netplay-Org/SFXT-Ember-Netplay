// The sidecar's Log (Log.cxx) for tests that link sidecar sources without the sidecar: the lines go to stdout,
// so a failing test shows what the code under test logged.
#include <cstdarg>
#include <cstdio>
#include <string>

namespace sfxt {

void Log(const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	std::vprintf(fmt, args);
	va_end(args);
	std::putchar('\n');
}

void FlushLog(bool) { std::fflush(stdout); }

// No log file: a desync report's writer reads no tail.
std::wstring LogPath() { return {}; }

} // namespace sfxt
