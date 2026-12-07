#pragma once

// The game's input devices and menu pads, in one owner (the sidecar's): the input driver's static device list, each
// device's RTTI class and its own status/pressed calls, the pad manager's four menu pad entries and its assign, and the
// keyboard the menu was last driven with. FastBoot's title pick and SfxtInput's fight binding read it; Match.cxx wires
// it to the game. The policy parts (ChooseMenuDevice, KeyboardClass) are plain code on strings and pads, so they
// unit-test without the game. Includes: the C++ library alone.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace sfxt::devices {

// The player's device, as Ember's runtime names it: the keyboard, or an XInput pad. The game lists XInput slots 0-3
// first, so an XInput pad's slot is also the device-list index.
struct Keyboard {};
struct XInputPad {
	int slot = 0;
};
using MenuDevice = std::variant<Keyboard, XInputPad>;

// One pad of Ember's device list, for the menu-device choice.
struct MenuPad {
	int slot = 0;
	bool connected = false;
};
// The device Ember's menu follows: the keyboard when the menu was last moved with menu keys, else the pad pressed last,
// else the first connected pad, else the keyboard.
MenuDevice ChooseMenuDevice(bool keyboardLast, int pressedSlot, std::span<const MenuPad> pads);

// The keyboard bits the navigation latch may use: none while a text field has the keyboard. KeyboardMenuBits still reports
// Up/Down/Left/Right, Enter and Escape there (a field's caret and accept keys, not the menu's), so the caller gates them
// before MenuNavigation::Note.
unsigned MenuNavigationBits(unsigned keyboardBits, bool textInput);

// The device that last moved Ember's menu: a new keyboard menu bit moves it to the keyboard, a new pad menu bit moves it
// to the pad (a pad press in the same frame wins, as the prompts' device does). Typing is not a menu bit, so text entry
// never moves it: a player who types and then readies with the pad keeps the pad. `keyboardBits` is the caller's, already
// gated by MenuNavigationBits.
class MenuNavigation {
public:
	void Note(unsigned keyboardBits, unsigned padBits);
	bool Keyboard() const { return keyboard_; }

private:
	unsigned keyboardBits_ = 0, padBits_ = 0;
	bool keyboard_ = false;
};

// The input driver's static device list as the pad manager's getter returns it: first, last, end of the Device* array
// (the fields start at the returned address; not asserted to be a stock VC9 vector).
struct GameDeviceList {
	void** first;
	void** last;
	void** end;
};
using DeviceListFn = const GameDeviceList* (*)();
// The pad manager's assign: usercall eax manager, ecx menu pad, stack device, ret 4 (the game's own PadAssign).
using GameAssign = std::uintptr_t;

// One device of the game's list as the last Sample saw it.
struct Device {
	void* object = nullptr;
	const char* className = "";
	bool keyboard = false;
};

// The game's static device list of the last Sample: one walk, each device's RTTI class classified in that walk (the
// list is small, and the object lifetime is the game's, so nothing is remembered across samples). The vector is reused,
// so a settled list allocates nothing.
class DeviceList {
public:
	std::size_t Count() const { return devices_.size(); }
	const Device& At(std::size_t index) const { return devices_[index]; }
	std::optional<std::size_t> IndexOf(const void* object) const;

private:
	friend class MenuPads;
	void Sample(DeviceListFn get);

	std::vector<Device> devices_; // this sample's walk
};

// The game's four menu pads: 56-byte entries, dword 0 the device index into the list. The pad manager is the one the
// last pad update handed; the fight's local read is entry 0 (game/VersusLaunch gives each player record its side's
// index; PadIo::ReadLocal reads slot 0). kEntries counts the game's menu entries, not Ember's XInput slots (pads::kSlots;
// the two are four apiece today and a pad's slot is a fight entry's device only because the game lists its XInput slots
// first).
class MenuPads {
public:
	static constexpr int kEntries = 4, kEntryWords = 14, kEntryBytes = 56, kFightEntry = 0;

	void Install(DeviceListFn list, GameAssign assign);
	// Each pad update, after the game's own: the manager, one walk of its devices, and the keyboard a press was seen on
	// (kept across frames, so the room's release and the match's later bind cannot lose it).
	void Sample(std::byte* manager);
	const DeviceList& Devices() const { return devices_; }
	// The entry's device, none when the entry has none.
	std::optional<int> EntryDevice(int entry) const;
	struct FightAssignment {
		enum class Result {
			Assigned,       // the entry now holds `device` (it held `previous`)
			AlreadyThere,   // the entry already held the menu's device
			NoKeyboardPress, // no keyboard press has been seen since the menu's device was a pad: no game device to bind
			Unsupported,    // no pad manager, or the device cannot be named in the list
		};
		Result result = Result::Unsupported;
		std::optional<int> device;   // the entry's device after the call
		std::optional<int> previous; // what it held before, when this call wrote it
	};
	// The one decision and write for the fight's entry (SfxtInput::AssignToSide): the keyboard it remembers or the pad's
	// list index; AlreadyThere when the entry holds it, NoKeyboardPress when the menu's keyboard has no game press to name
	// (the entry is then left as it is). Adopting a pad forgets the remembered keyboard.
	FightAssignment GiveFightDevice(const MenuDevice& menu);
	// Puts the entry back as it was before the adapter's first write since the last release
	// (SfxtInput::ReleaseFromSide).
	void ReleaseFightDevice();
	// The game's pad-manager write (the game's own PadAssign): gives `entry` device `device` (-1 unassigns).
	bool Assign(int entry, int device);

private:
	std::optional<int> PressedKeyboard() const;

	DeviceListFn list_ = nullptr;
	GameAssign assign_ = 0;
	std::byte* manager_ = nullptr;
	DeviceList devices_;
	// The keyboard a press was last seen on: kept from pad update to pad update, so a room's release and the match's
	// later bind cannot lose it; a pad's assignment forgets it (GiveFightDevice).
	const void* keyboard_ = nullptr;
	bool replacing_ = false;
	std::optional<int> replaced_;
};

// The process's one: Match.cxx installs and samples it; the adapter assigns through it.
MenuPads& FightMenuPads();

// Whether a device's RTTI class name is one of the game's keyboards (DefaultKeyboardDevice, VirtualKeyboardDeviceA/B),
// case-insensitively and without allocating.
bool KeyboardClass(const char* className);
// Whether a device's RTTI class name holds `part`, case-insensitively and without allocating (FastBoot's mouse rule).
bool ClassNameHas(const char* className, const char* part);

// The device's own status (vtable slot 7: 0 when it can be read) and pressed buttons (slot 9), the calls the game's
// own pad assignment uses.
bool DeviceConnected(const void* device);
std::uint32_t DevicePressed(const void* device);

} // namespace sfxt::devices
