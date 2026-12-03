#include "lab/StateDump.hxx"

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace sfxt::lab {

std::string FormatStateDump(int frame, const char* label, std::span<const battle::ImagePart> parts) {
	static constexpr char kDigits[] = "0123456789abcdef";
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
				for (const std::uint8_t b : part.bytes.subspan(at, n)) {
					out += kDigits[b >> 4];
					out += kDigits[b & 15];
				}
				out += '\n';
				at += n;
				offset += static_cast<std::uint32_t>(n);
			}
		}
	}
	return out;
}

bool WriteStateDump(const std::filesystem::path& path, const std::string& text) {
	std::ofstream file(path, std::ios::binary);
	file.write(text.data(), static_cast<std::streamsize>(text.size()));
	return static_cast<bool>(file);
}

} // namespace sfxt::lab
