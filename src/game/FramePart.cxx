#include "FramePart.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {
FrameBeat s_frames;
// Game thread only: the time of the part running since `since`, the current frame's sums and the last frame's.
std::int64_t s_since;
std::array<double, kFrameParts> s_frame{}, s_last{};

double TickMs() {
	static const double ms = [] {
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		return 1000.0 / static_cast<double>(frequency.QuadPart);
	}();
	return ms;
}

// The running part's time up to now goes to its sum; the next starts now.
void Switch(FramePart from) {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (s_since) s_frame[static_cast<std::size_t>(from)] += static_cast<double>(now.QuadPart - s_since) * TickMs();
	s_since = now.QuadPart;
}
} // namespace

const char* Name(FramePart part) {
	switch (part) {
	case FramePart::Game: return "the game's own code";
	case FramePart::BattleUpdate: return "a battle update";
	case FramePart::NetplayPoll: return "the frame end's netplay poll";
	case FramePart::LimiterWait: return "the frame limiter";
	case FramePart::Present: return "the overlay's present (costumes, the sidecar's frame work)";
	case FramePart::EmberTick: return "Ember's tick (runtime, room, helper I/O)";
	case FramePart::OverlayDraw: return "the overlay's draw";
	}
	return "?";
}

const char* ShortName(FramePart part) {
	static const char* const names[kFrameParts] = {"game", "battle", "poll", "limiter", "present", "ember", "overlay"};
	return names[static_cast<std::size_t>(part)];
}

const FrameBeat& Frames() {
	return s_frames;
}

InPart::InPart(FramePart part) : before_(s_frames.part.exchange(part)) {
	Switch(before_);
}

InPart::~InPart() {
	Switch(s_frames.part.exchange(before_));
}

void FrameEndReached() {
	s_frames.thread = GetCurrentThreadId();
	++s_frames.frameEnds;
	Switch(s_frames.part);
	s_last = s_frame;
	s_frame = {};
}

const std::array<double, kFrameParts>& LastFrameParts() {
	return s_last;
}

} // namespace sfxt::game
