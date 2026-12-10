// lab/StateDump (src/lab/StateDump.hxx): a kept image as `<part> #<ordinal> +<offset> <hex>` lines, one per hashed range
// (battle/DumpLines: masked bytes left out, a long range split at kBytesPerLine), under a header naming the frame; and
// the byte diff of two images: the differing parts named with their differing runs at their offsets in the part, both
// values shown.

#include <string>
#include <vector>

#include "battle/DumpLines.hxx"
#include "lab/StateDump.hxx"
#include "test_support.hxx"

using sfxt::battle::ImagePart;
using sfxt::game::ByteRange;

namespace {

void TheFormatIsOneLinePerRange() {
	const std::uint8_t a[] = {0x01, 0x02, 0x03, 0xAB, 0xCD};
	const ByteRange aRanges[] = {{0, 3}, {8, 10}}; // a mask covers 3..8
	std::vector<std::uint8_t> big(sfxt::battle::kBytesPerLine + 2, 0xEE);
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
	                       "Chara::Detail::Actor #1 +0x4 " + std::string(2 * sfxt::battle::kBytesPerLine, 'e') + "\n" +
	                       "Chara::Detail::Actor #1 +0x" + [] {
		                       char hex[16];
		                       std::snprintf(hex, sizeof hex, "%X", static_cast<unsigned>(4 + sfxt::battle::kBytesPerLine));
		                       return std::string(hex);
	                       }() + " eeee\n";
	CHECK_EQ(text, expected);
}

void TheDifferingRunsAreNamedAtTheirOffsets() {
	const std::uint8_t a[] = {1, 2, 3, 4, 5, 6, 7, 8};
	const std::uint8_t b[] = {1, 9, 3, 4, 5, 6, 7, 9};
	const ByteRange ranges[] = {{0x10, 0x14}, {0x40, 0x44}};
	const ImagePart first[] = {{"stream", 0, 7, {}, {}}, {"Chara::Detail::Actor", 0, 1, ranges, a}};
	const ImagePart other[] = {{"stream", 0, 7, {}, {}}, {"Chara::Detail::Actor", 0, 2, ranges, b}};
	CHECK_EQ(sfxt::lab::DescribeByteDifferences(first, other),
	         std::string("Chara::Detail::Actor #0: +0x11..+0x12: 02/09 +0x43..+0x44: 08/09"));
	const ImagePart unkept[] = {{"stream", 0, 7, {}, {}}, {"Chara::Detail::Actor", 0, 2, {}, {}}};
	CHECK_EQ(sfxt::lab::DescribeByteDifferences(first, unkept), std::string("Chara::Detail::Actor #0: (no bytes kept)"));
}

} // namespace

int main() {
	TheFormatIsOneLinePerRange();
	TheDifferingRunsAreNamedAtTheirOffsets();
	return 0;
}
