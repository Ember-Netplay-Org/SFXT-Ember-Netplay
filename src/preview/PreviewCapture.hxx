#pragma once

// A costume's source grab taken from the frame the game has drawn (docs/design/EMBER_COSTUMES.md, "The pass"): the
// back buffer read through the device (resolved first when it is multisampled), the Customize editor's model side
// cropped and shrunk to the stored size (the framing rule, LookFit.hxx, makes the picture from it). Called with each presented frame before Ember draws on it. Game thread.

#include "preview/PreviewImage.hxx"

#include <optional>
#include <string>

struct IDirect3DDevice9;

namespace sfxt::preview {

// The source grab of a look (LookFit.hxx kSourceBox, at most kSourceHeight rows), or none with the reason in *why.
std::optional<Bgra> TakeLookSource(IDirect3DDevice9* device, std::string* why);
// The whole frame as it is drawn now (the developer's grab), or none with the reason in *why.
std::optional<Bgra> ReadFrame(IDirect3DDevice9* device, std::string* why);

} // namespace sfxt::preview
