// The game's reads of empty XInput slots (src/pads/EmptySlots): a slot found empty is the watch thread's until the watch
// finds a pad in it, and nothing changes before the watch runs.
#include "pads/EmptySlots.hxx"
#include "test_support.hxx"

#include <cstdio>

namespace {

using sfxt::pads::EmptySlots;

// Before the watch thread runs, every read asks XInput, as the game alone would: no slot is handed over.
void UnwatchedReadsEverySlot()
{
	EmptySlots slots;
	CHECK(!slots.Read(1, false));
	CHECK(!slots.Empty(1));
	CHECK(!slots.Read(1, false));
	CHECK(!slots.Empty(1));
}

// A read that finds no pad hands the slot over once; the game's next reads answer "no pad" without asking XInput.
void EmptySlotGoesToTheWatch()
{
	EmptySlots slots;
	slots.Watched();
	CHECK(!slots.Empty(2));
	CHECK(slots.Read(2, false));
	CHECK(slots.Empty(2));
	CHECK(!slots.Read(2, false)); // already the watch's: handed over once, logged once
	CHECK(!slots.Empty(0));       // the other slots are untouched
	CHECK(!slots.Empty(1));
	CHECK(!slots.Empty(3));
}

// A read that finds a pad keeps the slot with the game.
void PadInStaysWithTheGame()
{
	EmptySlots slots;
	slots.Watched();
	CHECK(!slots.Read(0, true));
	CHECK(!slots.Empty(0));
}

// The watch finding a pad gives the slot back once; a probe that finds none leaves it with the watch.
void PlugInGivesTheSlotBack()
{
	EmptySlots slots;
	slots.Watched();
	CHECK(slots.Read(3, false));
	CHECK(!slots.Probed(3, false));
	CHECK(slots.Empty(3));
	CHECK(slots.Probed(3, true));
	CHECK(!slots.Empty(3));
	CHECK(!slots.Probed(3, true)); // given back once
	CHECK(slots.Read(3, false));   // unplugged again: the watch's again
	CHECK(slots.Empty(3));
}

// A user index outside XInput's four is never kept from XInput, and never handed over.
void OutsideXInputsSlots()
{
	EmptySlots slots;
	slots.Watched();
	CHECK(!slots.Read(-1, false));
	CHECK(!slots.Read(EmptySlots::kSlots, false));
	CHECK(!slots.Empty(-1));
	CHECK(!slots.Empty(EmptySlots::kSlots));
	CHECK(!slots.Probed(EmptySlots::kSlots, true));
}

} // namespace

int main()
{
	UnwatchedReadsEverySlot();
	EmptySlotGoesToTheWatch();
	PadInStaysWithTheGame();
	PlugInGivesTheSlotBack();
	OutsideXInputsSlots();
	std::puts("empty slots: ok");
	return 0;
}
