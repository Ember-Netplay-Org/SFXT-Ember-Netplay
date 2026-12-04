#pragma once

// SFXT_GRAB=1, a developer switch: a harness writes a name into <data dir>\grab.txt and the next presented frame, as the
// player sees it (the game and Ember's shell), is written as <data dir>\grabs\<name>.png, with a "grab:" line in
// sfxt.log. The frame is read through the game's own device, so a grab needs no window on screen, no focus and no
// compositor: copies on one machine grab their own frames side by side. Game thread.

struct IDirect3DDevice9;

namespace sfxt::devgrab {

// What EmberHost calls once a frame is drawn (SidecarLayer::frameDrawn); null when SFXT_GRAB is not set.
using FrameDrawn = void (*)(IDirect3DDevice9* device);
FrameDrawn Hook();

} // namespace sfxt::devgrab
