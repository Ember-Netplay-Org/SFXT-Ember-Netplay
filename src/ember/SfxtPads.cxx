// The pads Ember's shell reads in SFxT (SfxtPads.hxx).
#include "ember/SfxtPads.hxx"

#include "pads/PadRecord.hxx"

#include "common/PadKind.hxx"

namespace sfxte::pads {

Pad Read(int slot)
{
	const sfxt::pads::PadSeen seen = sfxt::pads::LastSeen(slot);
	if (!seen.connected) return {};
	Pad pad;
	pad.connected = true;
	pad.dpad = sf4e::input::xinput::Directions(seen.buttons);
	pad.directions = pad.dpad | seen.stick;
	pad.physical = sf4e::input::xinput::Physical(seen.buttons);
	pad.triggers = (seen.leftTrigger ? sf4e::input::xinput::LT : 0) | (seen.rightTrigger ? sf4e::input::xinput::RT : 0);
	return pad;
}

} // namespace sfxte::pads
