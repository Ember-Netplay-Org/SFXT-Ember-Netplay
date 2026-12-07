// What XInput has in its slots, learned off the game thread (src/pads/XInputWatch): the game reads a slot through XInput
// only while the watch has seen a pad there, a read that finds the pad gone hands the slot back, and a pass that finds
// a pad gives it to the game again. Before the first pass nothing changes.
#include "pads/XInputWatch.hxx"
#include "test_support.hxx"

#include <array>
#include <cstdio>

namespace {

using sfxt::pads::XInputWatch;

// A fake XInput for the passes: which slots have a pad, and how often each was asked.
struct Pads {
	std::array<bool, XInputWatch::kSlots> in{};
	std::array<int, XInputWatch::kSlots> asked{};
	auto Probe()
	{
		return [this](int slot) {
			++asked[static_cast<std::size_t>(slot)];
			return in[static_cast<std::size_t>(slot)];
		};
	}
};

// Before the first pass every read asks XInput, as the game alone would, and a lost pad hands nothing over.
void BeforeTheFirstPass()
{
	XInputWatch watch;
	for (int slot = 0; slot < XInputWatch::kSlots; ++slot) CHECK(watch.Readable(slot));
	CHECK(!watch.Lost(1));
	CHECK(watch.Readable(1));
	CHECK(!watch.PadIn(0).has_value());
}

// A pass asks about every slot once; the game reads only the slots with a pad, and the answers are the layer's too.
void APassSortsTheSlots()
{
	XInputWatch watch;
	Pads pads;
	pads.in[0] = true;
	CHECK_EQ(watch.Pass(pads.Probe()), 1u); // slot 0 gained its pad
	CHECK(pads.asked == (std::array<int, XInputWatch::kSlots>{1, 1, 1, 1}));
	CHECK(watch.Readable(0));
	CHECK(!watch.Readable(1));
	CHECK(!watch.Readable(2));
	CHECK(!watch.Readable(3));
	CHECK(watch.PadIn(0) == true);
	CHECK(watch.PadIn(3) == false);
	CHECK_EQ(watch.Pass(pads.Probe()), 0u); // nothing new
}

// Unplugged: the game's read finds no pad and hands the slot over once; the next pass that finds one gives it back.
void UnplugAndPlugIn()
{
	XInputWatch watch;
	Pads pads;
	pads.in[2] = true;
	watch.Pass(pads.Probe());
	CHECK(watch.Readable(2));
	CHECK(watch.Lost(2));
	CHECK(!watch.Lost(2)); // handed over once, logged once
	CHECK(!watch.Readable(2));
	CHECK(watch.PadIn(2) == false);
	pads.in[2] = false;
	CHECK_EQ(watch.Pass(pads.Probe()), 0u);
	CHECK(!watch.Readable(2));
	pads.in[2] = true;
	CHECK_EQ(watch.Pass(pads.Probe()), 1u << 2);
	CHECK(watch.Readable(2));
}

// A read that loses its pad between two passes, where the pad is back by the next pass: the slot is the game's again.
void LostButBackByTheNextPass()
{
	XInputWatch watch;
	Pads pads;
	pads.in[1] = true;
	watch.Pass(pads.Probe());
	CHECK(watch.Lost(1));
	CHECK_EQ(watch.Pass(pads.Probe()), 1u << 1);
	CHECK(watch.Readable(1));
}

// A pass that finds a pad gone takes the slot from the game without any read losing it.
void APassFindsThePadGone()
{
	XInputWatch watch;
	Pads pads;
	pads.in[3] = true;
	watch.Pass(pads.Probe());
	pads.in[3] = false;
	CHECK_EQ(watch.Pass(pads.Probe()), 0u);
	CHECK(!watch.Readable(3));
	CHECK(!watch.Lost(3)); // already the watch's
}

// A user index outside XInput's four is always read and never handed over.
void OutsideXInputsSlots()
{
	XInputWatch watch;
	Pads pads;
	watch.Pass(pads.Probe());
	CHECK(watch.Readable(-1));
	CHECK(watch.Readable(XInputWatch::kSlots));
	CHECK(!watch.Lost(XInputWatch::kSlots));
	CHECK(!watch.PadIn(-1).has_value());
}

} // namespace

int main()
{
	BeforeTheFirstPass();
	APassSortsTheSlots();
	UnplugAndPlugIn();
	LostButBackByTheNextPass();
	APassFindsThePadGone();
	OutsideXInputsSlots();
	std::puts("xinput watch: ok");
	return 0;
}
