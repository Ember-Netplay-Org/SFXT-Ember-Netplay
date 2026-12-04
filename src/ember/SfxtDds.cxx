#include "ember/SfxtDds.hxx"

#include <algorithm>
#include <array>
#include <cmath>

namespace sfxte::art {

namespace {

constexpr std::size_t kHeader = 128;
using Colour = std::array<std::uint8_t, 4>; // B, G, R, A

std::uint32_t Word(const std::uint8_t* p)
{
	return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}

Colour From565(std::uint16_t c)
{
	const auto scale = [](unsigned value, unsigned bits) { return static_cast<std::uint8_t>(value * 255 / ((1u << bits) - 1)); };
	return {scale(c & 31, 5), scale(c >> 5 & 63, 6), scale(c >> 11, 5), 255};
}

Colour Mix(const Colour& a, const Colour& b, int wa, int wb)
{
	Colour mixed{};
	for (int i = 0; i < 3; ++i) mixed[i] = static_cast<std::uint8_t>((a[i] * wa + b[i] * wb) / (wa + wb));
	mixed[3] = 255;
	return mixed;
}

// A DXT colour block's 16 pixels. `opaque`: DXT5's colour half, which always has four colours; DXT1's has three and
// transparent black where its first colour is not the larger.
std::array<Colour, 16> ColourBlock(const std::uint8_t* block, bool opaque)
{
	const std::uint16_t c0 = static_cast<std::uint16_t>(block[0] | block[1] << 8);
	const std::uint16_t c1 = static_cast<std::uint16_t>(block[2] | block[3] << 8);
	std::array<Colour, 4> palette{From565(c0), From565(c1)};
	if (opaque || c0 > c1) {
		palette[2] = Mix(palette[0], palette[1], 2, 1);
		palette[3] = Mix(palette[0], palette[1], 1, 2);
	} else {
		palette[2] = Mix(palette[0], palette[1], 1, 1);
		palette[3] = {0, 0, 0, 0};
	}
	const std::uint32_t indices = Word(block + 4);
	std::array<Colour, 16> pixels{};
	for (int i = 0; i < 16; ++i) pixels[i] = palette[indices >> (2 * i) & 3];
	return pixels;
}

// DXT5's alpha block: two end values and sixteen 3-bit indices.
std::array<std::uint8_t, 16> AlphaBlock(const std::uint8_t* block)
{
	const int a0 = block[0], a1 = block[1];
	std::array<int, 8> alpha{a0, a1};
	for (int i = 1; i < 7; ++i) {
		if (a0 > a1) alpha[i + 1] = (a0 * (7 - i) + a1 * i) / 7;
		else if (i < 5) alpha[i + 1] = (a0 * (5 - i) + a1 * i) / 5;
	}
	if (a0 <= a1) alpha[6] = 0, alpha[7] = 255;
	std::uint64_t bits = 0;
	for (int i = 0; i < 6; ++i) bits |= std::uint64_t{block[2 + i]} << (8 * i);
	std::array<std::uint8_t, 16> values{};
	for (int i = 0; i < 16; ++i) values[i] = static_cast<std::uint8_t>(alpha[bits >> (3 * i) & 7]);
	return values;
}

// The pixels of `area` (in the picture's pixels, inside it), read block by block or pixel by pixel: only the blocks the
// area covers are decoded. Nullopt where the bytes after the header are too few for the whole picture.
struct Area {
	int left, top, width, height;
};
std::optional<Pixels> DecodeArea(std::span<const std::uint8_t> dds, const DdsHeader& header, Area area)
{
	const std::span<const std::uint8_t> data = dds.subspan(kHeader);
	const auto w = static_cast<std::size_t>(header.width), h = static_cast<std::size_t>(header.height);
	Pixels out{area.width, area.height, std::vector<std::uint8_t>(static_cast<std::size_t>(area.width) * area.height * 4)};
	const auto put = [&](std::size_t x, std::size_t y, const std::uint8_t* bgra) {
		const std::size_t ox = x - static_cast<std::size_t>(area.left), oy = y - static_cast<std::size_t>(area.top);
		if (x < static_cast<std::size_t>(area.left) || y < static_cast<std::size_t>(area.top) ||
			ox >= static_cast<std::size_t>(area.width) || oy >= static_cast<std::size_t>(area.height)) return;
		std::copy_n(bgra, 4, out.bgra.data() + (oy * static_cast<std::size_t>(area.width) + ox) * 4);
	};
	if (header.format == PixelFormat::Bgra32) {
		if (data.size() / 4 / w < h) return std::nullopt;
		for (int y = area.top; y < area.top + area.height; ++y)
			for (int x = area.left; x < area.left + area.width; ++x) put(x, y, data.data() + (static_cast<std::size_t>(y) * w + x) * 4);
		return out;
	}
	const bool dxt5 = header.format == PixelFormat::Dxt5;
	const std::size_t blockBytes = dxt5 ? 16 : 8, across = (w + 3) / 4, down = (h + 3) / 4;
	if (data.size() / blockBytes / across < down) return std::nullopt;
	for (std::size_t by = static_cast<std::size_t>(area.top) / 4; by * 4 < static_cast<std::size_t>(area.top + area.height); ++by) {
		for (std::size_t bx = static_cast<std::size_t>(area.left) / 4; bx * 4 < static_cast<std::size_t>(area.left + area.width); ++bx) {
			const std::uint8_t* block = data.data() + (by * across + bx) * blockBytes;
			const std::array<Colour, 16> colours = ColourBlock(block + (dxt5 ? 8 : 0), dxt5);
			const std::array<std::uint8_t, 16> alpha = dxt5 ? AlphaBlock(block) : std::array<std::uint8_t, 16>{};
			for (std::size_t i = 0; i < 16; ++i) {
				Colour pixel = colours[i];
				if (dxt5) pixel[3] = alpha[i];
				put(bx * 4 + i % 4, by * 4 + i / 4, pixel.data());
			}
		}
	}
	return out;
}

// The pixels `area` covers: at least one, inside the picture, whatever the area says.
Area AreaOf(const DdsHeader& header, UvRect area)
{
	const auto at = [](float f, int size) { return static_cast<int>(std::lround(f * static_cast<float>(size))); };
	const int left = std::clamp(at(area.u0, header.width), 0, header.width - 1);
	const int top = std::clamp(at(area.v0, header.height), 0, header.height - 1);
	return {left, top, std::clamp(at(area.u1, header.width), left + 1, header.width) - left,
		std::clamp(at(area.v1, header.height), top + 1, header.height) - top};
}

// Half as wide and as tall (an odd last row or column is dropped), each pixel the mean of four.
Pixels Halved(const Pixels& from)
{
	Pixels half{std::max(1, from.width / 2), std::max(1, from.height / 2), {}};
	half.bgra.resize(static_cast<std::size_t>(half.width) * half.height * 4);
	// A side of one pixel is read twice rather than past its end.
	const auto at = [&](int x, int y, int c) {
		return from.bgra[(static_cast<std::size_t>(std::min(y, from.height - 1)) * from.width + std::min(x, from.width - 1)) * 4 + c];
	};
	for (int y = 0; y < half.height; ++y)
		for (int x = 0; x < half.width; ++x)
			for (int c = 0; c < 4; ++c) {
				const int sum = at(2 * x, 2 * y, c) + at(2 * x + 1, 2 * y, c) + at(2 * x, 2 * y + 1, c) + at(2 * x + 1, 2 * y + 1, c);
				half.bgra[(static_cast<std::size_t>(y) * half.width + x) * 4 + c] = static_cast<std::uint8_t>((sum + 2) / 4);
			}
	return half;
}

} // namespace

std::optional<Pixels> DecodeDds(std::span<const std::uint8_t> dds, UvRect area, int maxSide)
{
	const std::optional<DdsHeader> header = ReadDdsHeader(dds);
	if (!header || maxSide <= 0) return std::nullopt;
	if (header->format != PixelFormat::Dxt1 && header->format != PixelFormat::Dxt5 && header->format != PixelFormat::Bgra32)
		return std::nullopt;
	std::optional<Pixels> shown = DecodeArea(dds, *header, AreaOf(*header, area));
	if (!shown) return std::nullopt;
	while (std::max(shown->width, shown->height) > maxSide) shown = Halved(*shown);
	return shown;
}

std::variant<Pixels, std::string> DecodeRef(const Result<Emb>& archive, const ArtRef& ref, int maxSide, bool toInk)
{
	const std::string file = ref.file.path.filename().string();
	if (const auto* error = std::get_if<ArchiveError>(&archive)) return file + ": " + Describe(*error);
	const Emb& emb = std::get<Emb>(archive);
	const EmbEntry* entry = emb.Find(ref.entry);
	if (!entry) return file + " " + ref.entry + ": no entry " + ref.entry;
	std::optional<Pixels> pixels = DecodeDds(emb.Data(*entry), ref.area, maxSide);
	if (!pixels) return file + " " + ref.entry + ": not a picture Ember decodes";
	return toInk ? CroppedToInk(*pixels) : std::move(*pixels);
}

Pixels CroppedToInk(const Pixels& pixels)
{
	int left = pixels.width, top = pixels.height, right = -1, bottom = -1;
	for (int y = 0; y < pixels.height; ++y)
		for (int x = 0; x < pixels.width; ++x) {
			if (pixels.bgra[(static_cast<std::size_t>(y) * pixels.width + x) * 4 + 3] == 0) continue;
			left = std::min(left, x);
			right = std::max(right, x);
			top = std::min(top, y);
			bottom = std::max(bottom, y);
		}
	if (right < 0) return pixels;
	Pixels ink{right - left + 1, bottom - top + 1, {}};
	ink.bgra.resize(static_cast<std::size_t>(ink.width) * ink.height * 4);
	for (int y = 0; y < ink.height; ++y)
		std::copy_n(pixels.bgra.data() + (static_cast<std::size_t>(top + y) * pixels.width + left) * 4, static_cast<std::size_t>(ink.width) * 4,
			ink.bgra.data() + static_cast<std::size_t>(y) * ink.width * 4);
	return ink;
}

} // namespace sfxte::art
