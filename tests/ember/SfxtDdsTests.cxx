// The game's DDS pictures decoded for Ember's textures (src/ember/SfxtDds): DXT1's four- and three-colour blocks, DXT5's
// alpha, 32-bit BGRA, the part a card shows and the halving to the side asked for, and bytes that lie.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtDds.hxx"

#include <array>
#include <cstdint>
#include <vector>

using namespace sfxte::art;
using namespace art_fixtures;

namespace {

// A DDS header of `fourCc` (or 32-bit BGRA with none) and `data` after it.
Bytes Dds(int width, int height, const char* fourCc, const Bytes& data)
{
	Bytes bytes = MakeDds(width, height, fourCc);
	bytes.resize(128);
	bytes.insert(bytes.end(), data.begin(), data.end());
	return bytes;
}

// One DXT1 block: two 565 colours and every pixel's index `index`.
Bytes Dxt1Block(std::uint16_t c0, std::uint16_t c1, int index)
{
	std::uint32_t indices = 0;
	for (int i = 0; i < 16; ++i) indices |= static_cast<std::uint32_t>(index) << (2 * i);
	Bytes block{static_cast<std::uint8_t>(c0), static_cast<std::uint8_t>(c0 >> 8), static_cast<std::uint8_t>(c1),
		static_cast<std::uint8_t>(c1 >> 8), 0, 0, 0, 0};
	PutWord(block, 4, indices);
	return block;
}

std::array<int, 4> PixelAt(const Pixels& pixels, int x, int y)
{
	const std::uint8_t* p = pixels.bgra.data() + (static_cast<std::size_t>(y) * pixels.width + x) * 4;
	return {p[0], p[1], p[2], p[3]};
}

constexpr std::uint16_t kRed = 0xF800, kBlue = 0x001F;
constexpr UvRect kWhole{};

} // namespace

TEST_CASE("a DXT1 block decodes its four colours, and its three and transparent black where the first is the smaller")
{
	const auto red = DecodeDds(Dds(4, 4, "DXT1", Dxt1Block(kRed, kBlue, 0)), kWhole, 64);
	REQUIRE(red);
	CHECK(red->width == 4);
	CHECK(PixelAt(*red, 3, 3) == std::array<int, 4>{0, 0, 255, 255});
	// Index 2 of four colours: two thirds of the first and one of the second.
	const auto mixed = DecodeDds(Dds(4, 4, "DXT1", Dxt1Block(kRed, kBlue, 2)), kWhole, 64);
	CHECK(PixelAt(*mixed, 0, 0) == std::array<int, 4>{85, 0, 170, 255});
	// The first colour the smaller: index 3 is transparent black.
	const auto clear = DecodeDds(Dds(4, 4, "DXT1", Dxt1Block(kBlue, kRed, 3)), kWhole, 64);
	CHECK(PixelAt(*clear, 1, 2) == std::array<int, 4>{0, 0, 0, 0});
}

TEST_CASE("a DXT5 block carries its alpha, and 32-bit BGRA is taken as it is")
{
	// Alpha ends 255 and 0, every index 1 (the second end): the colour opaque red, the alpha 0.
	Bytes block{255, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24};
	const Bytes colour = Dxt1Block(kRed, kBlue, 0);
	block.insert(block.end(), colour.begin(), colour.end());
	const auto dxt5 = DecodeDds(Dds(4, 4, "DXT5", block), kWhole, 64);
	REQUIRE(dxt5);
	CHECK(PixelAt(*dxt5, 2, 1) == std::array<int, 4>{0, 0, 255, 0});
	Bytes bgra;
	for (int i = 0; i < 4; ++i) bgra.insert(bgra.end(), {10, 20, 30, 40});
	const auto plain = DecodeDds(Dds(2, 2, nullptr, bgra), kWhole, 64);
	REQUIRE(plain);
	CHECK(PixelAt(*plain, 1, 1) == std::array<int, 4>{10, 20, 30, 40});
}

TEST_CASE("only the card's part is kept, halved until it fits")
{
	// 8x4 of DXT1: the left block red, the right blue. The right half alone is blue.
	Bytes data = Dxt1Block(kRed, kBlue, 0);
	const Bytes right = Dxt1Block(kBlue, kRed, 0);
	data.insert(data.end(), right.begin(), right.end());
	const auto half = DecodeDds(Dds(8, 4, "DXT1", data), UvRect{.5f, 0, 1, 1}, 64);
	REQUIRE(half);
	CHECK(half->width == 4);
	CHECK(half->height == 4);
	CHECK(PixelAt(*half, 0, 0) == std::array<int, 4>{255, 0, 0, 255});
	// The whole, at most 4 across: halved once, each pixel the mean of four of its side's.
	const auto small = DecodeDds(Dds(8, 4, "DXT1", data), kWhole, 4);
	REQUIRE(small);
	CHECK(small->width == 4);
	CHECK(small->height == 2);
	CHECK(PixelAt(*small, 0, 0) == std::array<int, 4>{0, 0, 255, 255});
	CHECK(PixelAt(*small, 3, 1) == std::array<int, 4>{255, 0, 0, 255});
	// An area outside the picture still keeps one pixel of it.
	const auto outside = DecodeDds(Dds(8, 4, "DXT1", data), UvRect{2, 2, 3, 3}, 64);
	REQUIRE(outside);
	CHECK(outside->width == 1);
	CHECK(outside->height == 1);
}

TEST_CASE("a picture whose bytes are too few, or of another format, is refused")
{
	const Bytes block = Dxt1Block(kRed, kBlue, 0);
	CHECK_FALSE(DecodeDds(Dds(8, 8, "DXT1", block), kWhole, 64));
	CHECK_FALSE(DecodeDds(Dds(4, 4, "DXT5", block), kWhole, 64));
	CHECK_FALSE(DecodeDds(Dds(2, 2, nullptr, Bytes(15, 0)), kWhole, 64));
	CHECK_FALSE(DecodeDds(Dds(4, 4, "DXT3", Bytes(16, 0)), kWhole, 64));
	CHECK_FALSE(DecodeDds(Dds(4, 4, "DXT1", block), kWhole, 0));
	CHECK_FALSE(DecodeDds(Bytes(64, 0), kWhole, 64));
	// Every cut of a good picture is refused or decoded, never read past.
	const Bytes good = Dds(4, 4, "DXT1", block);
	for (std::size_t size = 0; size < good.size(); ++size) CHECK_FALSE(DecodeDds(std::span(good).first(size), kWhole, 64));
}
