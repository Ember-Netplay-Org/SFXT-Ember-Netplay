#pragma once

// SFXT_PREVIEW_CAPTURE=1, a developer switch: the proof of concept of docs/design/EMBER_COSTUME_PREVIEWS.md. Not a
// feature and not wired into the picker. A harness writes one command into <data dir>\capture.txt (PreviewImage.hxx
// ParseCaptureCommand); on the next presented frame, as the game drew it and before Ember draws on it, the back buffer
// is read through the device, the viewer's box is cropped and shrunk, and <data dir>\previews\<name>.png (the
// thumbnail) and <name>-full.png (the whole frame) are written, with one "preview:" line in sfxt.log giving the frame's
// size and format, the box in pixels and what each step took. A burst writes <name>-<k>.png instead, and the last
// frame whole. Game thread only (the sidecar turns the render thread off).

struct IDirect3DDevice9;

namespace sfxt::preview {

// What the overlay's host calls with every presented frame (sfxte::SidecarLayer::gameFrame).
using FrameHook = void (*)(IDirect3DDevice9* device);

// The hook when SFXT_PREVIEW_CAPTURE is set, else null (nothing polls capture.txt).
FrameHook CaptureFrameHook();

} // namespace sfxt::preview
