#include "FramePart.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {

struct PartNames {
	const char* name;
	const char* shortName;
};
constexpr std::array<PartNames, kFrameParts> kNames{{
	{"the game's own code", "game"},
	{"a battle update", "battle"},
	{"the frame end's netplay poll", "poll"},
	{"the frame limiter", "limiter"},
	{"the overlay's present (the sidecar's frame work)", "present"},
	{"the costume pass (the look being grabbed)", "costumes"},
	{"Ember's start (the wait for the helper, the runtime's start)", "start"},
	{"Ember's tick (runtime, room, helper I/O)", "ember"},
	{"the overlay's draw", "overlay"},
}};

FrameBeat s_frames;
// Game thread only: the running part's start, the current frame's sums and the last frame's.
std::int64_t s_since;
std::array<double, kFrameParts> s_frame{}, s_last{};

// The running part's time up to now goes to its sum; the next starts now.
void Switch(FramePart from) {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (s_since) s_frame[static_cast<std::size_t>(from)] += static_cast<double>(now.QuadPart - s_since) * TickMs();
	s_since = now.QuadPart;
}

} // namespace

const char* Name(FramePart part) {
	return part < FramePart::Count ? kNames[static_cast<std::size_t>(part)].name : "?";
}

const char* ShortName(FramePart part) {
	return part < FramePart::Count ? kNames[static_cast<std::size_t>(part)].shortName : "?";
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

void UpdateBegun() {
	s_frames.thread = GetCurrentThreadId();
	++s_frames.updates;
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

double TickMs() {
	static const double ms = [] {
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		return 1000.0 / static_cast<double>(frequency.QuadPart);
	}();
	return ms;
}

} // namespace sfxt::game
