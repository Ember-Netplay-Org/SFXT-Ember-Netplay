#include "lab/StateDump.hxx"

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace sfxt::lab {
namespace {

constexpr std::size_t kNamedAtMost = 6;  // parts named
constexpr std::size_t kRunsPerPart = 4;  // differing byte runs named per part
constexpr std::size_t kRunGap = 4;       // runs closer than this are one run
constexpr std::size_t kShownBytes = 8;   // bytes of each side shown per run

void AppendHex(std::string& out, std::span<const std::uint8_t> bytes) {
	static constexpr char kDigits[] = "0123456789abcdef";
	for (const std::uint8_t b : bytes) {
		out += kDigits[b >> 4];
		out += kDigits[b & 15];
	}
}

// The offset in the part of its n-th kept byte.
std::uint32_t OffsetOf(std::span<const game::ByteRange> ranges, std::size_t n) {
	for (const game::ByteRange& r : ranges) {
		const std::size_t size = r.end - r.begin;
		if (n < size) return r.begin + static_cast<std::uint32_t>(n);
		n -= size;
	}
	return 0xFFFFFFFFu;
}

bool SameRanges(const battle::ImagePart& a, const battle::ImagePart& b) {
	return std::equal(a.ranges.begin(), a.ranges.end(), b.ranges.begin(), b.ranges.end(),
	                  [](const game::ByteRange& x, const game::ByteRange& y) { return x.begin == y.begin && x.end == y.end; });
}

// " +0xB..+0xE: <first>/<other>" for the first differing runs of two parts' kept bytes.
std::string ByteRuns(const battle::ImagePart& a, const battle::ImagePart& b) {
	if (a.bytes.empty() || b.bytes.empty()) return " (no bytes kept)";
	if (a.bytes.size() != b.bytes.size() || !SameRanges(a, b))
		return " (the hashed ranges differ: " + std::to_string(a.bytes.size()) + " and " + std::to_string(b.bytes.size()) + " bytes)";
	std::string out;
	std::size_t runs = 0, i = 0;
	const std::size_t n = a.bytes.size();
	while (i < n && runs < kRunsPerPart) {
		if (a.bytes[i] == b.bytes[i]) {
			++i;
			continue;
		}
		std::size_t end = i + 1;
		for (std::size_t j = end; j < n && j < end + kRunGap; ++j) {
			if (a.bytes[j] != b.bytes[j]) end = j + 1;
		}
		char head[48];
		std::snprintf(head, sizeof head, " +0x%X..+0x%X: ", OffsetOf(a.ranges, i), OffsetOf(a.ranges, end - 1) + 1);
		out += head;
		const std::size_t shown = std::min(end - i, kShownBytes);
		AppendHex(out, a.bytes.subspan(i, shown));
		out += '/';
		AppendHex(out, b.bytes.subspan(i, shown));
		++runs;
		i = end;
	}
	return out;
}

} // namespace

std::string FormatStateDump(int frame, const char* label, std::span<const battle::ImagePart> parts) {
	char head[128];
	std::snprintf(head, sizeof head, "# sfxt state dump: frame %d, %s\n", frame, label);
	std::string out = head;
	for (const battle::ImagePart& part : parts) {
		std::size_t at = 0; // into part.bytes
		for (const game::ByteRange& range : part.ranges) {
			for (std::uint32_t offset = range.begin; offset < range.end;) {
				const std::size_t n = std::min<std::size_t>(kBytesPerLine, range.end - offset);
				char prefix[160];
				std::snprintf(prefix, sizeof prefix, "%s #%u +0x%X ", part.what, part.ordinal, offset);
				out += prefix;
				AppendHex(out, part.bytes.subspan(at, n));
				out += '\n';
				at += n;
				offset += static_cast<std::uint32_t>(n);
			}
		}
	}
	return out;
}

std::string DescribeByteDifferences(std::span<const battle::ImagePart> first, std::span<const battle::ImagePart> other) {
	std::string out;
	std::size_t named = 0;
	for (const battle::ImagePart& a : first) {
		const auto b = std::find_if(other.begin(), other.end(),
		                            [&](const battle::ImagePart& o) { return o.what == a.what && o.ordinal == a.ordinal; });
		if (b == other.end() || b->hash == a.hash) continue;
		if (named++ == kNamedAtMost) {
			out += "; ...";
			break;
		}
		char head[160];
		std::snprintf(head, sizeof head, "%s%s #%u:", out.empty() ? "" : "; ", a.what, a.ordinal);
		out += head;
		out += ByteRuns(a, *b);
	}
	return out;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text) {
	std::ofstream file(path, std::ios::binary);
	file.write(text.data(), static_cast<std::streamsize>(text.size()));
	return static_cast<bool>(file);
}

} // namespace sfxt::lab
