// What XInput has in its slots, learned off the game thread (XInputWatch.hxx).
#include "pads/XInputWatch.hxx"

namespace sfxt::pads {

bool XInputWatch::Readable(int slot) const
{
	return !InRange(slot) || !watched_.load() || padIn_[slot].load();
}

bool XInputWatch::Lost(int slot)
{
	if (!InRange(slot) || !watched_.load()) return false;
	return padIn_[slot].exchange(false);
}

std::optional<bool> XInputWatch::PadIn(int slot) const
{
	if (!InRange(slot) || !watched_.load()) return std::nullopt;
	return padIn_[slot].load();
}

} // namespace sfxt::pads
