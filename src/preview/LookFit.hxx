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
// A cut-out's grab: the scene is drawn before the editor's panels, so it reaches from the stage's centre to its right
// (the model stands at 0.50): a wide figure such as Hugo is not cut by the panels' edge.
inline constexpr ViewerBox kCutOutBox{0.4445, 0.0, 0.889, 1.0};

// The backdrop: per pixel, the value most of `grabs` share (exactly, at least twice); a pixel no value repeats in is
// unknown (alpha 0). All grabs the same size, or none.
std::optional<Bgra> Backdrop(std::span<const Bgra* const> grabs);

// A pixel belongs to the figure when a channel differs from the known backdrop by more than this, and it is not the
// backdrop evenly darkened (a shadow: every channel's share of the backdrop's within this spread).
inline constexpr int kFigureThreshold = 24;
inline constexpr double kShadowSpread = 0.08;
// The editor's floor, of the grab's height: every model stands on it; below it are only the floor's shadows (measured:
// Ryu's and Poison's feet end at 0.96, the floor's specks reach the grab's foot).
inline constexpr double kFloorLine = 0.97;
// Figure pixels this close (in both directions) belong to one part: a figure's gaps are bridged, the name tag above it
// stays apart.
inline constexpr int kJoin = 3;
enum class BoxDoubt {
	None,
	TouchesEdge, // the figure reaches the grab's left or right edge: part of it may be outside
	TooSmall,    // under 2 % of the grab's height or width: not a figure
	TooLarge,    // nearly the whole grab
};
struct FigureFound {
	Rect box;
	BoxDoubt doubt = BoxDoubt::None;
};
// The box of the figure: the pixels above the floor that differ from the backdrop, joined into parts, the part with the
// most of them (specks and the name tag's letters stand apart); none when nothing differs.
std::optional<FigureFound> FigureBox(const Bgra& grab, const Bgra& backdrop);

// A cut-out's pixel belongs to the figure from this coverage up (of 255): its faintest edges and glows do not stretch
// the box.
inline constexpr int kCoverageFloor = 8;
// The box of a cut-out's figure (CutOut.hxx): every pixel covered from kCoverageFloor up, exact (the capture draws the
// figure alone); none when nothing is covered.
std::optional<FigureFound> CoverageBox(const Bgra& cutOut);

struct FitRule {
	int width = 256, height = 320;      // the picture
	double headMargin = 0.06;           // of the picture's height, above a standing figure's head
	double footMargin = 0.05;           // of the picture's height, under every figure's feet
	double sideMargin = 0.03;           // of the picture's width, each side
	double standingHeight = 0.62;       // a standing figure's height, of the source grab's height
	double smallFigure = 0.6;           // a figure under this share of the standing room is scaled up
	double maxUpscale = 1.6;            // at most this times the standing scale
	int version = 5;                    // the rule's version, in the pictures' cache stamp (crop.txt)
};
// Where the picture takes its pixels: picture pixel (x, y) shows grab pixel (left + x / scale, top + y / scale).
struct Fit {
	double scale = 1, left = 0, top = 0;
};
// The picture's window stays inside the grab across where the grab is wide enough (shifted off the box's centre rather
// than repeating the grab's edge).
Fit FitFigure(const Rect& box, int grabWidth, int grabHeight, const FitRule& rule);
// What a picture shows where its window reaches outside the grab: the grab's edge repeated (a walled grab: more floor
// and wall), or nothing (a cut-out: a figure the frame's foot cuts ends there, it is not smeared down).
enum class Outside { RepeatEdge, Clear };
// The picture of `grab` under `fit`, `width` x `height`: an area average where it shrinks, bilinear where it grows.
// All four channels, so a premultiplied cut-out resamples as one.
Bgra Resample(const Bgra& grab, const Fit& fit, int width, int height, Outside outside);

} // namespace sfxt::preview
