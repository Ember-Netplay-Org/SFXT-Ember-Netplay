#include "Hitch.hxx"

#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "Sfxt.hxx"

namespace sfxt::hitch {
namespace {

int64_t Now() {
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return t.QuadPart;
}

double TicksPerMs() {
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	return f.QuadPart / 1000.0;
}

const double kThresholdMs = net::HitchThresholdMs(getenv("SFXT_HITCH_MS"));
// A timer runs inside the simulated frame too: it tests this bool and adds integer ticks, no floating point there.
const bool kOn = kThresholdMs > 0;

// Past the gate's burst, one line every 2 s.
constexpr double kEveryMs = 2000;

struct State {
	net::FrameProfile profile{TicksPerMs()};
	net::HitchGate gate{static_cast<int64_t>(kEveryMs * TicksPerMs())};
	net::FrameStats stats; // this System's frames since the last profile line
	const void* system = nullptr;
};

// The game thread's, once it ran a battle update. Only that thread touches the State.
std::atomic<DWORD> g_thread{0};

State& Profile() {
	static State state;
	return state;
}

bool OnGameThread() {
	const DWORD thread = g_thread.load(std::memory_order_relaxed);
	return thread && thread == GetCurrentThreadId();
}

} // namespace

Timer::Timer(net::FramePart part) : on_(kOn && OnGameThread()) {
	if (on_) Profile().profile.Enter(part, Now());
}

Timer::~Timer() {
	if (on_) Profile().profile.Leave(Now());
}

bool On() {
	return kOn;
}

void UpdateBegin(const void* system) {
	if (!kOn) return;
	if (!g_thread.load(std::memory_order_relaxed)) g_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
	if (!OnGameThread()) return;
	State& s = Profile();
	const int64_t now = Now();
	const std::optional<net::FrameSample> frame = s.profile.UpdateBegin(now, system);
	if (system != s.system) {
		if (!s.stats.Empty()) Log("%s", s.stats.Line().c_str()); // the System that ended: the rest of its frames
		s.stats = {};
		s.system = system;
		s.gate.Reset();
	}
	if (frame && frame->battle) {
		s.stats.Add(*frame);
		if (s.stats.Due()) {
			Log("%s", s.stats.Line().c_str());
			s.stats = {};
		}
	}
	if (!frame || !net::IsHitch(*frame, kThresholdMs) || !s.gate.Allow(now)) return;
	Log("%s", net::HitchLine(*frame, s.gate.TakeSkipped()).c_str());
}

void UpdateEnd(int battle, int frame, const char* scene) {
	if (kOn && OnGameThread()) Profile().profile.UpdateEnd(Now(), battle, frame, scene);
}

void Resimulated() {
	if (kOn && OnGameThread()) Profile().profile.Resimulated();
}

} // namespace sfxt::hitch
