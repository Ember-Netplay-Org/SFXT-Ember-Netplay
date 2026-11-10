// Slow battle frames on the game thread (HITCH): net::FrameProfile on the battle System's updates, timed with
// QueryPerformanceCounter, and the `hitch:` line (BUILD_PLAN I10) for a frame over SFXT_HITCH_MS (default 50, 0 off).
// Only the thread that runs the battle updates is timed; a Timer on any other thread does nothing.
#pragma once

#include "net/FrameProfile.hxx"

namespace sfxt::hitch {

// The game thread's time in part while it lives (the parts nest: see FrameProfile).
class Timer {
public:
	explicit Timer(net::FramePart part);
	~Timer();
	Timer(const Timer&) = delete;
	Timer& operator=(const Timer&) = delete;

private:
	bool on_;
};

// The timers run (SFXT_HITCH_MS is not 0): what only the line needs (the scene's name) is worth reading.
bool On();

// The battle System's update starts (UpdateHook): logs the frame before it when it was slow.
void UpdateBegin(const void* system);
// It ends: the battle's number, the GGPO frame (-1: none) and the flow scene's RTTI name, for the line.
void UpdateEnd(int battle, int frame, const char* scene);
// One frame replayed after a rollback.
void Resimulated();

} // namespace sfxt::hitch
