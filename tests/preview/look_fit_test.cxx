// The framing rule (src/preview/LookFit): the backdrop as the grabs' per-pixel mode, a figure's box against it (specks
// and shadows left out, a box at the edge doubted), and the fit: a standing figure at the standing scale with its feet on
// the baseline, a wide one and a tall one scaled down to fit whole, a tiny one scaled up no more than the cap, every one
// centred on its box; and the resampling.

#include "preview/LookFit.hxx"

#include <cmath>
#include <cstdio>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::preview;

namespace {

constexpr int kW = 120, kH = 160;

Bgra Wall()
{
	Bgra wall{kW, kH, std::vector<std::uint8_t>(kW * kH * 4)};
	for (int y = 0; y < kH; ++y)
		for (int x = 0; x < kW; ++x) {
			std::uint8_t* p = wall.pixels.data() + (y * kW + x) * 4;
			p[0] = static_cast<std::uint8_t>(60 + (x * 7 + y * 3) % 90); // a brick-like pattern, never too dark
			p[1] = static_cast<std::uint8_t>(70 + (x * 5) % 80);
			p[2] = static_cast<std::uint8_t>(90 + (y * 11) % 100);
			p[3] = 0xFF;
		}
	return wall;
}

void Paint(Bgra& picture, Rect r, std::uint8_t b, std::uint8_t g, std::uint8_t red)
{
	for (int y = r.y; y < r.y + r.height; ++y)
		for (int x = r.x; x < r.x + r.width; ++x) {
			std::uint8_t* p = picture.pixels.data() + (y * picture.width + x) * 4;
			p[0] = b, p[1] = g, p[2] = red;
		}
}

bool Near(double a, double b, double tolerance)
{
	return std::fabs(a - b) <= tolerance;
}

void TheBackdropIsWhatTheGrabsShare()
{
	const Bgra wall = Wall();
	std::vector<Bgra> grabs(4, wall);
	Paint(grabs[0], {10, 10, 30, 100}, 10, 200, 10);
	Paint(grabs[1], {50, 20, 30, 120}, 200, 10, 10);
	Paint(grabs[2], {10, 10, 100, 140}, 10, 10, 200);
	Paint(grabs[3], {10, 10, 100, 140}, 5, 5, 250);
	std::vector<const Bgra*> pointers;
	for (const Bgra& grab : grabs) pointers.push_back(&grab);
	const std::optional<Bgra> backdrop = Backdrop(pointers);
	CHECK(backdrop.has_value());
	// (100, 5): every grab shows the wall.
	CHECK(backdrop->pixels[(5 * kW + 100) * 4] == wall.pixels[(5 * kW + 100) * 4]);
	CHECK(backdrop->pixels[(5 * kW + 100) * 4 + 3] == 0xFF);
	// (20, 30): green, the wall, red and another red: no value repeats: unknown.
	CHECK(backdrop->pixels[(30 * kW + 20) * 4 + 3] == 0x00);
	// (60, 155): no figure reaches y 155: the wall.
	CHECK(backdrop->pixels[(155 * kW + 60) * 4 + 3] == 0xFF);
	Bgra other{10, 10, std::vector<std::uint8_t>(400)};
	const Bgra* mixed[] = {&grabs[0], &other};
	CHECK(!Backdrop(mixed));
}

void AFiguresBoxLeavesOutSpecksAndShadows()
{
	const Bgra wall = Wall();
	Bgra grab = wall;
	Paint(grab, {40, 30, 30, 110}, 20, 220, 20);   // the figure
	Paint(grab, {5, 5, 1, 1}, 255, 255, 255);       // a speck
	Paint(grab, {80, 2, 30, 8}, 30, 30, 30);         // the name tag's letters, apart from the figure
	Paint(grab, {50, 156, 20, 4}, 250, 250, 250);   // a speck on the floor, under the floor line
	for (int y = 141; y < 150; ++y)                 // its shadow on the floor: the wall at 60 %
		for (int x = 20; x < 100; ++x) {
			std::uint8_t* p = grab.pixels.data() + (y * kW + x) * 4;
			for (int c = 0; c < 3; ++c) p[c] = static_cast<std::uint8_t>(p[c] * 0.6);
		}
	const std::optional<FigureFound> found = FigureBox(grab, wall);
	CHECK(found.has_value());
	CHECK_EQ(found->box.x, 40);
	CHECK_EQ(found->box.y, 30);
	CHECK_EQ(found->box.width, 30);
	CHECK_EQ(found->box.height, 110);
	CHECK(found->doubt == BoxDoubt::None);
	CHECK(!FigureBox(wall, wall));
	// Two parts of one figure a few pixels apart (a held sword): one box.
	Bgra sword = wall;
	Paint(sword, {40, 30, 30, 110}, 20, 220, 20);
	Paint(sword, {74, 40, 20, 4}, 200, 200, 210);
	CHECK_EQ(FigureBox(sword, wall)->box.width, 54);
	// A sword through the grab's right edge.
	Bgra edge = wall;
	Paint(edge, {40, 30, 80, 110}, 20, 220, 20);
	CHECK(FigureBox(edge, wall)->doubt == BoxDoubt::TouchesEdge);
	Bgra tiny = wall;
	Paint(tiny, {50, 100, 2, 2}, 20, 220, 20);
	CHECK(FigureBox(tiny, wall)->doubt == BoxDoubt::TooSmall);
	Bgra all = wall;
	Paint(all, {0, 0, kW, kH}, 20, 220, 20);
	CHECK(FigureBox(all, wall)->doubt == BoxDoubt::TooLarge);
}

// Where the box's corners land in the picture.
struct Placed {
	double left, top, right, bottom;
};
Placed Place(const Rect& box, const Fit& fit)
{
	return {(box.x - fit.left) * fit.scale, (box.y - fit.top) * fit.scale, (box.x + box.width - fit.left) * fit.scale,
		(box.y + box.height - fit.top) * fit.scale};
}

void FiguresAreFittedByOneRule()
{
	const FitRule rule;
	const int grabHeight = 540;
	const double room = rule.height * (1 - rule.headMargin - rule.footMargin);
	const double standing = room / (rule.standingHeight * grabHeight);
	const double baseline = rule.height * (1 - rule.footMargin);
	// A standing figure: the standing scale, its head at the head margin, its feet on the baseline, centred.
	const Rect ryu{200, 80, 120, static_cast<int>(rule.standingHeight * grabHeight)};
	const Fit a = FitFigure(ryu, 4000, grabHeight, rule);
	CHECK(Near(a.scale, standing, 1e-9));
	const Placed pa = Place(ryu, a);
	CHECK(Near(pa.bottom, baseline, 1e-6));
	CHECK(Near(pa.top, rule.height * rule.headMargin, 1));
	CHECK(Near((pa.left + pa.right) / 2, rule.width / 2.0, 1e-6));
	// A shorter standing figure: the same scale (it reads shorter), feet on the same baseline.
	const Rect short_{220, 150, 100, 270};
	const Fit b = FitFigure(short_, 4000, grabHeight, rule);
	CHECK(Near(b.scale, standing, 1e-9));
	CHECK(Near(Place(short_, b).bottom, baseline, 1e-6));
	// A wide, crouched one (Hugo): scaled down until its whole width is inside the side margins.
	const Rect wide{10, 120, 380, 300};
	const Fit c = FitFigure(wide, 4000, grabHeight, rule);
	const Placed pc = Place(wide, c);
	CHECK(c.scale < standing);
	CHECK(Near(pc.right - pc.left, rule.width * (1 - 2 * rule.sideMargin), 1e-6));
	CHECK(Near(pc.bottom, baseline, 1e-6));
	CHECK(pc.left >= 0 && pc.right <= rule.width);
	// A taller one than the room: scaled down until its head is at the head margin.
	const Rect tall{150, 10, 150, 500};
	const Placed pd = Place(tall, FitFigure(tall, 4000, grabHeight, rule));
	CHECK(Near(pd.top, rule.height * rule.headMargin, 1e-6));
	CHECK(Near(pd.bottom, baseline, 1e-6));
	// A tiny one (Toro): scaled up, but no more than the cap; still small, on the baseline.
	const Rect tiny{250, 420, 60, 80};
	const Fit e = FitFigure(tiny, 4000, grabHeight, rule);
	CHECK(Near(e.scale, standing * rule.maxUpscale, 1e-9));
	const Placed pe = Place(tiny, e);
	CHECK(pe.bottom - pe.top < rule.smallFigure * room);
	CHECK(Near(pe.bottom, baseline, 1e-6));
	// A small one the cap does not hold back: up to the small figure's share of the room.
	const Rect smallish{250, 380, 60, 150};
	const Placed pf = Place(smallish, FitFigure(smallish, 4000, grabHeight, rule));
	CHECK(Near(pf.bottom - pf.top, rule.smallFigure * room, 1e-6));
	// The same box, the same fit.
	const Fit again = FitFigure(wide, 4000, grabHeight, rule);
	CHECK(again.scale == c.scale && again.left == c.left && again.top == c.top);
	// A figure at the grab's side: the window shifts to stay inside the grab instead of repeating its edge.
	const Rect atSide{5, 80, 120, 334};
	const Fit g = FitFigure(atSide, 400, grabHeight, rule);
	CHECK(Near(g.left, 0, 1e-9));
	CHECK(Near(Place(atSide, g).bottom, baseline, 1e-6));
}

void TheResampleTakesTheFittedPixels()
{
	Bgra grab{4, 4, std::vector<std::uint8_t>(64)};
	for (int i = 0; i < 16; ++i) {
		grab.pixels[i * 4] = static_cast<std::uint8_t>(i * 10);
		grab.pixels[i * 4 + 3] = 0xFF;
	}
	const Bgra same = Resample(grab, Fit{1, 0, 0}, 4, 4, Outside::RepeatEdge);
	CHECK(same.pixels == grab.pixels);
	const Bgra half = Resample(grab, Fit{0.5, 0, 0}, 2, 2, Outside::RepeatEdge);
	CHECK_EQ(int(half.pixels[0]), (0 + 10 + 40 + 50) / 4);
	// Outside the grab its edge repeats.
	const Bgra shifted = Resample(grab, Fit{1, -2, 0}, 4, 1, Outside::RepeatEdge);
	CHECK_EQ(int(shifted.pixels[0]), 0);
	CHECK_EQ(int(shifted.pixels[8]), 0);
	CHECK_EQ(int(shifted.pixels[12]), 10);
}

} // namespace

int main()
{
	TheBackdropIsWhatTheGrabsShare();
	AFiguresBoxLeavesOutSpecksAndShadows();
	FiguresAreFittedByOneRule();
	TheResampleTakesTheFittedPixels();
	std::puts("look_fit_test: ok");
	return 0;
}
