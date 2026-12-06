#pragma once

// The game's M4S text tables, read from bytes that come from the player's game folder and are therefore untrusted:
//
//   #M4S#  the magic (5 bytes), the language in the three bytes after it ("ENG"), then FE FF 18 00 01 00 00 00 (not
//           required), the entry count at +16 and the table's offset at +20 (0x20 in every file seen). The table is
//           `count` rows of 8 bytes, each {u32 key offset, u32 value offset}, both counted from the row itself
//           (absolute = row start + offset). Keys are ASCII and NUL-terminated ("ID_GMC_NAM_0022"); values are
//           UTF-16LE ended by a 0x0000 code unit, starting at an even or odd absolute offset. Values keep their line
//           breaks, placeholders ("[NUMBER]") and tags ("<img src='img://GEM_ATK' ...>") as they are; only the encoding
//           changes.
//
// Every offset and size is checked from the end of the buffer, so no value can wrap or read past it, and each read is
// bounded (kMax*): a hostile file costs at most those bounds. The standard library only; no exceptions leave this
// module, errors are values (art::ArchiveError).

#include "ember/SfxtArchive.hxx"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace sfxte::text {

// The bounds. The largest table lists under a thousand entries, the longest key is under 32 characters and the longest
// value is a few hundred code units.
constexpr std::size_t kMaxEntries = 8192;
constexpr std::size_t kMaxKeyBytes = 128;
constexpr std::size_t kMaxValueUnits = 4096;

// A parsed M4S: key -> UTF-8 value, by key. The first of a duplicated key wins.
class Strings {
public:
	static art::Result<Strings> Parse(art::Bytes bytes);
	// The value of `key`, or nullopt.
	std::optional<std::string_view> Find(std::string_view key) const;
	std::size_t Size() const { return entries_.size(); }

private:
	Strings() = default;
	std::map<std::string, std::string> entries_;
};

// Locate(gameRoot, "<LANG>/" + relative) -- the patch layer over the resource layer -- then the bounded read, then
// Strings::Parse. Missing when neither layer has the file.
art::Result<Strings> ReadStrings(const std::filesystem::path& gameRoot, std::string_view language,
	std::string_view relative);

} // namespace sfxte::text