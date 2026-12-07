// The game's reads of empty XInput slots, kept off the game thread (EmptySlots.hxx).
#include "pads/EmptySlots.hxx"

namespace sfxt::pads {

void EmptySlots::Watched()
{
	watched_.store(true);
}

bool EmptySlots::Empty(int slot) const
{
	return InRange(slot) && empty_[slot].load();
}

bool EmptySlots::Read(int slot, bool padIn)
{
	if (padIn || !InRange(slot) || !watched_.load()) return false;
	return !empty_[slot].exchange(true);
}

bool EmptySlots::Probed(int slot, bool padIn)
{
	if (!padIn || !InRange(slot)) return false;
	return empty_[slot].exchange(false);
}

} // namespace sfxt::pads
