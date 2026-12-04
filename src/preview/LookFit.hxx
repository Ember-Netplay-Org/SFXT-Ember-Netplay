#pragma once

// How a costume's picture is framed (docs/design/EMBER_COSTUMES.md, "The framing rule"): one rule for every fighter, no
// table of per-fighter offsets. The pass keeps a source grab per costume, a region of the editor's frame larger than the
// widest and tallest figure. The editor's backdrop is static and drawn pixel for pixel the same in every grab, so it is
// the per-pixel mode of the grabs (Backdrop); a figure is what differs from it (FigureBox: weapons, hair, tails and held
// props included). The figure's box is then fitted into the 4:5 picture (FitFigure):
//   - one standing scale for everyone, from a reference standing height (FitRule::standingHeight of the source height);
//   - the feet on one baseline (footMargin above the picture's foot), centred across on the figure's box;
//   - a figure taller than the room under the head margin, or wider than the room inside the side margins, is scaled
//     down to fit all of it;
//   - a figure shorter than smallFigure of the standing room is scaled up, at most maxUpscale times the standing scale,
//     so a mascot still reads as small but is not a speck.
// Deterministic: the same grabs give the same pictures. Pure: no Windows, no Direct3D.

#include "preview/PreviewImage.hxx"

#include <optional>
#include <span>

namespace sfxt::preview {

// The source grab: the editor's model side of its 16:9 stage, from the edge of its panels to the stage's right and from
// the top to the foot, stored at most kSourceHeight rows tall.
inline constexpr ViewerBox kSourceBox{0.521, 0.0, 0.736, 1.0};
inline constexpr int kSourceHeight = 540;

// The backdrop: per pixel, the value most of `grabs` share (exactly, at least twice); a pixel no value repeats in is
// unknown (alpha 0). All grabs the same size, or none.
std::optional<Bgra> Backdrop(std::span<const Bgra* const> grabs);

// A pixel belongs to the figure when a channel differs from the known backdrop by more than this, and it is not the
// backdrop evenly darkened (a shadow: every channel's share of the backdrop's within this spread).
inline constexpr int kFigureThreshold = 24;
inline constexpr double kShadowSpread = 0.08;
enum class BoxDoubt {
	None,
	TouchesEdge, // the figure reaches the grab's left, right or bottom edge: part of it may be outside
	TooSmall,    // under 2 % of the grab's height or width: not a figure
	TooLarge,    // nearly the whole grab
};
struct FigureFound {
	Rect box;
	BoxDoubt doubt = BoxDoubt::None;
};
// The box of the pixels that differ from the backdrop, rows and columns with fewer than two such pixels left out (specks);
// none when nothing differs.
std::optional<FigureFound> FigureBox(const Bgra& grab, const Bgra& backdrop);

struct FitRule {
	int width = 256, height = 320;      // the picture
	double headMargin = 0.06;           // of the picture's height, above a standing figure's head
	double footMargin = 0.05;           // of the picture's height, under every figure's feet
	double sideMargin = 0.03;           // of the picture's width, each side
	double standingHeight = 0.62;       // a standing figure's height, of the source grab's height
	double smallFigure = 0.6;           // a figure under this share of the standing room is scaled up
	double maxUpscale = 1.6;            // at most this times the standing scale
	int version = 1;                    // the rule's version, in the pictures' cache stamp
};
// Where the picture takes its pixels: picture pixel (x, y) shows grab pixel (left + x / scale, top + y / scale).
struct Fit {
	double scale = 1, left = 0, top = 0;
};
Fit FitFigure(const Rect& box, int grabHeight, const FitRule& rule);
// The picture of `grab` under `fit`, `width` x `height`: an area average where it shrinks, bilinear where it grows,
// the grab's edge repeated outside it.
Bgra Resample(const Bgra& grab, const Fit& fit, int width, int height);

} // namespace sfxt::preview
