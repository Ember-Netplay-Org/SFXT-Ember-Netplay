#pragma once

// Where the netplay core's log lines go. This layer has no logger of its own
// (it may not include the game's or the library's): whoever owns a session or
// a pacer hands it a sink, and a default-constructed one drops the lines.

#include <cstdarg>
#include <cstdio>
#include <functional>
#include <string_view>

namespace sfxt::netplay {

using LogSink = std::function<void(std::string_view line)>;

// One printf-formatted line to `sink`, if it has one. Lines are short: longer
// ones are cut at 512 bytes rather than allocated.
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
inline void Logf(const LogSink& sink, const char* format, ...)
{
	if (!sink) return;
	char line[512];
	va_list args;
	va_start(args, format);
	const int length = std::vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	if (length < 0) return;
	sink(std::string_view(line, static_cast<std::size_t>(length) < sizeof(line) ? static_cast<std::size_t>(length) : sizeof(line) - 1));
}

} // namespace sfxt::netplay
