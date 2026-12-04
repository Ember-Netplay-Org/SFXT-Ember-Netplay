// The cut-out (src/preview/CutOut, LookFit's CoverageBox): alpha is what the two grounds let through; colour is the
// game's finished frame over black (the game's own tone, grade and bloom, so no curve of Ember's) less the grade's lift
// of the empty ground where the ground shows through; light without coverage stays as premultiplied colour; the
// straight-alpha picture keeps every covered colour and lets a glow lay itself over the ground; the figure's box is its
// coverage, glow left out. A premultiplied cut-out resamples as one picture (alpha with its colour), with nothing
// outside the grab.

#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"

#include <cstdio>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::preview;

namespace {

Bgra Solid(int width, int height, std::uint8_t b, std::uint8_t g, std::uint8_t r, std::uint8_t a = 0xFF)
{
	Bgra out{width, height, {}};
	for (int i = 0; i < width * height; ++i) out.pixels.insert(out.pixels.end(), {b, g, r, a});
	return out;
}

void Set(Bgra& picture, int x, int y, std::uint8_t b, std::uint8_t g, std::uint8_t r, std::uint8_t a = 0xFF)
{
	std::uint8_t* p = picture.pixels.data() + (static_cast<std::size_t>(y) * picture.width + x) * 4;
	p[0] = b, p[1] = g, p[2] = r, p[3] = a;
}

const std::uint8_t* At(const Bgra& picture, int x, int y)
{
	return picture.pixels.data() + (static_cast<std::size_t>(y) * picture.width + x) * 4;
}

// Four pixels of one frame drawn over black and over white, and the game's finished frame of the black one, whose grade
// lifts the empty ground to (20, 12, 18) and the figure's colours a little, as a curve would:
//   0: nothing (the ground shows through whole);
//   1: an opaque part (the same over both grounds);
//   2: a half-covered edge (the figure's colour 200, 100, 40 at half coverage);
//   3: a glow added to the ground (60 over black, the white saturates).
void AlphaIsWhatTheGroundsLetThrough()
{
	Bgra black = Solid(4, 1, 0, 0, 0), white = Solid(4, 1, 255, 255, 255), finished = Solid(4, 1, 20, 12, 18);
	Set(black, 1, 0, 30, 60, 90), Set(white, 1, 0, 30, 60, 90), Set(finished, 1, 0, 34, 66, 99);
	Set(black, 2, 0, 100, 50, 20), Set(white, 2, 0, 228, 178, 148), Set(finished, 2, 0, 114, 60, 31);
	Set(black, 3, 0, 60, 60, 60), Set(white, 3, 0, 255, 255, 255), Set(finished, 3, 0, 86, 78, 84);
	const std::optional<Bgra> cut = SolveCutOut(black, white, finished);
	CHECK(cut.has_value());
	const auto pixel = [&](int x) { return std::vector<int>(At(*cut, x, 0), At(*cut, x, 0) + 4); };
	// The bare ground: nothing, its lift gone.
	CHECK(pixel(0) == (std::vector<int>{0, 0, 0, 0}));
	// Opaque: the finished colour as it is, the game's tone and grade (no curve of Ember's).
	CHECK(pixel(1) == (std::vector<int>{34, 66, 99, 255}));
	// Half covered: the finished colour less the half of the lift the ground lets through.
	CHECK(pixel(2) == (std::vector<int>{104, 54, 22, 127}));
	// The glow: little coverage, its light kept (less the lift).
	CHECK(pixel(3) == (std::vector<int>{71, 69, 70, 60}));
	// Frames of different sizes are not one frame.
	CHECK(!SolveCutOut(black, Solid(3, 1, 255, 255, 255), finished));
	CHECK(!SolveCutOut(black, white, Solid(4, 2, 0, 0, 0)));
}

void TheStraightPictureKeepsColoursAndLetsGlowLayOver()
{
	Bgra cut = Solid(4, 1, 0, 0, 0, 0);
	Set(cut, 1, 0, 30, 60, 90, 255);  // opaque
	Set(cut, 2, 0, 50, 25, 10, 128);  // half covered: its colour premultiplied
	Set(cut, 3, 0, 80, 40, 0, 0);     // light with no coverage
	const Bgra straight = Straighten(cut);
	CHECK(std::vector<int>(At(straight, 0, 0), At(straight, 0, 0) + 4) == (std::vector<int>{0, 0, 0, 0}));
	CHECK(std::vector<int>(At(straight, 1, 0), At(straight, 1, 0) + 4) == (std::vector<int>{30, 60, 90, 255}));
	CHECK(std::vector<int>(At(straight, 2, 0), At(straight, 2, 0) + 4) == (std::vector<int>{100, 50, 20, 128}));
	// The glow covers as much as its brightest channel and keeps its hue: laid over a dark ground it reads as added.
	CHECK(std::vector<int>(At(straight, 3, 0), At(straight, 3, 0) + 4) == (std::vector<int>{255, 128, 0, 80}));
}

void TheFiguresBoxIsItsCoverage()
{
	Bgra cut = Solid(100, 160, 0, 0, 0, 0);
	for (int y = 30; y < 150; ++y)
		for (int x = 40; x < 70; ++x) Set(cut, x, y, 90, 90, 90, 255);
	Set(cut, 20, 20, 0, 200, 0, 0);    // a glow beside it: light, no coverage
	Set(cut, 75, 100, 9, 9, 9, kCoverageFloor - 1); // the faintest edge
	Set(cut, 72, 31, 40, 40, 40, 128);  // a soft edge that counts
	const std::optional<FigureFound> found = CoverageBox(cut);
	CHECK(found.has_value());
	CHECK_EQ(found->box.x, 40);
	CHECK_EQ(found->box.y, 30);
	CHECK_EQ(found->box.width, 33);
	CHECK_EQ(found->box.height, 120);
	CHECK(found->doubt == BoxDoubt::None);
	CHECK(!CoverageBox(Solid(10, 10, 50, 50, 50, 0)));
	Set(cut, 99, 60, 90, 90, 90, 255); // a sword through the grab's right edge
	CHECK(CoverageBox(cut)->doubt == BoxDoubt::TouchesEdge);
}

void ACutOutResamplesAsOnePicture()
{
	Bgra cut = Solid(2, 2, 0, 0, 0, 0);
	Set(cut, 0, 0, 200, 100, 50, 255);
	const Bgra half = Resample(cut, Fit{0.5, 0, 0}, 1, 1, Outside::Clear);
	// A quarter covered, its colour a quarter: still the same colour once straightened.
	CHECK_EQ(int(half.pixels[3]), 64);
	CHECK_EQ(int(half.pixels[0]), 50);
	CHECK_EQ(int(Straighten(half).pixels[0]), 199);
	// Below the grab's foot there is nothing: a foot the frame cuts is not smeared down the picture.
	Bgra foot = Solid(2, 2, 0, 0, 0, 0);
	Set(foot, 0, 1, 200, 100, 50, 255);
	Set(foot, 1, 1, 200, 100, 50, 255);
	const Bgra below = Resample(foot, Fit{1, 0, 1}, 2, 2, Outside::Clear);
	CHECK_EQ(int(below.pixels[3]), 255);     // the foot's row, moved up
	CHECK_EQ(int(below.pixels[2 * 4 + 3]), 0); // under it: clear
	CHECK_EQ(int(Resample(foot, Fit{1, 0, 1}, 2, 2, Outside::RepeatEdge).pixels[2 * 4 + 3]), 255); // a walled grab repeats
}

} // namespace

int main()
{
	AlphaIsWhatTheGroundsLetThrough();
	TheStraightPictureKeepsColoursAndLetsGlowLayOver();
	TheFiguresBoxIsItsCoverage();
	ACutOutResamplesAsOnePicture();
	std::puts("cut_out_test: ok");
	return 0;
}
