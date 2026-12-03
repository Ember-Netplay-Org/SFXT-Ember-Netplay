#pragma once

// lab/StateDump (docs/design/EMBER_ROLLBACK_CORE.md section 5.4): a kept save image as text, for diffing two of them by
// hand or with `diff` after a synctest mismatch (the lab writes the first-played and the replayed image of the frame that
// differs). One line per hashed byte range of every part, in the order the hash read them:
//
//     # sfxt state dump: frame 1234, replayed
//     Chara::Detail::Actor #0 +0x4 0a0b0c0d...
//     E2 fighter tail #1 +0x0 ...
//
// `<part> #<ordinal> +<offset in the part, hex> <bytes, lowercase hex>`: the part as BattleImages names it (a memento
// class with its place among that class's entries, a gap region by its row, the sim stream), masked bytes left out (a
// range ends where a mask starts). The same parts in the same order in two dumps of one battle, so a line diff lines
// up. A range longer than kBytesPerLine continues on the next line at its offset. Includes: battle/ (BattleImages).

#include <filesystem>
#include <span>
#include <string>

#include "battle/BattleImages.hxx"

namespace sfxt::lab {

constexpr std::size_t kBytesPerLine = 64;

std::string FormatStateDump(int frame, const char* label, std::span<const battle::ImagePart> parts);
// Writes the text to `path`; false when the file could not be written.
bool WriteStateDump(const std::filesystem::path& path, const std::string& text);

} // namespace sfxt::lab
