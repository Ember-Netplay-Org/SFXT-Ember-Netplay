#include "battle/DumpLines.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::battle {

void AppendHex(std::string& out, std::span<const std::uint8_t> bytes) {
	static constexpr char kDigits[] = "0123456789abcdef";
	for (const std::uint8_t b : bytes) {
		out += kDigits[b >> 4];
		out += kDigits[b & 15];
	}
}

void AppendDumpLines(std::string& out, const ImagePart& part) {
	if (part.bytes.empty()) return;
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

DumpText DumpLines(std::span<const ImagePart> parts, std::size_t room) {
	DumpText text;
	std::string one;
	for (const ImagePart& part : parts) {
		if (part.cut) {
			++text.cut;
			continue;
		}
		one.clear();
		AppendDumpLines(one, part);
		if (text.lines.size() + one.size() > room) {
			++text.left;
			continue;
		}
		text.lines += one;
	}
	return text;
}

} // namespace sfxt::battle
