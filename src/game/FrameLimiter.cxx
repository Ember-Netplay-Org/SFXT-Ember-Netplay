#include "FrameLimiter.hxx"

#include <windows.h>

#include <cstdint>
#include <cstdlib>

#include "D3D9Hooks.hxx"

namespace sfxt::game {

namespace {

// The hook's only state: its client, and the function the trampoline runs.
FrameEndClient* s_client;
void* s_frameEndTarget;
double s_skew = 1.0; // SFXT_LIMITER_SKEW_PPM, as a factor on the game's period

using FrameEndFn = int(__thiscall*)(void* self, float a);

constexpr std::ptrdiff_t kLimiterFromFrameEnd = 0x5D8;
constexpr std::ptrdiff_t kLastExit = 0x5F0, kPeriod = 0x5F8;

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

int __fastcall FrameEndDetour(void* self, void*, float a) {
	FrameEnded();
	const auto original = reinterpret_cast<FrameEndFn>(s_frameEndTarget);
	FrameEndClient* client = s_client;
	if (!client) return original(self, a);
	client->BeforeLimiter();
	auto* limiter = static_cast<std::uint8_t*>(self) - kLimiterFromFrameEnd;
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

} // namespace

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
