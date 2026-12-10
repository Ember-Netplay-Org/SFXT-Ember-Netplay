#pragma once

// lab/StateDump (docs/design/EMBER_ROLLBACK_CORE.md section 5.4): kept save images (battle/BattleImages with its bytes) as
// text. After a synctest mismatch the lab names the differing byte ranges of the two images in its log line
// (DescribeByteDifferences) and writes both images out (FormatStateDump), for diffing by hand or with `diff`: a header
// naming the frame, then every part's lines (battle/DumpLines.hxx has their form):
//
//     # sfxt state dump: frame 1234, replayed
//     Chara::Detail::Actor #0 +0x4 0a0b0c0d...
//
// Includes: battle/ (BattleImages).

#include <filesystem>
#include <span>
#include <string>

#include "battle/BattleImages.hxx"

namespace sfxt::lab {

std::string FormatStateDump(int frame, const char* label, std::span<const battle::ImagePart> parts);
// For each part whose hash differs between the two images (at most a few): its first differing byte runs inside the part,
// with both images' bytes there: "Chara::Detail::Actor #0: +0x1C30..+0x1C34: 01000000/02000000; ...".
std::string DescribeByteDifferences(std::span<const battle::ImagePart> first, std::span<const battle::ImagePart> other);
// Writes the text to `path`; false when the file could not be written.
bool WriteTextFile(const std::filesystem::path& path, const std::string& text);

} // namespace sfxt::lab
