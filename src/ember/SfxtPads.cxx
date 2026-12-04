// The pads Ember's shell reads in SFxT (SfxtPads.hxx).
#include "ember/SfxtPads.hxx"

#include "common/PadKind.hxx"

#include <windows.h>
#include <xinput.h>

namespace sfxte::pads {

namespace {

// Past a third of the stick's travel, as the game's own menus take a direction.
constexpr int kStickThreshold = 32767 / 3;

unsigned StickDirections(const XINPUT_GAMEPAD& pad)
{
	return (pad.sThumbLY > kStickThreshold ? 0x1u : 0u) | (pad.sThumbLY < -kStickThreshold ? 0x2u : 0u) |
		(pad.sThumbLX < -kStickThreshold ? 0x4u : 0u) | (pad.sThumbLX > kStickThreshold ? 0x8u : 0u);
}

} // namespace

Pad Read(int slot)
{
	XINPUT_STATE state{};
	if (slot < 0 || slot >= kSlots || XInputGetState(static_cast<DWORD>(slot), &state) != ERROR_SUCCESS) return {};
	Pad pad;
	pad.connected = true;
	pad.directions = sf4e::input::xinput::Directions(state.Gamepad.wButtons) | StickDirections(state.Gamepad);
	pad.physical = sf4e::input::xinput::Physical(state.Gamepad.wButtons);
	return pad;
}

} // namespace sfxte::pads
