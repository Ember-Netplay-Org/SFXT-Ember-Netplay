#pragma once

// A save image's hashed bytes as text (BattleImages' ImagePart, kept with its bytes): the lab's state dumps
// (lab/StateDump) and a desync report's differing parts (ember/SfxtDesyncReporter) write these lines, tools/refdiff.py and
// tools/desyncpair.py read them. One line per hashed byte range of a part, in the order the hash read them:
//
//     Chara::Detail::Actor #0 +0x4 0a0b0c0d...
//     E2 fighter tail #1 +0x0 ...
//
// `<part> #<ordinal> +<offset in the part, hex> <bytes, lowercase hex>`: the part as BattleImages names it (a memento
// class with its place among that class's entries, a gap region by its row, the sim stream), masked bytes left out (a
// range ends where a mask starts). The same parts in the same order in two images of one battle, so a line diff lines
// up. A range longer than kBytesPerLine continues on the next line at its offset.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "battle/BattleImages.hxx"

namespace sfxt::battle {

constexpr std::size_t kBytesPerLine = 64;

// Appends `bytes` to `out` as lowercase hex, two digits a byte.
void AppendHex(std::string& out, std::span<const std::uint8_t> bytes);
// Appends the lines of `part` to `out` (none for a part with no bytes kept).
void AppendDumpLines(std::string& out, const ImagePart& part);

// The lines of `parts`, whole parts only, in at most `room` characters; a part that does not fit is left out and the
// ones after it are still tried. A part the hash read nothing of (stale, or masked whole) has no lines.
struct DumpText {
	std::string lines;
	std::size_t cut = 0;  // parts whose bytes did not fit their image's room (ImagePart::cut)
	std::size_t left = 0; // parts left out for `room`
};
DumpText DumpLines(std::span<const ImagePart> parts, std::size_t room);

} // namespace sfxt::battle
