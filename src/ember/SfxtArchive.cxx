#include "ember/SfxtArchive.hxx"

#include "common/BoundedRead.hxx"
#include "common/Inflate.hxx"

#include <algorithm>
#include <cstring>

namespace sfxte::art {

namespace {

constexpr std::size_t kEmzHeader = 16;
constexpr std::size_t kEmbHeader = 32;
constexpr std::size_t kDdsHeader = 128;
constexpr int kMaxDdsSide = 16384;

bool StartsWith(std::span<const std::uint8_t> bytes, const char (&magic)[5])
{
	return bytes.size() >= 4 && std::memcmp(bytes.data(), magic, 4) == 0;
}

// The little-endian word at `offset`. Every caller has checked the buffer holds it; one that does not reads 0, never
// past the end. Subtracted, never added: an offset near the top of size_t cannot wrap past the check.
std::uint32_t WordAt(std::span<const std::uint8_t> bytes, std::size_t offset)
{
	if (offset > bytes.size() || bytes.size() - offset < 4) return 0;
	const std::uint8_t* p = bytes.data() + offset;
	return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}

// The NUL-terminated name at `offset`, if it ends inside `bytes` within kMaxNameBytes.
std::optional<std::string> NameAt(std::span<const std::uint8_t> bytes, std::size_t offset)
{
	if (offset >= bytes.size()) return std::nullopt;
	const std::size_t room = std::min(bytes.size() - offset, kMaxNameBytes + 1);
	const auto* first = bytes.data() + offset;
	const auto* end = std::find(first, first + room, std::uint8_t{0});
	if (end == first + room) return std::nullopt;
	return std::string(first, end);
}

// The entry of the table row `row`: its offset counts from the row itself.
std::optional<EmbEntry> EntryAt(std::span<const std::uint8_t> bytes, std::size_t row)
{
	const std::size_t offset = WordAt(bytes, row), size = WordAt(bytes, row + 4);
	if (offset > bytes.size() - row) return std::nullopt;
	const std::size_t start = row + offset;
	if (size > bytes.size() - start) return std::nullopt;
	return EmbEntry{{}, start, size};
}

} // namespace

const char* Describe(ArchiveError error)
{
	switch (error) {
	case ArchiveError::Missing: return "missing";
	case ArchiveError::Unreadable: return "unreadable";
	case ArchiveError::TooLarge: return "too large";
	case ArchiveError::NotAnArchive: return "not an archive";
	case ArchiveError::Corrupt: return "corrupt";
	}
	return "unknown";
}

Result<Bytes> Expand(Bytes file)
{
	if (!StartsWith(file, "#EMZ")) return file;
	if (file.size() < kEmzHeader) return ArchiveError::Corrupt;
	const std::size_t size = WordAt(file, 8), start = WordAt(file, 12);
	if (size == 0 || size > kMaxExpandedBytes || start < kEmzHeader || start >= file.size()) return ArchiveError::Corrupt;
	Bytes expanded;
	if (!sf4e::zinflate::InflateBounded(file.data() + start, file.size() - start, sf4e::zinflate::Format::Raw,
		    kMaxExpandedBytes, expanded, size))
		return ArchiveError::Corrupt;
	return expanded;
}

Result<Bytes> ReadGameFile(const std::filesystem::path& path)
{
	using sf4e::durable::ReadStatus;
	auto read = sf4e::durable::ReadBounded(path, kMaxFileBytes);
	switch (read.status) {
	case ReadStatus::Read: return Expand(std::move(read.bytes));
	case ReadStatus::Missing: return ArchiveError::Missing;
	case ReadStatus::TooLarge: return ArchiveError::TooLarge;
	case ReadStatus::CannotOpen:
	case ReadStatus::CannotRead: break;
	}
	return ArchiveError::Unreadable;
}

Result<Emb> Emb::Parse(Bytes bytes)
{
	if (!StartsWith(bytes, "#EMB")) return ArchiveError::NotAnArchive;
	if (bytes.size() < kEmbHeader) return ArchiveError::Corrupt;
	const std::size_t count = WordAt(bytes, 12), table = WordAt(bytes, 24), names = WordAt(bytes, 28);
	if (count > kMaxEntries || table < kEmbHeader || table > bytes.size() || count * 8 > bytes.size() - table)
		return ArchiveError::Corrupt;
	if (names && (names < kEmbHeader || names > bytes.size() || count * 4 > bytes.size() - names))
		return ArchiveError::Corrupt;
	std::vector<EmbEntry> entries;
	entries.reserve(count);
	for (std::size_t i = 0; i < count; ++i) {
		auto entry = EntryAt(bytes, table + i * 8);
		if (!entry) return ArchiveError::Corrupt;
		if (names) {
			auto name = NameAt(bytes, WordAt(bytes, names + i * 4));
			if (!name) return ArchiveError::Corrupt;
			entry->name = std::move(*name);
		}
		entries.push_back(std::move(*entry));
	}
	return Emb(std::move(bytes), std::move(entries));
}

const EmbEntry* Emb::Find(std::string_view name) const
{
	const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const EmbEntry& e) { return e.name == name; });
	return found == entries_.end() ? nullptr : &*found;
}

std::span<const std::uint8_t> Emb::Data(const EmbEntry& entry) const
{
	if (entry.offset > bytes_.size() || entry.size > bytes_.size() - entry.offset) return {};
	return std::span<const std::uint8_t>(bytes_).subspan(entry.offset, entry.size);
}

Result<Emb> ReadEmb(const std::filesystem::path& path)
{
	auto bytes = ReadGameFile(path);
	if (auto* error = std::get_if<ArchiveError>(&bytes)) return *error;
	return Emb::Parse(std::move(std::get<Bytes>(bytes)));
}

std::optional<DdsHeader> ReadDdsHeader(std::span<const std::uint8_t> dds)
{
	if (dds.size() < kDdsHeader || !StartsWith(dds, "DDS ") || WordAt(dds, 4) != 124) return std::nullopt;
	const std::uint32_t height = WordAt(dds, 12), width = WordAt(dds, 16), flags = WordAt(dds, 80);
	if (width == 0 || height == 0 || width > kMaxDdsSide || height > kMaxDdsSide) return std::nullopt;
	constexpr std::uint32_t kFourCc = 0x4, kRgb = 0x40;
	PixelFormat format = PixelFormat::Other;
	if (flags & kFourCc) {
		const auto code = dds.subspan(84, 4);
		if (std::memcmp(code.data(), "DXT1", 4) == 0) format = PixelFormat::Dxt1;
		else if (std::memcmp(code.data(), "DXT3", 4) == 0) format = PixelFormat::Dxt3;
		else if (std::memcmp(code.data(), "DXT5", 4) == 0) format = PixelFormat::Dxt5;
	} else if ((flags & kRgb) && WordAt(dds, 88) == 32 && WordAt(dds, 92) == 0xFF0000 && WordAt(dds, 96) == 0xFF00 &&
		WordAt(dds, 100) == 0xFF) {
		format = PixelFormat::Bgra32;
	}
	return DdsHeader{static_cast<int>(width), static_cast<int>(height), format};
}

} // namespace sfxte::art
