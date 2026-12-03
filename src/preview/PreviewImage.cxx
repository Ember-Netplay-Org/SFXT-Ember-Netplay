// The preview capture's pure half (PreviewImage.hxx).
#include "preview/PreviewImage.hxx"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <sstream>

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

bool NameIsPlain(std::string_view name)
{
	return !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
	});
}

// "a,b,c" as `count` numbers; false unless exactly that many parse.
template <class T> bool ReadList(std::string_view text, T* out, int count)
{
	std::istringstream in{std::string(text)};
	for (int i = 0; i < count; ++i) {
		if (!(in >> out[i])) return false;
		if (i + 1 < count && in.get() != ',') return false;
	}
	return in.peek() == std::char_traits<char>::eof();
}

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

std::vector<std::uint8_t> EncodePng(const Bgra& picture)
{
	// Each row: filter type 0, then R, G, B.
	std::vector<std::uint8_t> raw;
	raw.reserve(static_cast<std::size_t>(picture.height) * (1 + picture.width * 3));
	for (int y = 0; y < picture.height; ++y) {
		raw.push_back(0);
		const std::uint8_t* p = picture.pixels.data() + static_cast<std::size_t>(y) * picture.width * 4;
		for (int x = 0; x < picture.width; ++x, p += 4) raw.insert(raw.end(), {p[2], p[1], p[0]});
	}
	uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
	std::vector<std::uint8_t> packed(packedSize);
	if (compress2(packed.data(), &packedSize, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK) return {};
	packed.resize(packedSize);

	std::vector<std::uint8_t> header;
	PutBigEndian(header, static_cast<std::uint32_t>(picture.width));
	PutBigEndian(header, static_cast<std::uint32_t>(picture.height));
	header.insert(header.end(), {8, 2, 0, 0, 0}); // 8 bits, RGB, deflate, no filter method, not interlaced
	std::vector<std::uint8_t> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
	PutChunk(png, "IHDR", header);
	PutChunk(png, "IDAT", packed);
	PutChunk(png, "IEND", {});
	return png;
}

std::optional<CaptureCommand> ParseCaptureCommand(std::string_view text)
{
	std::istringstream in{std::string(text)};
	CaptureCommand command{{}, kDefaultBox};
	if (!(in >> command.name) || !NameIsPlain(command.name)) return std::nullopt;
	for (std::string word; in >> word;) {
		const std::string_view w = word;
		if (w.rfind("box=", 0) == 0) {
			double v[4];
			if (!ReadList(w.substr(4), v, 4) || v[2] <= 0 || v[3] <= 0) return std::nullopt;
			command.box = {v[0], v[1], v[2], v[3]};
		} else if (w.rfind("burst=", 0) == 0) {
			int v[2];
			if (!ReadList(w.substr(6), v, 2) || v[0] < 1 || v[0] > 600 || v[1] < 1) return std::nullopt;
			command.count = v[0];
			command.every = v[1];
		} else {
			return std::nullopt;
		}
	}
	return command;
}

} // namespace sfxt::preview
