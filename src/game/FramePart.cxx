#include "FramePart.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {
FrameBeat s_frames;
} // namespace

const char* Name(FramePart part) {
	switch (part) {
	case FramePart::Game: return "the game's own code";
	case FramePart::BattleUpdate: return "a battle update";
	case FramePart::NetplayPoll: return "the frame end's netplay poll";
	case FramePart::LimiterWait: return "the frame limiter";
	case FramePart::EmberTick: return "Ember's tick (runtime, room, helper I/O)";
	case FramePart::OverlayDraw: return "the overlay's draw";
	}
	return "?";
}

const FrameBeat& Frames() {
	return s_frames;
}

InPart::InPart(FramePart part) : before_(s_frames.part.exchange(part)) {}

InPart::~InPart() {
	s_frames.part = before_;
}

void FrameEndReached() {
	s_frames.thread = GetCurrentThreadId();
	++s_frames.frameEnds;
}

} // namespace sfxt::game
