#include "FrameLimiter.hxx"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "D3D9Hooks.hxx"
#include "FramePart.hxx"
#include "GameLog.hxx"

namespace sfxt::game {

namespace {

// The hook's only state: its client, and the function the trampoline runs.
FrameEndClient* s_client;
void* s_frameEndTarget;
double s_skew = 1.0; // SFXT_LIMITER_SKEW_PPM, as a factor on the game's period

using FrameEndFn = int(__thiscall*)(void* self, float a);

constexpr std::ptrdiff_t kLimiterFromFrameEnd = 0x5D8;
constexpr std::ptrdiff_t kLastExit = 0x5F0, kPeriod = 0x5F8, kSkipCount = 0x604;
constexpr std::size_t kSmoothFrames = 900; // 15 s at 60 fps
constexpr double kLongFrameMs = 33.0;        // a frame shown twice at 60 fps
constexpr unsigned kLongFrameLines = 20;     // per window

// The frame intervals of the window being measured (game thread).
struct Cadence {
	std::vector<float> intervals;
	std::uint32_t skipsAtStart = 0;
	unsigned longLines = 0;
	bool started = false;
} s_cadence;

// A long frame's line: where the time from the last limiter exit to this one went, part by part (game/FramePart).
void LogLongFrame(double ms) {
	const std::array<double, kFrameParts>& parts = LastFrameParts();
	char line[200];
	int n = std::snprintf(line, sizeof line, "frames: long frame %.1f ms:", ms);
	for (std::size_t i = 0; i < kFrameParts && n > 0 && n < static_cast<int>(sizeof line); ++i)
		n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " %s %.1f", ShortName(static_cast<FramePart>(i)), parts[i]);
	GameLog("%s", line);
}

void NoteInterval(double ms, std::uint32_t skips) {
	Cadence& c = s_cadence;
	if (!c.started) {
		c.started = true;
		c.skipsAtStart = skips;
		c.intervals.reserve(kSmoothFrames);
	}
	c.intervals.push_back(static_cast<float>(ms));
	if (ms > kLongFrameMs && c.longLines++ < kLongFrameLines) LogLongFrame(ms);
	if (c.intervals.size() < kSmoothFrames) return;
	const Smoothness s = MeasureSmoothness(c.intervals);
	GameLog("frames: %zu: interval p50 %.1f, p99 %.1f, max %.1f ms; over 20 ms %d, over 33 ms %d; limiter skips %u",
	        c.intervals.size(), s.p50, s.p99, s.max, s.over20, s.over33, skips - c.skipsAtStart);
	c.intervals.clear();
	c.skipsAtStart = skips;
	c.longLines = 0;
}

double TickMs() {
	static const double ms = [] {
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		return 1000.0 / static_cast<double>(frequency.QuadPart);
	}();
	return ms;
}

std::int64_t Now() {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return now.QuadPart;
}

// The game's frame end with the client's hooks around it (none without a client).
int PacedFrameEnd(void* self, float a, std::uint8_t* limiter) {
	const auto original = reinterpret_cast<FrameEndFn>(s_frameEndTarget);
	FrameEndClient* client = s_client;
	if (!client) {
		const InPart waiting(FramePart::LimiterWait);
		return original(self, a);
	}
	{
		const InPart polling(FramePart::NetplayPoll);
		client->BeforeLimiter();
	}
	const InPart waiting(FramePart::LimiterWait);
	auto* period = reinterpret_cast<float*>(limiter + kPeriod);
	auto* lastExit = reinterpret_cast<std::int64_t*>(limiter + kLastExit);
	const float own = *period;
	const std::int64_t exitBefore = *lastExit;
	// Before the limiter's first frame there is nothing to measure from, and a period of 0 is no limiter.
	if (own <= 0 || !exitBefore) return original(self, a);
	const double ownMs = own * 1000.0 * s_skew;
	const float paced = static_cast<float>(client->LimiterPeriodMs(ownMs, (Now() - exitBefore) * TickMs()) / 1000.0);
	*period = paced;
	const int result = original(self, a);
	if (*period == paced) *period = own; // a display change made meanwhile wins
	if (*lastExit != exitBefore) client->LimiterDone(ownMs, (*lastExit - exitBefore) * TickMs());
	return result;
}

int __fastcall FrameEndDetour(void* self, void*, float a) {
	FrameEnded();
	auto* limiter = static_cast<std::uint8_t*>(self) - kLimiterFromFrameEnd;
	const std::int64_t exitBefore = *reinterpret_cast<std::int64_t*>(limiter + kLastExit);
	const int result = PacedFrameEnd(self, a, limiter);
	FrameEndReached(); // the parts of the frame that just ended, from the last limiter exit to this one
	const std::int64_t exitAfter = *reinterpret_cast<std::int64_t*>(limiter + kLastExit);
	if (exitBefore && exitAfter != exitBefore)
		NoteInterval((exitAfter - exitBefore) * TickMs(), *reinterpret_cast<std::uint32_t*>(limiter + kSkipCount));
	return result;
}

} // namespace

Smoothness MeasureSmoothness(std::vector<float> intervals) {
	Smoothness s;
	if (intervals.empty()) return s;
	const auto at = [&](double share) -> double {
		const auto nth = intervals.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(intervals.size() - 1));
		std::nth_element(intervals.begin(), nth, intervals.end());
		return *nth;
	};
	for (const float ms : intervals) {
		s.over20 += ms > 20.f;
		s.over33 += ms > 33.f;
	}
	s.p50 = at(0.5);
	s.p99 = at(0.99);
	s.max = at(1.0);
	return s;
}

void SetFrameEndClient(FrameEndClient* client) {
	s_client = client;
}

void InstallFrameLimiter(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	if (const char* ppm = std::getenv("SFXT_LIMITER_SKEW_PPM")) s_skew = 1.0 + std::atof(ppm) / 1e6;
	const Code& frameEnd = addresses.limiter.frameEnd;
	s_frameEndTarget = Resolve(frameEnd.va, image);
	hooks.Attach(&s_frameEndTarget, reinterpret_cast<void*>(&FrameEndDetour), "limiter.frameEnd", frameEnd.prologue);
}

} // namespace sfxt::game
