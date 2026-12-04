#pragma once

// A costume's picture taken from the frame the game has drawn (docs/design/EMBER_COSTUMES.md, "The pass"): the back
// buffer read through the device (resolved first when it is multisampled), the Customize editor's model box cropped and
// shrunk to the stored size. Called with each presented frame before Ember draws on it. Game thread.

#include "preview/PreviewImage.hxx"

#include <optional>
#include <string>

struct IDirect3DDevice9;

namespace sfxt::preview {

// The picture, or none with the reason in *why.
std::optional<Bgra> TakeLookPicture(IDirect3DDevice9* device, std::string* why);
// The whole frame as it is drawn now (the developer's grab), or none with the reason in *why.
std::optional<Bgra> ReadFrame(IDirect3DDevice9* device, std::string* why);

} // namespace sfxt::preview
