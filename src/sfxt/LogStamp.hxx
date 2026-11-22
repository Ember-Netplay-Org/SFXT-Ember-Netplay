#pragma once
// sfxt.log's wall clock (B165, Beta 14). Its lines carry no time, and the e2e verdict and the scripts anchor their
// patterns at a line's start (I10), so the time is a line of its own, `time: 2026-11-20 21:04:05.123 UTC`, written
// before the next line once a second or more has passed since the last one (Log.cxx). A host's and a guest's logs line
// up by it. Plain code: the unit test runs it.
#include <cstdint>
#include <cstdio>
#include <string>

namespace sfxt::logstamp {

constexpr std::uint64_t kEveryMs = 1000;

// Whether a stamp is due at `nowMs` (a steady millisecond tick) after the last one at `lastMs` (0: none yet).
constexpr bool Due(std::uint64_t nowMs, std::uint64_t lastMs) { return lastMs == 0 || nowMs - lastMs >= kEveryMs; }

// The stamp's line for a UTC time, CRLF ended as the log's lines are.
inline std::string Line(int year, int month, int day, int hour, int minute, int second, int ms) {
	char text[64];
	std::snprintf(text, sizeof text, "time: %04d-%02d-%02d %02d:%02d:%02d.%03d UTC\r\n", year, month, day, hour, minute, second, ms);
	return text;
}

} // namespace sfxt::logstamp
