// The library's DirectInputFilter decides which of the game's DirectInput devices to hide by asking for the controller
// layer's pads (its ServesDevice: sf4e::Gamepads::ReadPads, a one-definition seam). SF4 Ember's layer answers from its
// own inventory; SFxT Ember's answers with the pads the library's XInput layer published (common/XInputLayer), slot and
// status included.
#include "common/XInputLayer.hxx"
#include "sf4e/sf4e__Gamepads.hxx"

namespace sf4e::Gamepads {
std::vector<gamepads::Pad> ReadPads()
{
	return gamepads::xinput_layer::PublishedPads();
}
} // namespace sf4e::Gamepads
