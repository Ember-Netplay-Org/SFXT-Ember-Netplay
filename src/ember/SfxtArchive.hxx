#pragma once

// The game's containers, read from bytes that come from the player's game folder and are therefore untrusted:
//
//   #EMZ  a 16-byte header (magic, a word Ember does not read, the expanded size, the body's offset) and then a raw
//         deflate stream of exactly the expanded size.
//   #EMB  a pack of named files: a 32-byte header (magic, FE FF 20 00, 01 00 01 00, the entry count at +12, the
//         table's offset at +24, the names table's offset at +28 or 0 for none), the table (per entry an offset counted
//         from its own row and a size), and the names (per entry the absolute offset of a NUL-terminated name).
//   DDS   the pictures inside an #EMB (DXT1, DXT5 or 32-bit BGRA, no mips, in the files the picker reads).
//
// A file named .emz may hold an #EMZ, an #EMB already expanded (the Complete PC Fix ships chara_select.emz and
// chara_face.emz that way) or plain text (chara_select's selector_layout.emz), so the reader looks at the magic, never
// at the name. Every offset and size is checked from the end of the buffer, so no value can wrap or read past it, and
// each read is bounded (kMax*): a hostile file costs at most those bounds. docs/design/EMBER_PICKER.md, "Art".
//
// The standard library, zlib, and the Ember library's header-only bounded reader and inflater
// (common/BoundedRead.hxx, common/Inflate.hxx). No exceptions leave this module; errors are values.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sfxte::art {

using Bytes = std::vector<std::uint8_t>;

// Why a file is not usable. Missing is only a path that does not exist; NotAnArchive is a readable file that is not
// what was asked for (text where an #EMB was wanted); Corrupt is one that claims to be and is not (cut short, an
// offset outside it, a stream that does not inflate to its stated size).
enum class ArchiveError { Missing, Unreadable, TooLarge, NotAnArchive, Corrupt };
const char* Describe(ArchiveError error);

template <class T> using Result = std::variant<T, ArchiveError>;

// The bounds. The largest file the picker reads is chara_select.emz (4.7 MB, expanded), the largest archive lists
// 502 entries (title_resource_all.emz) and the longest name is under 64 characters.
constexpr std::size_t kMaxFileBytes = std::size_t{16} << 20;
constexpr std::size_t kMaxExpandedBytes = std::size_t{32} << 20;
constexpr std::size_t kMaxEntries = 4096;
constexpr std::size_t kMaxNameBytes = 255;

// An #EMZ's content, expanded; any other bytes as they are.
Result<Bytes> Expand(Bytes file);
// The whole file at `path` (at most kMaxFileBytes), expanded when it is an #EMZ.
Result<Bytes> ReadGameFile(const std::filesystem::path& path);

struct EmbEntry {
	std::string name; // empty when the archive has no names table
	std::size_t offset = 0;
	std::size_t size = 0;
};

// A parsed #EMB: its bytes and its entries, every one of which lies inside them.
class Emb {
public:
	static Result<Emb> Parse(Bytes bytes);
	const std::vector<EmbEntry>& Entries() const { return entries_; }
	// The first entry of that exact name, or null.
	const EmbEntry* Find(std::string_view name) const;
	// The entry's bytes; empty for an entry that is not this archive's.
	std::span<const std::uint8_t> Data(const EmbEntry& entry) const;

private:
	Emb(Bytes bytes, std::vector<EmbEntry> entries) : bytes_(std::move(bytes)), entries_(std::move(entries)) {}
	Bytes bytes_;
	std::vector<EmbEntry> entries_;
};

// ReadGameFile, then Emb::Parse.
Result<Emb> ReadEmb(const std::filesystem::path& path);

enum class PixelFormat { Dxt1, Dxt3, Dxt5, Bgra32, Other };
struct DdsHeader {
	int width = 0;
	int height = 0;
	PixelFormat format = PixelFormat::Other;
};
// The picture's size and format, if `dds` starts with a DDS header of a picture at most 16384 on a side.
std::optional<DdsHeader> ReadDdsHeader(std::span<const std::uint8_t> dds);

} // namespace sfxte::art
