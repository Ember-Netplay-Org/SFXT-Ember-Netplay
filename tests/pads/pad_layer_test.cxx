// The controller layer's pure parts (src/pads): the rule for the pads the game reads itself, which slot each pad takes,
// the slots' answers to the game's XInput reads, the layer's settling, the record of the game's reads that Ember's
// menus and the title's pick use, and which DirectInput copies the library's filter hides through the seam. No SDL, no
// game: the layer thread's part is what it publishes, which the tests publish themselves.
#include <windows.h>

#include <xinput.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "common/DirectInputState.hxx"
#include "common/XInputLayer.hxx"
#include "pads/PadRecord.hxx"
#include "sf4e/sf4e__Gamepads.hxx"
#include "test_support.hxx"

namespace {

using namespace sfxt::pads;
using namespace sf4e::gamepads::xinput_layer;
namespace gamepads = sf4e::gamepads;

gamepads::Pad MakePad(gamepads::Id id, const char* name, const char* path, uint16_t vid, uint16_t pid, gamepads::Type type)
{
	gamepads::Pad pad;
	pad.id = id;
	pad.identity.name = name;
	pad.identity.path = path;
	pad.vid = vid;
	pad.pid = pid;
	pad.type = type;
	pad.mapped = true;
	pad.sdlMapping = true;
	return pad;
}

// SDL's paths for the pads the tests use (as SDL's RawInput and HIDAPI backends report them).
constexpr const char* kXboxPath = R"(\\?\HID#VID_045E&PID_028E&IG_00#7&1&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030})";
constexpr const char* kDualSensePath = R"(\\?\HID#VID_054C&PID_0CE6&MI_03#8&2&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030})";
constexpr const char* kStickPath = R"(\\?\HID#VID_0F0D&PID_0092#9&3&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030})";

void ReadsItself()
{
	CHECK(XInputPath("XInput#0"));
	CHECK(XInputPath(kXboxPath));
	CHECK(XInputPath(R"(\\?\hid#vid_045e&pid_02ff&ig_00#x)")); // case does not matter
	CHECK(!XInputPath(kDualSensePath));
	CHECK(!XInputPath(kStickPath));
	CHECK(!XInputPath(""));
	CHECK(ReadsThroughXInput(MakePad(1, "Xbox", kXboxPath, 0x045E, 0x028E, gamepads::Type::Xbox360)));
	// An Xbox pad SDL reads through HIDAPI, without the IG_ path, is still the game's.
	CHECK(ReadsThroughXInput(MakePad(2, "Xbox One", "HIDAPI#1", 0x045E, 0x02EA, gamepads::Type::XboxOne)));
	CHECK(!ReadsThroughXInput(MakePad(3, "DualSense", kDualSensePath, 0x054C, 0x0CE6, gamepads::Type::PS5)));
	CHECK(!ReadsThroughXInput(MakePad(4, "Stick", kStickPath, 0x0F0D, 0x0092, gamepads::Type::PS4)));
	gamepads::Pad steam = MakePad(5, "Steam", "HIDAPI#steam", 0x054C, 0x0CE6, gamepads::Type::PS5);
	steam.identity.guid = "03000000de280000ff11000000000000"; // Steam's virtual pad, whatever pad it stands for
	CHECK(ReadsThroughXInput(steam));
}

// The library's Slots with SFxT's rule: the game's XInput pads take no slot, the layer's pads take the free ones, and
// a slot a real XInput pad answers is never given.
void SlotRule()
{
	gamepads::Slots slots(ReadsThroughXInput);
	std::vector<gamepads::Pad> pads = {MakePad(1, "Xbox", kXboxPath, 0x045E, 0x028E, gamepads::Type::Xbox360),
		MakePad(2, "DualSense", kDualSensePath, 0x054C, 0x0CE6, gamepads::Type::PS5),
		MakePad(3, "Stick", kStickPath, 0x0F0D, 0x0092, gamepads::Type::PS4)};
	const gamepads::Inventory placed = slots.Update(pads, {}, {}, 0b0001); // the Xbox pad answers slot 0 itself
	CHECK(placed.pads[0].status == gamepads::Status::GameRead);
	CHECK_EQ(placed.pads[0].slot, -1);
	CHECK(placed.pads[1].status == gamepads::Status::Slotted);
	CHECK_EQ(placed.pads[1].slot, 1);
	CHECK(placed.pads[2].status == gamepads::Status::Slotted);
	CHECK_EQ(placed.pads[2].slot, 2);
	// A stick SDL cannot map stays the game's DirectInput device.
	gamepads::Pad unmapped = MakePad(4, "Odd stick", R"(\\?\HID#VID_1234&PID_5678#1)", 0x1234, 0x5678, gamepads::Type::Unknown);
	unmapped.mapped = false;
	pads.push_back(unmapped);
	CHECK(slots.Update(pads, {}, {}, 0b0001).pads[3].status == gamepads::Status::Unmapped);
}

void PacketNumbers()
{
	SlotState slot;
	gamepads::XInputFields pressed;
	pressed.buttons = XINPUT_GAMEPAD_A;
	Advance(slot, 7, {});
	CHECK_EQ(slot.packet, 1u); // a new pad in the slot
	Advance(slot, 7, {});
	CHECK_EQ(slot.packet, 1u); // nothing changed
	Advance(slot, 7, pressed);
	CHECK_EQ(slot.packet, 2u);
	Advance(slot, 0, pressed);
	CHECK_EQ(slot.packet, 3u); // the pad left: its buttons go with it
	CHECK(slot.fields == gamepads::XInputFields{});
}

void Settling()
{
	CHECK(Settled(LayerState::NotStarted, 0, 0));
	CHECK(!Settled(LayerState::Starting, 1000, 1000));
	CHECK(!Settled(LayerState::Starting, 1000, 1000 + kStartLimitMs - 1));
	CHECK(Settled(LayerState::Starting, 1000, 1000 + kStartLimitMs)); // stuck: the game goes on without it
	CHECK(Settled(LayerState::Placed, 1000, 1000));
	CHECK(Settled(LayerState::Off, 1000, 1000));
	CHECK(Settled(LayerState::Failed, 1000, 1000));
	CHECK_EQ(std::string(Describe(LayerState::Placed)), std::string("running"));

	CHECK(LayerSettled()); // never started
	SetLayerState(LayerState::Starting);
	CHECK(!LayerSettled());
	SetLayerState(LayerState::Placed);
	CHECK(LayerSettled());
	WaitUntilSettled(); // returns at once
	CHECK(CurrentLayerState() == LayerState::Placed);
}

void Answers()
{
	ClearSlots();
	XINPUT_STATE state{};
	XINPUT_CAPABILITIES capabilities{};
	CHECK(!FillState(1, &state)); // the layer holds nothing: the read goes on to XInput
	CHECK(!FillCapabilities(1, &capabilities));
	CHECK(!SetMotors(1, XINPUT_VIBRATION{100, 200}));
	CHECK(!PadInSlot(1));

	gamepads::Pad dualSense = MakePad(9, "DualSense", kDualSensePath, 0x054C, 0x0CE6, gamepads::Type::PS5);
	dualSense.slot = 1;
	dualSense.status = gamepads::Status::Slotted;
	std::array<SlotState, kSlots> slots{};
	gamepads::XInputFields fields;
	fields.buttons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP;
	fields.leftTrigger = 255;
	fields.leftX = -32768;
	fields.rightY = 1234;
	Advance(slots[1], dualSense.id, fields);
	Publish(slots, {dualSense});

	CHECK(!FillState(0, &state));
	CHECK(!FillState(-1, &state));
	CHECK(!FillState(kSlots, &state));
	CHECK(!FillState(1, nullptr));
	CHECK(FillState(1, &state));
	CHECK_EQ(state.dwPacketNumber, 1ul);
	CHECK_EQ(state.Gamepad.wButtons, static_cast<WORD>(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP));
	CHECK_EQ(state.Gamepad.bLeftTrigger, 255);
	CHECK_EQ(state.Gamepad.sThumbLX, -32768);
	CHECK_EQ(state.Gamepad.sThumbRY, 1234);

	CHECK(FillCapabilities(1, &capabilities));
	CHECK_EQ(capabilities.Type, XINPUT_DEVTYPE_GAMEPAD);
	CHECK_EQ(capabilities.SubType, XINPUT_DEVSUBTYPE_GAMEPAD); // never an arcade stick's reading
	CHECK_EQ(capabilities.Vibration.wLeftMotorSpeed, 65535);

	const std::optional<gamepads::Pad> inSlot = PadInSlot(1);
	CHECK(inSlot);
	CHECK_EQ(inSlot->identity.name, std::string("DualSense"));
	CHECK(!PadInSlot(2));

	CHECK(SetMotors(1, XINPUT_VIBRATION{100, 200}));
	CHECK(RequestedMotors()[1] == (Motors{9, 100, 200}));
	Publish(slots, {dualSense}); // the same pad keeps its motors
	CHECK(RequestedMotors()[1] == (Motors{9, 100, 200}));
	std::array<SlotState, kSlots> replaced = slots;
	Advance(replaced[1], 10, {});
	Publish(replaced, {});
	CHECK(RequestedMotors()[1] == Motors{}); // a new pad in the slot starts still

	ClearSlots();
	CHECK(!FillState(1, &state));
	CHECK(PublishedPads().empty());
}

// The library's DirectInputFilter hides a DirectInput device when the published pads serve it (Served over the seam).
void DirectInputCopies()
{
	ClearSlots();
	gamepads::Pad dualSense = MakePad(9, "DualSense", kDualSensePath, 0x054C, 0x0CE6, gamepads::Type::PS5);
	dualSense.slot = 1;
	dualSense.status = gamepads::Status::Slotted;
	gamepads::Pad xbox = MakePad(1, "Xbox", kXboxPath, 0x045E, 0x028E, gamepads::Type::Xbox360);
	xbox.status = gamepads::Status::GameRead;
	gamepads::Pad unmapped = MakePad(4, "Odd stick", R"(\\?\HID#VID_1234&PID_5678#1)", 0x1234, 0x5678, gamepads::Type::Unknown);
	unmapped.status = gamepads::Status::Unmapped;
	std::array<SlotState, kSlots> slots{};
	Advance(slots[1], dualSense.id, {});
	Publish(slots, {dualSense, xbox, unmapped});

	const auto served = [](uint16_t vid, uint16_t pid, const char* path) {
		return gamepads::Served(static_cast<uint32_t>(pid) << 16 | vid, path, sf4e::Gamepads::ReadPads());
	};
	CHECK(served(0x054C, 0x0CE6, kDualSensePath));                // the layer's pad: its copy is hidden
	CHECK(served(0x054C, 0x0CE6, R"(\\?\HID#other)"));             // by its VID:PID when the paths differ
	CHECK(!served(0x045E, 0x028E, kXboxPath));                     // the game reads it itself
	CHECK(!served(0x1234, 0x5678, R"(\\?\HID#VID_1234&PID_5678#1)")); // SDL cannot map it: the game keeps it
	CHECK(!served(0x0F0D, 0x0092, kStickPath));                    // SDL does not list it
	ClearSlots();
	CHECK(!served(0x054C, 0x0CE6, kDualSensePath)); // the layer stopped: nothing is hidden
}

XINPUT_GAMEPAD Gamepad(WORD buttons, SHORT x = 0, SHORT y = 0)
{
	XINPUT_GAMEPAD pad{};
	pad.wButtons = buttons;
	pad.sThumbLX = x;
	pad.sThumbLY = y;
	return pad;
}

void Recording()
{
	CHECK_EQ(PressedLast(), -1);
	CHECK(!LastSeen(0).connected);
	CHECK(!LastSeen(-1).connected);
	CHECK(!LastSeen(4).connected);

	const XINPUT_GAMEPAD idle = Gamepad(0);
	Record(0, &idle);
	Record(2, &idle);
	Record(3, nullptr);
	CHECK(LastSeen(0).connected);
	CHECK(!LastSeen(3).connected);
	CHECK_EQ(PressedLast(), -1);
	CHECK(Reads() == (std::array<uint64_t, 4>{1, 0, 1, 1}));

	const XINPUT_GAMEPAD a = Gamepad(XINPUT_GAMEPAD_A);
	Record(2, &a);
	CHECK_EQ(PressedLast(), 2);
	CHECK_EQ(LastSeen(2).buttons, static_cast<uint16_t>(XINPUT_GAMEPAD_A));
	const XINPUT_GAMEPAD start = Gamepad(XINPUT_GAMEPAD_START);
	Record(0, &start);
	CHECK_EQ(PressedLast(), 0);
	Record(2, &a); // held, not pressed again
	CHECK_EQ(PressedLast(), 0);
	const XINPUT_GAMEPAD leaning = Gamepad(0, 0, kStickLean + 1);
	Record(2, &idle);
	Record(2, &leaning); // a stick lean is a press too
	CHECK_EQ(PressedLast(), 2);
	CHECK_EQ(LastSeen(2).stick, 1);
	CHECK(LastSeen(2).Held());

	XINPUT_GAMEPAD triggers = idle;
	triggers.bLeftTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
	triggers.bRightTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD + 1;
	Record(2, &triggers);
	CHECK(!LastSeen(2).leftTrigger);
	CHECK(LastSeen(2).rightTrigger);
	Record(3, &triggers);
	CHECK_EQ(PressedLast(), 3);
	Record(2, &idle);
	triggers.bLeftTrigger = 255;
	triggers.bRightTrigger = 0;
	Record(2, &triggers);
	CHECK(LastSeen(2).leftTrigger);
	CHECK_EQ(PressedLast(), 2);
	CHECK(!LastSeen(2).rightTrigger);
	Record(2, nullptr);
	CHECK(!LastSeen(2).leftTrigger);

	CHECK_EQ(StickDirections(Gamepad(0, 0, kStickLean)), 0); // at the threshold: not yet
	CHECK_EQ(StickDirections(Gamepad(0, 0, -kStickLean - 1)), 2);
	CHECK_EQ(StickDirections(Gamepad(0, -32768, 0)), 4);
	CHECK_EQ(StickDirections(Gamepad(0, 32767, 32767)), 9);
	CHECK_EQ(StickDirections(Gamepad(0, 7849, -7849)), 0); // inside the dead zone
}

} // namespace

int main()
{
	ReadsItself();
	SlotRule();
	PacketNumbers();
	Settling();
	Answers();
	DirectInputCopies();
	Recording();
	std::puts("pad layer: ok");
	return 0;
}
