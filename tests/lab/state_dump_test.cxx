// lab/StateDump (src/lab/StateDump.hxx): a kept image as `<part> #<ordinal> +<offset> <hex>` lines, one per hashed range
// (masked bytes left out, a long range split at kBytesPerLine), under a header naming the frame; and battle/BattleImages'
// byte mode, which keeps those bytes and names the differing ranges of two images.

#include <string>
#include <vector>

#include "lab/StateDump.hxx"
#include "test_support.hxx"

using sfxt::battle::ImagePart;
using sfxt::game::ByteRange;

namespace {

void TheFormatIsOneLinePerRange() {
	const std::uint8_t a[] = {0x01, 0x02, 0x03, 0xAB, 0xCD};
	const ByteRange aRanges[] = {{0, 3}, {8, 10}}; // a mask covers 3..8
	std::vector<std::uint8_t> big(sfxt::lab::kBytesPerLine + 2, 0xEE);
	const ByteRange bigRange[] = {{4, static_cast<std::uint32_t>(4 + big.size())}};
	const ImagePart parts[] = {
		{"sim stream", 0, 1, aRanges, a},
		{"Chara::Detail::Actor", 1, 2, bigRange, big},
		{"stale", 0, 0, {}, {}},
	};
	const std::string text = sfxt::lab::FormatStateDump(42, "replayed", parts);
	std::string expected = "# sfxt state dump: frame 42, replayed\n"
	                       "sim stream #0 +0x0 010203\n"
	                       "sim stream #0 +0x8 abcd\n"
	                       "Chara::Detail::Actor #1 +0x4 " + std::string(2 * sfxt::lab::kBytesPerLine, 'e') + "\n" +
	                       "Chara::Detail::Actor #1 +0x" + [] {
		                       char hex[16];
		                       std::snprintf(hex, sizeof hex, "%X", static_cast<unsigned>(4 + sfxt::lab::kBytesPerLine));
		                       return std::string(hex);
	                       }() + " eeee\n";
	CHECK_EQ(text, expected);
}

} // namespace

int main() {
	TheFormatIsOneLinePerRange();
	return 0;
}
