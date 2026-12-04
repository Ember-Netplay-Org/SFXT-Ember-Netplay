// How a costume's picture is framed (LookFit.hxx).
#include "preview/LookFit.hxx"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace sfxt::preview {

namespace {

std::uint32_t Pixel(const Bgra& picture, int x, int y)
{
	std::uint32_t value;
	std::memcpy(&value, picture.pixels.data() + (static_cast<std::size_t>(y) * picture.width + x) * 4, 4);
	return value & 0x00FFFFFFu; // the back buffer's alpha is not coverage
}

int ChannelDifference(std::uint32_t a, std::uint32_t b)
{
	int most = 0;
	for (int shift = 0; shift < 24; shift += 8)
		most = std::max(most, std::abs(static_cast<int>((a >> shift) & 0xFF) - static_cast<int>((b >> shift) & 0xFF)));
	return most;
}

// The grab's pixel is the backdrop's darkened evenly (a shadow on the floor or the wall), not a figure: every channel the
// same share of the backdrop's, within a tolerance.
bool Shadow(std::uint32_t grab, std::uint32_t backdrop)
{
	double low = 1e9, high = -1e9;
	for (int shift = 0; shift < 24; shift += 8) {
		const double g = (grab >> shift) & 0xFF, b = (backdrop >> shift) & 0xFF;
		if (b < 24) return false; // too dark to tell a shadow from a figure
		low = std::min(low, g / b);
		high = std::max(high, g / b);
	}
	return high <= 1.0 && high - low <= kShadowSpread;
}

// The grab's pixel at (x, y), and outside it the edge repeated or nothing: B, G, R, A as floats.
std::array<float, 4> At(const Bgra& grab, int x, int y, Outside outside)
{
	if (outside == Outside::Clear && (x < 0 || y < 0 || x >= grab.width || y >= grab.height)) return {};
	x = std::clamp(x, 0, grab.width - 1);
	y = std::clamp(y, 0, grab.height - 1);
	const std::uint8_t* p = grab.pixels.data() + (static_cast<std::size_t>(y) * grab.width + x) * 4;
	return {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2]), static_cast<float>(p[3])};
}

// How far a figure's box in a w x h grab is to be trusted (`floor`: the rows a figure may reach).
BoxDoubt Judge(const Rect& box, int w, int h, int floor)
{
	if (box.width < w / 50 || box.height < h / 50) return BoxDoubt::TooSmall;
	if (box.width > w * 98 / 100 && box.height > floor * 98 / 100) return BoxDoubt::TooLarge;
	if (box.x == 0 || box.x + box.width >= w) return BoxDoubt::TouchesEdge;
	return BoxDoubt::None;
}

} // namespace

std::optional<Bgra> Backdrop(std::span<const Bgra* const> grabs)
{
	if (grabs.empty()) return std::nullopt;
	const int width = grabs[0]->width, height = grabs[0]->height;
	for (const Bgra* grab : grabs)
		if (grab->width != width || grab->height != height) return std::nullopt;
	Bgra backdrop{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4, 0)};
	std::vector<std::uint32_t> values(grabs.size());
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			for (std::size_t i = 0; i < grabs.size(); ++i) values[i] = Pixel(*grabs[i], x, y);
			std::sort(values.begin(), values.end());
			std::uint32_t best = 0;
			std::size_t bestCount = 0, run = 0;
			bool tie = false;
			for (std::size_t i = 0; i < values.size(); ++i) {
				run = i > 0 && values[i] == values[i - 1] ? run + 1 : 1;
				if (run > bestCount) {
					best = values[i];
					bestCount = run;
					tie = false;
				} else if (run == bestCount) {
					tie = true;
				}
			}
			if (bestCount < 2 || tie) continue; // unknown: alpha stays 0
			const std::uint32_t known = best | 0xFF000000u;
			std::memcpy(backdrop.pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4, &known, 4);
		}
	return backdrop;
}

std::optional<FigureFound> FigureBox(const Bgra& grab, const Bgra& backdrop)
{
	if (grab.width != backdrop.width || grab.height != backdrop.height || grab.width == 0) return std::nullopt;
	const int w = grab.width, h = grab.height, floor = static_cast<int>(h * kFloorLine);
	// The figure's pixels, above the floor.
	std::vector<std::uint8_t> mask(static_cast<std::size_t>(w) * h);
	for (int y = 0; y < floor; ++y)
		for (int x = 0; x < w; ++x) {
			const std::size_t at = static_cast<std::size_t>(y) * w + x;
			if (backdrop.pixels[at * 4 + 3] == 0) continue; // the backdrop is not known there
			const std::uint32_t seen = Pixel(grab, x, y), behind = Pixel(backdrop, x, y);
			mask[at] = ChannelDifference(seen, behind) > kFigureThreshold && !Shadow(seen, behind);
		}
	// Joined across gaps of up to 2 * kJoin pixels, then the part with the most pixels: the figure; specks and what
	// stands apart (the name tag's letters) are left out.
	std::vector<std::uint8_t> joined(mask.size());
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			if (!mask[static_cast<std::size_t>(y) * w + x]) continue;
			for (int dy = std::max(0, y - kJoin); dy <= std::min(h - 1, y + kJoin); ++dy)
				for (int dx = std::max(0, x - kJoin); dx <= std::min(w - 1, x + kJoin); ++dx) joined[static_cast<std::size_t>(dy) * w + dx] = 1;
		}
	std::vector<int> label(mask.size(), 0);
	std::vector<std::size_t> stack;
	int best = 0;
	std::size_t bestCount = 0;
	for (std::size_t start = 0, next = 1; start < mask.size(); ++start) {
		if (!joined[start] || label[start]) continue;
		const int id = static_cast<int>(next++);
		std::size_t count = 0;
		stack.assign(1, start);
		label[start] = id;
		while (!stack.empty()) {
			const std::size_t at = stack.back();
			stack.pop_back();
			count += mask[at];
			const int x = static_cast<int>(at % w), y = static_cast<int>(at / w);
			const std::size_t around[4] = {x > 0 ? at - 1 : at, x + 1 < w ? at + 1 : at, y > 0 ? at - w : at, y + 1 < h ? at + w : at};
			for (const std::size_t n : around)
				if (joined[n] && !label[n]) {
					label[n] = id;
					stack.push_back(n);
				}
		}
		if (count > bestCount) {
			bestCount = count;
			best = id;
		}
	}
	if (!best) return std::nullopt;
	int left = w, top = h, right = -1, bottom = -1;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			const std::size_t at = static_cast<std::size_t>(y) * w + x;
			if (!mask[at] || label[at] != best) continue;
			left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
		}
	const Rect box{left, top, right - left + 1, bottom - top + 1};
	return FigureFound{box, Judge(box, w, h, floor)};
}

std::optional<FigureFound> CoverageBox(const Bgra& cutOut)
{
	const int w = cutOut.width, h = cutOut.height;
	int left = w, top = h, right = -1, bottom = -1;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			if (cutOut.pixels[(static_cast<std::size_t>(y) * w + x) * 4 + 3] < kCoverageFloor) continue;
			left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
		}
	if (right < 0) return std::nullopt;
	const Rect box{left, top, right - left + 1, bottom - top + 1};
	return FigureFound{box, Judge(box, w, h, h)};
}

Fit FitFigure(const Rect& box, int grabWidth, int grabHeight, const FitRule& rule)
{
	const double roomHeight = rule.height * (1 - rule.headMargin - rule.footMargin);
	const double roomWidth = rule.width * (1 - 2 * rule.sideMargin);
	const double standing = roomHeight / (rule.standingHeight * grabHeight);
	const double w = std::max(1, box.width), h = std::max(1, box.height);
	double scale = standing;
	if (h * scale < rule.smallFigure * roomHeight) scale = std::min(standing * rule.maxUpscale, rule.smallFigure * roomHeight / h);
	scale = std::min({scale, roomHeight / h, roomWidth / w}); // tall or wide: all of it inside
	Fit fit;
	fit.scale = scale;
	fit.left = (box.x + w / 2) - (rule.width / 2.0) / scale;
	const double window = rule.width / scale;
	if (window <= grabWidth) fit.left = std::clamp(fit.left, 0.0, grabWidth - window);
	fit.top = (box.y + h) - (rule.height * (1 - rule.footMargin)) / scale;
	return fit;
}

Bgra Resample(const Bgra& grab, const Fit& fit, int width, int height, Outside outside)
{
	Bgra out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
	const double step = 1 / fit.scale; // grab pixels per picture pixel
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			std::array<float, 4> sum{};
			const double x0 = fit.left + x * step, y0 = fit.top + y * step;
			if (step > 1) { // shrink: the mean of the grab pixels under the picture pixel
				const int xa = static_cast<int>(std::floor(x0)), ya = static_cast<int>(std::floor(y0));
				const int xb = std::max(xa + 1, static_cast<int>(std::floor(x0 + step))), yb = std::max(ya + 1, static_cast<int>(std::floor(y0 + step)));
				for (int sy = ya; sy < yb; ++sy)
					for (int sx = xa; sx < xb; ++sx) {
						const auto p = At(grab, sx, sy, outside);
						for (std::size_t c = 0; c < 4; ++c) sum[c] += p[c];
					}
				const float n = static_cast<float>((xb - xa) * (yb - ya));
				for (float& c : sum) c /= n;
			} else { // grow: bilinear at the picture pixel's centre
				const double cx = x0 + step / 2 - 0.5, cy = y0 + step / 2 - 0.5;
				const int ix = static_cast<int>(std::floor(cx)), iy = static_cast<int>(std::floor(cy));
				const float fx = static_cast<float>(cx - ix), fy = static_cast<float>(cy - iy);
				const auto a = At(grab, ix, iy, outside), b = At(grab, ix + 1, iy, outside), c = At(grab, ix, iy + 1, outside),
				           d = At(grab, ix + 1, iy + 1, outside);
				for (std::size_t k = 0; k < 4; ++k)
					sum[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
			}
			std::uint8_t* p = out.pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4;
			for (std::size_t k = 0; k < 4; ++k) p[k] = static_cast<std::uint8_t>(std::clamp(sum[k] + 0.5f, 0.f, 255.f));
		}
	return out;
}

} // namespace sfxt::preview
