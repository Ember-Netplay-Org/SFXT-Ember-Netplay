// A costume's figure cut out of the editor's frame (CutOut.hxx).
#include "preview/CutOut.hxx"

#include <algorithm>
#include <array>
#include <cstddef>

namespace sfxt::preview {

std::optional<Bgra> SolveCutOut(const Bgra& black, const Bgra& white, const Bgra& finished)
{
	const auto sameSize = [&](const Bgra& other) { return other.width == black.width && other.height == black.height; };
	if (!sameSize(white) || !sameSize(finished) || black.pixels.size() != static_cast<std::size_t>(black.width) * black.height * 4)
		return std::nullopt;
	Bgra out{black.width, black.height, std::vector<std::uint8_t>(black.pixels.size())};
	std::array<std::array<std::size_t, 256>, 3> bare{}; // each channel's finished values where the ground shows whole
	std::size_t bareCount = 0;
	for (std::size_t at = 0; at < out.pixels.size(); at += 4) {
		int through = 0; // the ground let through, summed over the three channels: 0 to 3 * 255
		for (std::size_t c = 0; c < 3; ++c) through += white.pixels[at + c] - black.pixels[at + c];
		out.pixels[at + 3] = static_cast<std::uint8_t>(std::clamp(255 - (through + 1) / 3, 0, 255));
		if (through != 3 * 255) continue;
		++bareCount;
		for (std::size_t c = 0; c < 3; ++c) ++bare[c][finished.pixels[at + c]];
	}
	// The finished frame's black: the post-processing's grade lifts the empty ground (to about 20 in the editor), the
	// median of the bare pixels (a glow among them changes nothing). The figure keeps the lift where it covers the
	// ground, so a pixel's colour is the finished one less the lift it lets through.
	std::array<int, 3> lift{};
	for (std::size_t c = 0; c < 3 && bareCount; ++c)
		for (std::size_t value = 0, seen = 0; value < 256; ++value)
			if ((seen += bare[c][value]) * 2 >= bareCount) {
				lift[c] = static_cast<int>(value);
				break;
			}
	for (std::size_t at = 0; at < out.pixels.size(); at += 4) {
		const int through = 255 - out.pixels[at + 3];
		for (std::size_t c = 0; c < 3; ++c)
			out.pixels[at + c] = static_cast<std::uint8_t>(std::clamp(finished.pixels[at + c] - (through * lift[c] + 127) / 255, 0, 255));
	}
	return out;
}

Bgra Straighten(const Bgra& premultiplied)
{
	Bgra out = premultiplied;
	for (std::size_t at = 0; at < out.pixels.size(); at += 4) {
		std::uint8_t* p = out.pixels.data() + at;
		const int alpha = std::max({static_cast<int>(p[3]), static_cast<int>(p[0]), static_cast<int>(p[1]), static_cast<int>(p[2])});
		for (std::size_t c = 0; c < 3; ++c) p[c] = alpha ? static_cast<std::uint8_t>((p[c] * 255 + alpha / 2) / alpha) : 0;
		p[3] = static_cast<std::uint8_t>(alpha);
	}
	return out;
}

} // namespace sfxt::preview
