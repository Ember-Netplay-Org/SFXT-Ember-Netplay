// preview/PreviewImage (src/preview/PreviewImage.hxx): the viewer box in a frame's pixels at several sizes and aspects,
// clipped; the crop; the area-average shrink; the PNG (signature, chunk order, the image data inflating to the rows; RGB
// and RGBA);
// capture.txt's commands.

#include <zlib.h>

#include <cstdint>
#include <string>
#include <vector>

#include "preview/PreviewImage.hxx"
#include "test_support.hxx"

using namespace sfxt::preview;

namespace {

bool operator==(const Rect& a, const Rect& b)
{
	return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

Bgra Solid(int width, int height, std::uint8_t b, std::uint8_t g, std::uint8_t r)
{
	Bgra out{width, height, {}};
	for (int i = 0; i < width * height; ++i) out.pixels.insert(out.pixels.end(), {b, g, r, 255});
	return out;
}

std::uint32_t BigEndian(const std::vector<std::uint8_t>& bytes, std::size_t at)
{
	return std::uint32_t(bytes[at]) << 24 | std::uint32_t(bytes[at + 1]) << 16 | std::uint32_t(bytes[at + 2]) << 8 | bytes[at + 3];
}

void TheBoxScalesWithTheHeightAndStaysCentred()
{
	const ViewerBox box{0.0, 0.1, 0.5, 0.8};
	CHECK(*PlaceBox(box, 1280, 720) == (Rect{460, 72, 360, 576}));
	CHECK(*PlaceBox(box, 1920, 1080) == (Rect{690, 108, 540, 864}));
	// A wider frame adds room at the sides: the box keeps its size and its centre.
	CHECK(*PlaceBox(box, 2560, 1080) == (Rect{1010, 108, 540, 864}));
	// A narrower one (4:3) has a 1440x810 stage with bands above and below: the box follows the stage.
	CHECK(*PlaceBox(box, 1440, 1080) == (Rect{518, 216, 405, 648}));
	// Off centre, and clipped at the frame's edge.
	CHECK(*PlaceBox({0.8, 0.0, 0.5, 1.2}, 1280, 720) == (Rect{1036, 0, 244, 720}));
	CHECK(!PlaceBox({2.0, 0.0, 0.5, 1.0}, 1280, 720));
}

void TheCropTakesTheRectsPixels()
{
	Bgra frame = Solid(4, 3, 0, 0, 0);
	frame.pixels[(1 * 4 + 2) * 4] = 9; // pixel (2, 1), blue
	const Bgra part = Crop(frame, {2, 1, 2, 2});
	CHECK_EQ(part.width, 2);
	CHECK_EQ(part.height, 2);
	CHECK_EQ(int(part.pixels[0]), 9);
	CHECK_EQ(int(part.pixels[4]), 0);
}

void TheShrinkAveragesAreas()
{
	Bgra picture = Solid(4, 4, 0, 0, 0);
	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 2; ++x) picture.pixels[(y * 4 + x) * 4 + 2] = 200; // the top-left quarter red
	const Bgra small = Shrink(picture, 2);
	CHECK_EQ(small.width, 2);
	CHECK_EQ(small.height, 2);
	CHECK_EQ(int(small.pixels[2]), 200);
	CHECK_EQ(int(small.pixels[4 + 2]), 0);
	// Never enlarged.
	CHECK_EQ(Shrink(picture, 8).height, 4);
}

void ThePngHasItsChunksAndRows()
{
	const Bgra picture = Solid(3, 2, 10, 20, 30);
	const std::vector<std::uint8_t> png = EncodePng(picture, PngChannels::Rgb);
	const std::vector<std::uint8_t> signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
	CHECK(std::equal(signature.begin(), signature.end(), png.begin()));
	CHECK_EQ(BigEndian(png, 8), 13u);
	CHECK_EQ(std::string(png.begin() + 12, png.begin() + 16), std::string("IHDR"));
	CHECK_EQ(BigEndian(png, 16), 3u);
	CHECK_EQ(BigEndian(png, 20), 2u);
	CHECK_EQ(int(png[24]), 8);
	CHECK_EQ(int(png[25]), 2);
	const std::size_t idat = 8 + 12 + 13;
	CHECK_EQ(std::string(png.begin() + idat + 4, png.begin() + idat + 8), std::string("IDAT"));
	const std::uint32_t length = BigEndian(png, idat);
	CHECK_EQ(BigEndian(png, idat + 8 + length), static_cast<std::uint32_t>(crc32(0, png.data() + idat + 4, 4 + length)));
	std::vector<std::uint8_t> rows(2 * (1 + 3 * 3));
	uLongf size = static_cast<uLongf>(rows.size());
	CHECK_EQ(uncompress(rows.data(), &size, png.data() + idat + 8, length), Z_OK);
	CHECK_EQ(size, static_cast<uLongf>(rows.size()));
	// Filter Sub: the first pixel as it is, then each byte less the one on its left.
	CHECK(rows == (std::vector<std::uint8_t>{1, 30, 20, 10, 0, 0, 0, 0, 0, 0, 1, 30, 20, 10, 0, 0, 0, 0, 0, 0}));
	CHECK_EQ(std::string(png.end() - 8, png.end() - 4), std::string("IEND"));
}

// What EncodePng writes, DecodePng reads back pixel for pixel (opaque); anything else is refused whole.
void ThePngReadsBack()
{
	Bgra picture{5, 3, std::vector<std::uint8_t>(5 * 3 * 4)};
	for (std::size_t i = 0; i < picture.pixels.size(); ++i) picture.pixels[i] = static_cast<std::uint8_t>(i % 4 == 3 ? 0xFF : i * 37 + 11);
	const std::vector<std::uint8_t> png = EncodePng(picture, PngChannels::Rgb);
	const std::optional<Bgra> back = DecodePng(png);
	CHECK(back && back->width == 5 && back->height == 3 && back->pixels == picture.pixels);
	CHECK(!DecodePng({}));
	for (std::size_t cut = 0; cut + 1 < png.size(); cut += 7) CHECK(!DecodePng(std::span(png.data(), cut)));
	std::vector<std::uint8_t> grey = png;
	grey[25] = 0; // colour type 0: not what EncodePng writes
	CHECK(!DecodePng(grey));
}

// A cut-out keeps its alpha: colour type 6, four bytes a pixel, every pixel read back as written; an RGB file reads
// as opaque whatever the picture's alpha was.
void ThePngKeepsAlphaWhenAsked()
{
	Bgra picture{5, 3, std::vector<std::uint8_t>(5 * 3 * 4)};
	for (std::size_t i = 0; i < picture.pixels.size(); ++i) picture.pixels[i] = static_cast<std::uint8_t>(i * 53 + 7);
	const std::vector<std::uint8_t> png = EncodePng(picture, PngChannels::Rgba);
	CHECK_EQ(int(png[25]), 6);
	const std::optional<Bgra> back = DecodePng(png);
	CHECK(back && back->width == 5 && back->height == 3 && back->pixels == picture.pixels);
	const std::optional<Bgra> opaque = DecodePng(EncodePng(picture, PngChannels::Rgb));
	CHECK(opaque.has_value());
	for (std::size_t i = 0; i < picture.pixels.size(); ++i) CHECK_EQ(int(opaque->pixels[i]), i % 4 == 3 ? 0xFF : int(picture.pixels[i]));
}

} // namespace

int main()
{
	TheBoxScalesWithTheHeightAndStaysCentred();
	TheCropTakesTheRectsPixels();
	TheShrinkAveragesAreas();
	ThePngHasItsChunksAndRows();
	ThePngReadsBack();
	ThePngKeepsAlphaWhenAsked();
	return 0;
}
