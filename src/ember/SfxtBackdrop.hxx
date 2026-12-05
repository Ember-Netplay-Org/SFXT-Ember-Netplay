#pragma once

// SFxT Ember's menu backdrop pictures (docs/design/EMBER_BACKDROP.md): the game's own art behind Ember's menu, as SF4 Ember
// and SFV Ember show theirs. The library's backdrop (ui/MenuBackdrop.hxx) shows them, and the launcher decodes the movie
// frames beside the game (platform/MovieFrameService.hxx); this is only the list. Pure data, for the sidecar, the launcher
// and the tests.

#include "common/MovieFrames.hxx"

namespace sfxte::backdrop {

const sf4e::movie_frames::Catalog& Catalog();

} // namespace sfxte::backdrop
