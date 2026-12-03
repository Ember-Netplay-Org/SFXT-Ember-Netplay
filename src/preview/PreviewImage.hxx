#pragma once

// The developer's preview capture, its pure half (docs/design/EMBER_COSTUME_PREVIEWS.md, the proof of concept): where a
// viewer's model is in a frame at any resolution, the crop, the shrink to a thumbnail, the PNG, and the capture
// command a harness writes. No Windows and no Direct3D: PreviewCapture.cxx reads the frame.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::preview {

// A picture in memory: rows top to bottom, four bytes a pixel in B, G, R, A order (Direct3D's X8R8G8B8 and A8R8G8B8).
struct Bgra {
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> pixels; // width * height * 4
};

struct Rect {
	int x = 0, y = 0, width = 0, height = 0;
};

// Where a viewer shows its model, in units of the height of the frame's 16:9 stage (the largest centred 16:9 rectangle
// in the frame): the box's centre from the frame's centre, its top from the stage's top, its width and its height. The
// Customize editor lays out its panels and its model on that stage: at 1280x720 and 1600x900 the same picture, at
// 1280x1024 the same picture 1280 wide with bands above and below (EMBER_COSTUME_PREVIEWS.md section 6). Frames wider
// than 16:9 are taken to add room at the sides (not seen).
struct ViewerBox {
	double centreX = 0, top = 0, width = 0, height = 0;
};

// The box in a frame's pixels, clipped to the frame; nullopt when nothing of it is inside.
std::optional<Rect> PlaceBox(const ViewerBox& box, int frameWidth, int frameHeight);

// The part of `frame` inside `rect` (which PlaceBox has clipped).
Bgra Crop(const Bgra& frame, const Rect& rect);

// An area average down to `height` rows, the width in proportion; a picture already that small is kept as it is.
Bgra Shrink(const Bgra& picture, int height);

// An 8-bit RGB PNG of the picture (the back buffer's alpha is not coverage, so it is dropped).
std::vector<std::uint8_t> EncodePng(const Bgra& picture);

// One command of capture.txt: `<name> [box=<centreX>,<top>,<width>,<height>] [burst=<count>,<every>]`. The name is
// the files' (letters, digits, '-' and '_'); the box defaults to kDefaultBox; a burst takes `count` thumbnails, one
// every `every` frames, from the frame the command is taken on (how long a look takes to appear).
struct CaptureCommand {
	std::string name;
	ViewerBox box;
	int count = 1;
	int every = 1;
};
// The Customize editor's model, 4:5, measured on its frames at 1600x900, 1280x720 and 1280x1024 (Ryu, Ken, Chun-Li).
inline constexpr ViewerBox kDefaultBox{0.50, 0.22, 0.608, 0.76};
// The thumbnails' height in pixels.
inline constexpr int kThumbnailHeight = 240;
std::optional<CaptureCommand> ParseCaptureCommand(std::string_view text);

} // namespace sfxt::preview
