#pragma once

// The game's DDS pictures as 32-bit BGRA pixels, rows packed, for Ember's textures (the library's TextureUploader takes
// exactly that). The formats are the ones the picker reads (SfxtArchive.hxx): DXT1 (the stage pictures), DXT5 (the
// faces) and 32-bit BGRA (the random stage's icon). Only the part of the picture a card shows is kept, halved with a
// 2x2 box until it fits the side asked for, so a 1024-pixel stage picture costs its card's pixels, not its own.
//
// The bytes come from the player's game folder: the header is checked (ReadDdsHeader) and so is every block's place, so
// a short or lying file is refused, never read past. The standard library only; no exceptions leave this module.

#include "ember/SfxtArchive.hxx"
#include "ember/SfxtPortraits.hxx"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace sfxte::art {

struct Pixels {
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> bgra; // width * height * 4
};

// The `area` of the picture in `dds`, halved until neither side is over `maxSide` (> 0); nullopt for a picture that is
// not one of the formats above, or whose pixels the bytes do not hold.
std::optional<Pixels> DecodeDds(std::span<const std::uint8_t> dds, UvRect area, int maxSide);

// The smallest part of `pixels` that holds every pixel that is not wholly transparent: an emblem drawn at its own shape
// (a Battle Class crown sits small and off centre in its canvas). A picture with no such pixel is returned whole.
Pixels CroppedToInk(const Pixels& pixels);

// The picture `ref` names, from its archive as read (`archive`: ReadEmb of ref.file.path), decoded to at most `maxSide`
// and, with `toInk`, cut to its painted shape (CroppedToInk). Else why not, for a log line: "<file>: <ArchiveError>",
// "<file> <entry>: no entry <entry>" or "<file> <entry>: not a picture Ember decodes".
std::variant<Pixels, std::string> DecodeRef(const Result<Emb>& archive, const ArtRef& ref, int maxSide, bool toInk);

} // namespace sfxte::art
