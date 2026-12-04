// FrameLimiter (src/game/FrameLimiter.hxx) over a fake exe image: the frame end is a stub in the image that jumps to a
// fake limiter here, which reads the period the hook wrote and moves the limiter's last exit as the game's spin does. So
// the detour, the trampoline and the period's write and restore are real while the game is not.

#include "game/FrameLimiter.hxx"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

constexpr std::uintptr_t kFrameEndVa = kPreferredBase + 0x3000;
// push ebp; mov ebp, esp; pop ebp; jmp <the fake limiter>
const short kPrologue[] = {0x55, 0x8B, 0xEC, 0x5D, 0xE9};

// The limiter as the game lays it out around the frame end's `this` (this - 0x5D8): +0x5F0 last exit, +0x5F8 period.
struct FakeLimiter {
	alignas(8) std::uint8_t bytes[0x800] = {};
	std::int64_t& LastExit() { return *reinterpret_cast<std::int64_t*>(bytes + 0x5F0); }
	float& Period() { return *reinterpret_cast<float*>(bytes + 0x5F8); }
	void* FrameEndThis() { return bytes + 0x5D8; }
};

// What the fake limiter does this frame: the period it saw, and how it ends.
struct Behaviour {
	float seen = 0;
	bool lostDevice = false;    // no spin: the last exit stays
	float displayChange = 0;    // a new period written meanwhile (0: none)
	int calls = 0;
} s_behaviour;

double TicksPerMs() {
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	return static_cast<double>(frequency.QuadPart) / 1000.0;
}

// The game's spin, without the wait: the frame lasts exactly the period it reads.
int __fastcall FakeFrameEnd(void* self, void*, float) {
	auto* limiter = reinterpret_cast<FakeLimiter*>(static_cast<std::uint8_t*>(self) - 0x5D8);
	++s_behaviour.calls;
	s_behaviour.seen = limiter->Period();
	if (!s_behaviour.lostDevice) limiter->LastExit() += static_cast<std::int64_t>(std::llround(limiter->Period() * 1000.0 * TicksPerMs()));
	if (s_behaviour.displayChange) limiter->Period() = s_behaviour.displayChange;
	return 5;
}

void PutStub(FakeImage& image) {
	std::uint8_t* at = image.At(0x3000);
	const std::uint8_t code[] = {0x55, 0x8B, 0xEC, 0x5D, 0xE9};
	std::memcpy(at, code, sizeof code);
	const auto from = reinterpret_cast<std::intptr_t>(at + 9);
	const auto rel = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(&FakeFrameEnd) - from);
	std::memcpy(at + 5, &rel, sizeof rel);
}

int CallFrameEnd(const FakeImage& image, FakeLimiter& limiter) {
	return reinterpret_cast<int(__thiscall*)(void*, float)>(image.At(0x3000))(limiter.FrameEndThis(), 0.0f);
}

struct Client final : FrameEndClient {
	double shiftMs = 0;
	int before = 0, done = 0;
	double asked[2] = {}, reported[2] = {};
	void BeforeLimiter() override { ++before; }
	double LimiterPeriodMs(double periodMs, double elapsedMs) override {
		asked[0] = periodMs;
		asked[1] = elapsedMs;
		return periodMs + shiftMs;
	}
	void LimiterDone(double periodMs, double frameMs) override {
		++done;
		reported[0] = periodMs;
		reported[1] = frameMs;
	}
};

bool Near(double a, double b) {
	return std::fabs(a - b) < 0.01;
}

void Run() {
	FakeImage image(0);
	PutStub(image);
	BattleAddresses table;
	table.limiter.frameEnd = Code{kFrameEndVa, kPrologue};
	HookSet hooks;
	InstallFrameLimiter(hooks, table, image.At(0));
	CHECK(hooks.Commit());

	FakeLimiter limiter;
	limiter.Period() = 1.0f / 60;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	limiter.LastExit() = now.QuadPart;

	// No client: the game's own frame end, its period untouched.
	CHECK_EQ(CallFrameEnd(image, limiter), 5);
	CHECK(s_behaviour.seen == 1.0f / 60);

	Client client;
	SetFrameEndClient(&client);
	QueryPerformanceCounter(&now);
	limiter.LastExit() = now.QuadPart; // the fake's frames take no time: the next one starts now
	// A lengthened frame: the period is the client's for this frame only, and the client hears the frame's length.
	client.shiftMs = 2.0;
	CHECK_EQ(CallFrameEnd(image, limiter), 5);
	CHECK_EQ(client.before, 1);
	CHECK(Near(client.asked[0], 1000.0 / 60));
	CHECK(client.asked[1] >= 0);
	CHECK(Near(s_behaviour.seen * 1000.0, 1000.0 / 60 + 2.0));
	CHECK(limiter.Period() == 1.0f / 60);
	CHECK_EQ(client.done, 1);
	CHECK(Near(client.reported[0], 1000.0 / 60));
	CHECK(std::fabs(client.reported[1] - (1000.0 / 60 + 2.0)) < 0.05);

	// A shortened frame likewise.
	client.shiftMs = -1.5;
	CallFrameEnd(image, limiter);
	CHECK(Near(s_behaviour.seen * 1000.0, 1000.0 / 60 - 1.5));
	CHECK(limiter.Period() == 1.0f / 60);
	CHECK(std::fabs(client.reported[1] - (1000.0 / 60 - 1.5)) < 0.05);

	// A display change made during the frame wins over the restore.
	s_behaviour.displayChange = 1.0f / 30;
	CallFrameEnd(image, limiter);
	CHECK(limiter.Period() == 1.0f / 30);
	s_behaviour.displayChange = 0;
	limiter.Period() = 1.0f / 60;

	// A lost device: the limiter did not run, so nothing is reported as applied.
	s_behaviour.lostDevice = true;
	const int doneBefore = client.done;
	CallFrameEnd(image, limiter);
	CHECK_EQ(client.done, doneBefore);
	CHECK(limiter.Period() == 1.0f / 60);
	s_behaviour.lostDevice = false;

	// Before the limiter's first exit there is nothing to pace from: the game's own period.
	limiter.LastExit() = 0;
	client.shiftMs = 3.0;
	CallFrameEnd(image, limiter);
	CHECK(s_behaviour.seen == 1.0f / 60);
	SetFrameEndClient(nullptr);
}

// The smoothness line's numbers: 100 intervals of 16.7 ms, three of 25 ms and one of 40 ms.
void Smooth() {
	std::vector<float> intervals(100, 16.7f);
	intervals.insert(intervals.end(), {25.f, 25.f, 25.f, 40.f});
	const sfxt::game::Smoothness s = sfxt::game::MeasureSmoothness(intervals);
	CHECK(s.p50 > 16.6 && s.p50 < 16.8);
	CHECK(s.p99 == 25.0);
	CHECK(s.max == 40.0);
	CHECK(s.over20 == 4 && s.over33 == 1);
	CHECK(sfxt::game::MeasureSmoothness({}).max == 0.0);
}

} // namespace

int main() {
	Run();
	Smooth();
	std::printf("frame limiter: passed\n");
	return 0;
}
