// battle/DumpLines (src/battle/DumpLines.hxx): a part's hashed bytes as `<part> #<ordinal> +<offset> <hex>` lines, and the
// lines of several parts kept to a room: whole parts only, a part that does not fit left out and the ones after it still
// tried; a part the hash read nothing of has no lines, and one cut for its image's room is counted.

#include <string>
#include <vector>

#include "battle/DumpLines.hxx"
#include "test_support.hxx"

using sfxt::battle::DumpLines;
using sfxt::battle::DumpText;
using sfxt::battle::ImagePart;
using sfxt::game::ByteRange;

namespace {

void WholePartsFitTheRoom() {
	const std::uint8_t small[] = {0x01, 0x02};
	const std::vector<std::uint8_t> big(100, 0xEE);
	const ByteRange smallRange[] = {{0x10, 0x12}};
	const ByteRange bigRange[] = {{0, 100}};
	const ImagePart parts[] = {
		{"E2 fighter tail", 0, 1, smallRange, small},
		{"E2 fighter tail", 1, 2, bigRange, big},
		{"E2 fighter tail", 2, 0, {}, {}, true},
		{"E2 fighter tail", 3, 3, smallRange, small},
		{"E2 fighter tail", 4, 4, {}, {}, false, std::nullopt, 0, true},
	};
	const std::string one = "E2 fighter tail #0 +0x10 0102\n";
	DumpText text = DumpLines(parts, 2 * one.size());
	CHECK_EQ(text.lines, one + "E2 fighter tail #3 +0x10 0102\n");
	CHECK_EQ(text.left, std::size_t{1});
	CHECK_EQ(text.cut, std::size_t{1});

	text = DumpLines(parts, 1 << 20);
	CHECK_EQ(text.left, std::size_t{0});
	CHECK(text.lines.find("#2") == std::string::npos && text.lines.find("#4") == std::string::npos);
	// The long range runs on over two lines at kBytesPerLine.
	CHECK(text.lines.find("E2 fighter tail #1 +0x40 ") != std::string::npos);
}

} // namespace

int main() {
	WholePartsFitTheRoom();
	return 0;
}
