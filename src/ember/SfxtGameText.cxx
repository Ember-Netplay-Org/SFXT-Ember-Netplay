#include "ember/SfxtGameText.hxx"

#include "ember/SfxtArtFiles.hxx"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace sfxte::text {

namespace {

constexpr std::size_t kM4sHeader = 24; // magic, language, the FE FF 18 00 01 00 00 00 words, count, table offset

// The little-endian word at `offset`. Every caller has checked the buffer holds it; one that does not reads 0, never
// past the end. Subtracted, never added: an offset near the top of size_t cannot wrap past the check.
std::uint32_t WordAt(std::span<const std::uint8_t> bytes, std::size_t offset)
{
	if (offset > bytes.size() || bytes.size() - offset < 4) return 0;
	const std::uint8_t* p = bytes.data() + offset;
	return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}

// The absolute start of a string whose offset is `relative` from the row holding it, if it lies inside `bytes`.
std::optional<std::size_t> StartAt(std::span<const std::uint8_t> bytes, std::size_t row, std::uint32_t relative)
{
	if (relative > bytes.size() - row) return std::nullopt;
	return row + static_cast<std::size_t>(relative);
}

// The key at `start`: ASCII bytes up to a NUL, within kMaxKeyBytes.
std::optional<std::string> KeyAt(std::span<const std::uint8_t> bytes, std::size_t start)
{
	if (start >= bytes.size()) return std::nullopt;
	const std::size_t room = std::min(bytes.size() - start, kMaxKeyBytes);
	const auto* first = bytes.data() + start;
	const auto* nul = std::find(first, first + room, std::uint8_t{0});
	if (nul == first + room) return std::nullopt;
	if (!std::all_of(first, nul, [](std::uint8_t c) { return c > 0 && c < 0x80; })) return std::nullopt;
	return std::string(first, nul);
}

// One UTF-16 code unit from the bytes at `at` (two bytes, little-endian); the caller has checked the buffer holds it.
std::uint32_t UnitAt(std::span<const std::uint8_t> bytes, std::size_t at)
{
	return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8;
}

// What an unpaired surrogate becomes.
constexpr std::uint32_t kReplacement = 0xFFFD;

// The UTF-8 encoding of one code point; surrogates are never passed here, they became kReplacement before this call.
void AppendUtf8(std::string& out, std::uint32_t cp)
{
	if (cp < 0x80) {
		out.push_back(static_cast<char>(cp));
	} else if (cp < 0x800) {
		out.push_back(static_cast<char>(0xC0 | cp >> 6));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	} else if (cp < 0x10000) {
		out.push_back(static_cast<char>(0xE0 | cp >> 12));
		out.push_back(static_cast<char>(0x80 | (cp >> 6 & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	} else {
		out.push_back(static_cast<char>(0xF0 | cp >> 18));
		out.push_back(static_cast<char>(0x80 | (cp >> 12 & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (cp >> 6 & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	}
}

constexpr bool IsHighSurrogate(std::uint32_t unit) { return (unit & 0xFC00) == 0xD800; }
constexpr bool IsLowSurrogate(std::uint32_t unit) { return (unit & 0xFC00) == 0xDC00; }

// The value at `start`: UTF-16 code units up to a 0x0000 one, within kMaxValueUnits, converted to UTF-8. A surrogate
// without its partner (a high one not followed by a low, or a stray low) becomes kReplacement.
std::optional<std::string> ValueAt(std::span<const std::uint8_t> bytes, std::size_t start)
{
	std::string out;
	std::uint32_t high = 0; // a high surrogate seen, its low not yet
	std::size_t at = start;
	std::size_t units = 0;
	while (true) {
		if (at > bytes.size() || bytes.size() - at < 2) return std::nullopt;
		const std::uint32_t unit = UnitAt(bytes, at);
		at += 2;
		if (high && IsLowSurrogate(unit)) {
			AppendUtf8(out, 0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00));
			high = 0;
			continue;
		}
		if (high) { // the high one was unpaired; this unit is read afresh
			AppendUtf8(out, kReplacement);
			high = 0;
		}
		if (unit == 0) return out;
		if (++units > kMaxValueUnits) return std::nullopt;
		if (IsHighSurrogate(unit)) high = unit;
		else AppendUtf8(out, IsLowSurrogate(unit) ? kReplacement : unit);
	}
}

} // namespace

art::Result<Strings> Strings::Parse(art::Bytes bytes)
{
	if (bytes.size() < 5 || std::memcmp(bytes.data(), "#M4S#", 5) != 0) return art::ArchiveError::NotAnArchive;
	if (bytes.size() < kM4sHeader) return art::ArchiveError::Corrupt;
	const std::size_t count = WordAt(bytes, 16), table = WordAt(bytes, 20);
	if (count > kMaxEntries || table < kM4sHeader || table > bytes.size() || count * 8 > bytes.size() - table)
		return art::ArchiveError::Corrupt;
	Strings strings;
	for (std::size_t i = 0; i < count; ++i) {
		const std::size_t row = table + i * 8;
		auto keyAt = StartAt(bytes, row, WordAt(bytes, row));
		auto valueAt = StartAt(bytes, row, WordAt(bytes, row + 4));
		if (!keyAt || !valueAt) return art::ArchiveError::Corrupt;
		const auto key = KeyAt(bytes, *keyAt);
		if (!key) return art::ArchiveError::Corrupt;
		// Every row is parsed, so a file that fails halfway is refused whole, even for a key already seen.
		const auto value = ValueAt(bytes, *valueAt);
		if (!value) return art::ArchiveError::Corrupt;
		strings.entries_.try_emplace(std::move(*key), std::move(*value));
	}
	return strings;
}

std::optional<std::string_view> Strings::Find(std::string_view key) const
{
	const auto found = entries_.find(std::string(key));
	return found == entries_.end() ? std::nullopt : std::optional<std::string_view>{std::string_view{found->second}};
}

art::Result<Strings> ReadStrings(const std::filesystem::path& gameRoot, std::string_view language,
	std::string_view relative)
{
	const auto file = art::Locate(gameRoot, std::string(language) + "/" + std::string(relative));
	if (!file) return art::ArchiveError::Missing;
	auto bytes = art::ReadGameFile(file->path);
	if (auto* error = std::get_if<art::ArchiveError>(&bytes)) return *error;
	return Strings::Parse(std::move(std::get<art::Bytes>(bytes)));
}

} // namespace sfxte::text