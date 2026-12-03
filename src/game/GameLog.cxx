// The game layer's log lines (GameLog.hxx).
#include "GameLog.hxx"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace sfxt::game {

namespace {
LogSink s_sink;
} // namespace

void SetGameLog(LogSink sink) {
	s_sink = sink;
}

void GameLog(const char* format, ...) {
	if (!s_sink) return;
	va_list args;
	va_start(args, format);
	va_list measure;
	va_copy(measure, args);
	const int length = std::vsnprintf(nullptr, 0, format, measure);
	va_end(measure);
	std::string line(length > 0 ? static_cast<std::size_t>(length) : 0, '\0');
	if (length > 0) std::vsnprintf(line.data(), line.size() + 1, format, args);
	va_end(args);
	s_sink(line.c_str());
}

} // namespace sfxt::game
