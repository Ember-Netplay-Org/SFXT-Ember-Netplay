#pragma once

// SFXT_GRAB=1, a developer switch: a harness writes a request into <data dir>\grab.txt and the presented frames, as the
// player sees them (the game and Ember's shell), are read through the game's own device, so a grab needs no window on
// screen, no focus and no compositor: copies on one machine grab their own frames side by side. Game thread. Requests:
//
//   <name>                          the next presented frame as <data dir>\grabs\<name>.png ("grab:" line in sfxt.log)
//   stream <name> <frames> [width]  every presented frame from the next one on, `frames` of them, shrunk to
//                                   `width` pixels wide (default 640, the height kept in proportion; a box filter), into
//                                   <data dir>\grabs\<name>.frames: "SFXTFRM1", then per frame a FrameRecord and its
//                                   width * height * 3 bytes (RGB, top row first), written by a thread of its own. The
//                                   record carries the present's number and the battle frame shown (the lab's present
//                                   probe, src/lab/PresentProbe), so the frames line up with the probe's "rollback:"
//                                   lines. The frame is copied to a system-memory surface (it outlives a device reset)
//                                   and shrunk there. tools/frame-stream.py reads the file.

#include <cstdint>

struct IDirect3DDevice9;

namespace sfxt::devgrab {

// What the frame being presented showed: from the present probe (src/lab/PresentProbe) in lab builds, else the
// present's number alone (the composition root, src/sfxt/Sidecar.cxx, counts).
struct FrameTag {
	std::uint32_t present = 0;
	std::int32_t shown = -1;      // the battle frame shown (a netplay battle's probe, or the in-game lab), else -1
	std::int32_t spawnClock = -1; // the battle state's own clock, -1 outside one
};

// One streamed frame's header in the .frames file (little-endian, packed as declared).
struct FrameRecord {
	std::uint32_t present;
	std::int32_t shown;
	std::int32_t spawnClock;
	std::uint16_t width, height;
	std::int64_t qpcTicks; // QueryPerformanceCounter at the read
	std::int64_t qpcFrequency;
};
static_assert(sizeof(FrameRecord) == 32);

// SFXT_GRAB is set (read once).
bool On();
// One finished frame, before it is presented (EmberHost's SidecarLayer::frameDrawn, through the composition root): the
// grab or the stream asked for in grab.txt. Only with On().
void Frame(IDirect3DDevice9* device, const FrameTag& tag);

} // namespace sfxt::devgrab
