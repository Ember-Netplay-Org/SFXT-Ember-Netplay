#pragma once

// A costume's figure cut out of the editor's frame (docs/design/EMBER_COSTUMES.md 6.2), the pure half. The capture
// (TwoBackdrops) draws one frame's figure three times: into the game's own scene, whose backdrop is left out, so the
// game's post-processing finishes it over black, and into two targets of Ember's cleared black and white. Per pixel:
//   - coverage: what the figure lets through of the ground is white less black, so alpha = 1 - (white - black), the
//     mean of the three channels; exact for opaque, alpha-blended and multisampled edges alike, with no model of what
//     is figure and what is wall;
//   - colour: the finished frame over black, which is the figure's light premultiplied by its coverage, through the
//     game's own tone, grade and bloom (no curve of Ember's to fit or keep in step), less the lift the grade gives the
//     empty ground where the ground shows through. Light that is added rather than laid over (a sword's glow, bloom
//     around a bright part) shows over black with little coverage: it stays as premultiplied colour above its alpha,
//     a glow on any ground.
// Pure: no Windows, no Direct3D.

#include "preview/PreviewImage.hxx"

#include <optional>

namespace sfxt::preview {

// The cut-out of one frame drawn over black (`black`) and white (`white`), coloured by the game's finished frame of
// the black one (`finished`): premultiplied B, G, R, A. All three the same size; none otherwise.
std::optional<Bgra> SolveCutOut(const Bgra& black, const Bgra& white, const Bgra& finished);

// A premultiplied picture with straight alpha, for a renderer that blends colour by alpha: each colour divided by its
// alpha. Light above its coverage (a glow) takes its brightest channel as its alpha: it then lays its own colour over
// the ground, which on the picker's dark pane is within a few levels of adding it.
Bgra Straighten(const Bgra& premultiplied);

} // namespace sfxt::preview
