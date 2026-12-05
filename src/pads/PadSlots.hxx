#pragma once

// The controller layer's slots (docs/design/EMBER_SHELL.md, "The controller layer"): what the layer thread
// (pads/LayerThread) publishes for the game's XInput reads (pads/GameImports) and for Ember's menus, and the rule for the
// pads the game reads itself.
//
// SFxT reads pads through XInput (xinput1_3: XInputGetState, XInputSetState, XInputGetCapabilities, by ordinal) and
// through DirectInput (one enumeration of the game controllers at the input driver's start). A PlayStation pad, a Switch
// Pro pad or an arcade stick in its PlayStation or DirectInput mode reaches the game only through DirectInput, where
// Ember's menus cannot read it, and where the game reads it with its own layout. The layer reads those pads with SDL
// and answers the game's reads of an XInput slot no real XInput pad holds with the pad's state; the pad's DirectInput
// copy is hidden from the game (the library's DirectInputFilter), so no pad reaches the game twice.
//
// Which pad takes which slot is the library's model (common/GamepadSlots: Classify and Slots, with the slots real XInput
// pads hold as occupied). Links no SDL, so the tests link it.

#include "common/GamepadSlots.hxx"
#include "common/XInputMapping.hxx"

#include <windows.h>

#include <xinput.h>

#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace sfxt::pads {

// XInput's slots.
constexpr int kSlots = 4;

// SDL's joystick instance id: never 0, and a pad plugged in again gets a new one.
using PadId = sf4e::gamepads::Id;

// Windows names an XInput device's interface with "IG_" (Microsoft's "XInput and DirectInput"), and SDL's own XInput
// backend names its devices "XInput#N". Case does not matter in a device path.
inline bool XInputPath(std::string_view path)
{
	if (path.substr(0, 7) == "XInput#") return true;
	for (size_t i = 0; i + 3 <= path.size(); i++) {
		if (std::toupper(static_cast<unsigned char>(path[i])) == 'I' && std::toupper(static_cast<unsigned char>(path[i + 1])) == 'G' &&
			path[i + 2] == '_') {
			return true;
		}
	}
	return false;
}

// SFxT's rule for a pad it reads itself through XInput (the library's GameReadsPad): an XInput device (an Xbox pad, a
// stick in its XInput mode) or Steam's virtual pad. The layer never opens one. Every other pad SDL maps is the layer's,
// a DirectInput stick included: the game would read it through DirectInput, which Ember's menus cannot.
inline bool GameReadsItself(const sf4e::gamepads::Pad& pad)
{
	using sf4e::gamepads::Type;
	return XInputPath(pad.identity.path) || pad.type == Type::Xbox360 || pad.type == Type::XboxOne || sf4e::gamepads::SteamVirtual(pad);
}

// A slot as the game reads it from the layer: its pad (0: the layer does not hold it), XINPUT_STATE's packet number and
// gamepad.
struct SlotState {
	PadId id = 0;
	uint32_t packet = 0;
	sf4e::gamepads::XInputFields fields;
};

// XInput's packet number changes whenever the state does: a new pad in the slot, or any button, trigger or stick.
inline void Advance(SlotState& slot, PadId id, const sf4e::gamepads::XInputFields& fields)
{
	if (id != slot.id || fields != slot.fields) slot.packet++;
	slot.id = id;
	slot.fields = id ? fields : sf4e::gamepads::XInputFields{};
}

// The layer's life, for what waits on its first placement (the game's DirectInput enumeration, the title's pick).
enum class LayerState {
	NotStarted, // the sidecar did not start it (no game imports patched)
	Starting,   // SDL starts and lists the pads
	Placed,     // the pads have their slots; DirectInput copies of the layer's pads are hidden from now on
	Off,        // the player's setting (settings.json's controllerLayer)
	Failed,     // SDL could not start, or the thread could not
	Stopped,    // the game's exit
};
const char* Describe(LayerState state);

// How long anything waits for the layer to place the pads: SDL lists them in well under a second, so past this it is
// taken as stuck, and the game goes on without it.
constexpr uint64_t kStartLimitMs = 3000;

// Whether the layer has said where the pads are, or never will: anything but Starting, or Starting for longer than
// kStartLimitMs. `startedMs` is when it began starting.
inline bool Settled(LayerState state, uint64_t startedMs, uint64_t nowMs)
{
	return state != LayerState::Starting || nowMs - startedMs >= kStartLimitMs;
}

// --- The published states (PadSlots.cxx). Any thread.

// The layer thread: its state (Starting records the time Settled counts from).
void SetLayerState(LayerState state);
LayerState CurrentLayerState();
bool LayerSettled();
// The calling thread waits until the layer has settled (at most kStartLimitMs from its start).
void WaitUntilSettled();

// The layer thread, after each read of its pads: the slots' states, and SDL's pads with the slot each holds.
void Publish(const std::array<SlotState, kSlots>& slots, std::vector<sf4e::gamepads::Pad> pads);
// SDL's pads as last published (the library's Pad, slot and status included), for the DirectInput filter.
std::vector<sf4e::gamepads::Pad> PublishedPads();
// The pad the layer holds in a slot.
std::optional<sf4e::gamepads::Pad> PadInSlot(int slot);

// The game's XInput reads: false when the layer does not hold the slot, so the call goes on to XInput.
bool FillState(int slot, XINPUT_STATE* state);
// A wired gamepad with every button, both triggers, both sticks and both motors.
bool FillCapabilities(int slot, XINPUT_CAPABILITIES* capabilities);
// The game's XInputSetState: the motors are kept for the layer thread to apply (RequestedMotors).
bool SetMotors(int slot, const XINPUT_VIBRATION& vibration);

// The motors the game last asked of a slot, for the pad the slot held then.
struct Motors {
	PadId id = 0;
	uint16_t left = 0, right = 0;
	bool operator==(const Motors&) const = default;
};
std::array<Motors, kSlots> RequestedMotors();

// Forgets every slot and pad (the layer stops holding any).
void ClearSlots();

} // namespace sfxt::pads
