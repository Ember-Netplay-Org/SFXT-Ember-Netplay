// The preview capture's pure half (PreviewImage.hxx).
#include "preview/PreviewImage.hxx"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

namespace sfxt::preview {

namespace {

void PutBigEndian(std::vector<std::uint8_t>& out, std::uint32_t value)
{
	for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

// One PNG chunk: length, type, data, and the CRC of type and data.
void PutChunk(std::vector<std::uint8_t>& out, const char (&type)[5], const std::vector<std::uint8_t>& data)
{
	PutBigEndian(out, static_cast<std::uint32_t>(data.size()));
	const std::size_t typeAt = out.size();
	out.insert(out.end(), type, type + 4);
	out.insert(out.end(), data.begin(), data.end());
	const uLong crc = crc32(0L, out.data() + typeAt, static_cast<uInt>(4 + data.size()));
	PutBigEndian(out, static_cast<std::uint32_t>(crc));
}

std::uint32_t GetBigEndian(const std::uint8_t* p)
{
	return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
}

constexpr std::uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr std::uint8_t kFilterNone = 0, kFilterSub = 1;
constexpr std::uint8_t kColourRgb = 2, kColourRgba = 6;
// The largest picture DecodePng takes: far above what EncodePng writes for a look, far below what would hurt.
constexpr std::uint32_t kMaxSide = 2048;

} // namespace

std::optional<Rect> PlaceBox(const ViewerBox& box, int frameWidth, int frameHeight)
{
	// The 16:9 stage: as wide as the frame allows, centred.
	const double h = std::min(static_cast<double>(frameHeight), frameWidth * 9.0 / 16.0);
	const double stageTop = (frameHeight - h) / 2;
	const int left = static_cast<int>(std::lround(frameWidth / 2.0 + (box.centreX - box.width / 2) * h));
	const int top = static_cast<int>(std::lround(stageTop + box.top * h));
	const int right = static_cast<int>(std::lround(frameWidth / 2.0 + (box.centreX + box.width / 2) * h));
	const int bottom = static_cast<int>(std::lround(stageTop + (box.top + box.height) * h));
	const Rect clipped{std::max(left, 0), std::max(top, 0), std::min(right, frameWidth) - std::max(left, 0),
	                   std::min(bottom, frameHeight) - std::max(top, 0)};
	if (clipped.width <= 0 || clipped.height <= 0) return std::nullopt;
	return clipped;
}

Bgra Crop(const Bgra& frame, const Rect& rect)
{
	Bgra out{rect.width, rect.height, std::vector<std::uint8_t>(static_cast<std::size_t>(rect.width) * rect.height * 4)};
	for (int y = 0; y < rect.height; ++y) {
		const std::uint8_t* from = frame.pixels.data() + (static_cast<std::size_t>(rect.y + y) * frame.width + rect.x) * 4;
		std::copy_n(from, static_cast<std::size_t>(rect.width) * 4, out.pixels.data() + static_cast<std::size_t>(y) * rect.width * 4);
	}
	return out;
}

Bgra Shrink(const Bgra& picture, int height)
{
	if (picture.height <= height || height <= 0) return picture;
	const int width = std::max(1, static_cast<int>(std::lround(static_cast<double>(picture.width) * height / picture.height)));
	Bgra out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
	for (int y = 0; y < height; ++y) {
		const int y0 = y * picture.height / height, y1 = std::max(y0 + 1, (y + 1) * picture.height / height);
		for (int x = 0; x < width; ++x) {
			const int x0 = x * picture.width / width, x1 = std::max(x0 + 1, (x + 1) * picture.width / width);
			unsigned sum[4] = {};
			for (int sy = y0; sy < y1; ++sy)
				for (int sx = x0; sx < x1; ++sx)
					for (int c = 0; c < 4; ++c) sum[c] += picture.pixels[(static_cast<std::size_t>(sy) * picture.width + sx) * 4 + c];
			const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
			for (int c = 0; c < 4; ++c)
				out.pixels[(static_cast<std::size_t>(y) * width + x) * 4 + c] = static_cast<std::uint8_t>((sum[c] + n / 2) / n);
		}
	}
	return out;
}

std::vector<std::uint8_t> EncodePng(const Bgra& picture, PngChannels channels)
{
	// Each row: filter type 1 (each byte less the one of the pixel on its left), then R, G, B (and A).
	const std::size_t bytes = channels == PngChannels::Rgba ? 4 : 3;
	std::vector<std::uint8_t> raw;
	raw.reserve(static_cast<std::size_t>(picture.height) * (1 + picture.width * bytes));
	for (int y = 0; y < picture.height; ++y) {
		raw.push_back(kFilterSub);
		const std::uint8_t* p = picture.pixels.data() + static_cast<std::size_t>(y) * picture.width * 4;
		std::uint8_t left[4] = {};
		for (int x = 0; x < picture.width; ++x, p += 4) {
			const std::uint8_t rgba[4] = {p[2], p[1], p[0], p[3]};
			for (std::size_t c = 0; c < bytes; ++c) raw.push_back(static_cast<std::uint8_t>(rgba[c] - left[c]));
			std::copy_n(rgba, 4, left);
		}
	}
	uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
	std::vector<std::uint8_t> packed(packedSize);
	if (compress2(packed.data(), &packedSize, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK) return {};
	packed.resize(packedSize);

	std::vector<std::uint8_t> header;
	PutBigEndian(header, static_cast<std::uint32_t>(picture.width));
	PutBigEndian(header, static_cast<std::uint32_t>(picture.height));
	// 8 bits, RGB or RGBA, deflate, no filter method, not interlaced
	header.insert(header.end(), {8, channels == PngChannels::Rgba ? kColourRgba : kColourRgb, 0, 0, 0});
	std::vector<std::uint8_t> png(std::begin(kSignature), std::end(kSignature));
	PutChunk(png, "IHDR", header);
	PutChunk(png, "IDAT", packed);
	PutChunk(png, "IEND", {});
	return png;
}

std::optional<Bgra> DecodePng(std::span<const std::uint8_t> file)
{
	if (file.size() < sizeof kSignature || !std::equal(std::begin(kSignature), std::end(kSignature), file.begin())) return std::nullopt;
	std::uint32_t width = 0, height = 0;
	std::size_t bytes = 0; // a pixel's bytes in the rows: 3 (RGB) or 4 (RGBA)
	std::vector<std::uint8_t> packed;
	bool ended = false;
	for (std::size_t at = sizeof kSignature; at + 12 <= file.size();) {
		const std::uint32_t length = GetBigEndian(file.data() + at);
		if (length > file.size() - at - 12) return std::nullopt;
		const std::string_view type(reinterpret_cast<const char*>(file.data() + at + 4), 4);
		const std::uint8_t* data = file.data() + at + 8;
		if (type == "IHDR") {
			// Only what EncodePng writes: 8 bits, RGB or RGBA, deflate, no interlace.
			if (length != 13 || data[8] != 8 || (data[9] != kColourRgb && data[9] != kColourRgba) || data[10] != 0 || data[11] != 0 || data[12] != 0)
				return std::nullopt;
			bytes = data[9] == kColourRgba ? 4 : 3;
			width = GetBigEndian(data);
			height = GetBigEndian(data + 4);
		} else if (type == "IDAT") {
			packed.insert(packed.end(), data, data + length);
		} else if (type == "IEND") {
			ended = true;
			break;
		}
		at += 12 + length;
	}
	if (!ended || width == 0 || height == 0 || width > kMaxSide || height > kMaxSide) return std::nullopt;
	const std::size_t row = 1 + std::size_t(width) * bytes;
	std::vector<std::uint8_t> raw(row * height);
	uLongf rawSize = static_cast<uLongf>(raw.size());
	if (uncompress(raw.data(), &rawSize, packed.data(), static_cast<uLong>(packed.size())) != Z_OK || rawSize != raw.size())
		return std::nullopt;
	Bgra picture{static_cast<int>(width), static_cast<int>(height), std::vector<std::uint8_t>(std::size_t(width) * height * 4)};
	for (std::uint32_t y = 0; y < height; ++y) {
		const std::uint8_t* in = raw.data() + y * row;
		if (in[0] != kFilterNone && in[0] != kFilterSub) return std::nullopt;
		std::uint8_t left[4] = {};
		std::uint8_t* out = picture.pixels.data() + std::size_t(y) * width * 4;
		for (std::uint32_t x = 0; x < width; ++x, out += 4) {
			std::uint8_t rgba[4] = {0, 0, 0, 0xFF};
			for (std::size_t c = 0; c < bytes; ++c) {
				rgba[c] = static_cast<std::uint8_t>(in[1 + x * bytes + c] + (in[0] == kFilterSub ? left[c] : 0));
				left[c] = rgba[c];
			}
			out[0] = rgba[2], out[1] = rgba[1], out[2] = rgba[0], out[3] = rgba[3];
		}
	}
	return picture;
}

} // namespace sfxt::preview
