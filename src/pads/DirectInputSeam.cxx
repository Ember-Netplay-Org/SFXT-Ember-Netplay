// The library's DirectInputFilter decides which of the game's DirectInput devices to hide by asking for the controller
// layer's pads (its ServesDevice: sf4e::Gamepads::ReadPads, a one-definition seam). SF4 Ember's layer answers from its
// own inventory; SFxT Ember's answers with the pads its layer thread published (pads/PadSlots), slot and status included.
#include "pads/PadSlots.hxx"

#include "sf4e/sf4e__Gamepads.hxx"

namespace sf4e::Gamepads {
std::vector<gamepads::Pad> ReadPads()
{
	return sfxt::pads::PublishedPads();
}
} // namespace sf4e::Gamepads
