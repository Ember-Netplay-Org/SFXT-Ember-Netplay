#pragma once

// The game's input devices and menu pads, in one owner (the sidecar's): the input driver's static device list, each
// device's RTTI class and its own status/pressed calls, the pad manager's four menu pad entries and its assign, and the
// keyboard the menu was last driven with. FastBoot's title pick and SfxtInput's fight binding read it; Match.cxx wires
// it to the game. The policy parts (ChooseMenuDevice, KeyboardClass, PlanKeyboard) are plain code on strings, pads
// and device indexes, so they unit-test without the game. Includes: the C++ library alone.

#include <algorithm>
#include <array>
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
	bool takesController = false; // DeviceTakesController: the game may give it the controller entry
};

// The game's static device list of the last Sample: one walk, each device's RTTI class classified in that walk (the
// list is small, and the object lifetime is the game's, so nothing is remembered across samples). The vector is reused,
// so a settled list allocates nothing.
class DeviceList {
public:
	std::size_t Count() const { return devices_.size(); }
	const Device& At(std::size_t index) const { return devices_[index]; }
	std::span<const Device> All() const { return devices_; }
	std::optional<std::size_t> IndexOf(const void* object) const;

private:
	friend class MenuPads;
	void Sample(DeviceListFn get);

	std::vector<Device> devices_; // this sample's walk
};

// The game's menu entries (MenuPads::kEntries).
inline constexpr int kMenuEntries = 4;

// One keyboard device parked on a free menu entry for one pad update.
struct KeyboardHold {
	int entry = -1;
	int device = -1;
	friend bool operator==(const KeyboardHold&, const KeyboardHold&) = default;
};
// At most one per free entry: a fixed list, so a pad update allocates nothing.
class KeyboardHolds {
public:
	void Add(KeyboardHold hold) { at_[count_++] = hold; }
	std::span<const KeyboardHold> Items() const { return {at_.data(), count_}; }
	friend bool operator==(const KeyboardHolds& a, const KeyboardHolds& b) {
		return a.count_ == b.count_ && std::equal(a.at_.begin(), a.at_.begin() + static_cast<std::ptrdiff_t>(a.count_), b.at_.begin());
	}

private:
	std::array<KeyboardHold, kMenuEntries> at_{};
	std::size_t count_ = 0;
};
// The controller entry given back to the player's keyboard device `to`; it played `from`.
struct ControllerGive {
	int to = -1;
	int from = -1;
	friend bool operator==(const ControllerGive&, const ControllerGive&) = default;
};
// What one pad update does about the player's keyboard (PlanKeyboard).
struct KeyboardPlan {
	std::optional<ControllerGive> give;
	KeyboardHolds holds; // the keyboard's other devices, parked for the update
	friend bool operator==(const KeyboardPlan&, const KeyboardPlan&) = default;
};

// The keyboard is one physical device that the game lists three times, in this order, each with its own key tables:
// DefaultKeyboardDevice, VirtualKeyboardDeviceB (Keyboard 2, whose default keys are W A S D for the stick and
// F G H R T Y U J for the buttons; S 0x7D5490 fills the tables) and VirtualKeyboardDeviceA (Options' Keyboard 1). The game's
// pad update (S 0x7A67F0) gives its controller entry (the manager's word at MenuPads::kControllerOffset) to every listed
// device that may hold it (Device::takesController), that no menu entry holds and that reads a new menu key press (the
// device masks keys still held), the last listed winning. So each new press of a key in both keyboards' menu tables
// (Keyboard 1 set to W A S D) moves the controller entry to the other table, and after an odd count of them (one crouch)
// the buttons play Keyboard 2's table, fight keys moving nothing: Y on Keyboard 2 is HK.
// The plan keeps the controller entry on the player's keyboard device (`playerKeyboard`, MenuPads' remembered keyboard):
// when the controller entry plays another of the keyboard's devices, `give` the player's back (unless another entry holds
// it); and the keyboard's other devices that may hold it, which no entry holds, are parked on free entries other than the
// controller entry (`entryDevices[i] < 0`) in list order, as many as there are free entries. A pad's press still takes
// the controller entry, and a menu key of the player's keyboard takes it back from a pad, as in the game. Nothing when
// there is no controller entry or no player keyboard.
KeyboardPlan PlanKeyboard(const std::array<int, kMenuEntries>& entryDevices, int controllerEntry, std::span<const Device> devices,
                          std::optional<int> playerKeyboard);

// The game's four menu pads: 56-byte entries, dword 0 the device index into the list. The pad manager is the one the
// last pad update handed; the fight's local read is entry 0 (game/VersusLaunch gives each player record its side's
// index; PadIo::ReadLocal reads slot 0). kEntries counts the game's menu entries, not Ember's XInput slots (pads::kSlots;
// the two are four apiece today and a pad's slot is a fight entry's device only because the game lists its XInput slots
// first).
class MenuPads {
public:
	static constexpr int kEntries = kMenuEntries, kEntryWords = 14, kEntryBytes = 56, kFightEntry = 0;
	// The manager's word after the entries that names the controller entry (-1: none), the one a press can move.
	static constexpr std::size_t kControllerOffset = 0xE4;

	void Install(DeviceListFn list, GameAssign assign);
	// One pad update's keyboard, for the scope of the game's pad update (Match.cxx): constructed before it, the pads
	// sampled (Sample) and the player's keyboard plan (PlanKeyboard) carried out, the controller entry given back through
	// the game's assign and the other keyboard devices parked; destroyed after it, each parked entry back byte for byte, so
	// nothing the update wrote there remains. Nothing is parked when a planned give did not take (the game's assign may
	// leave an entry as it was): parking around another keyboard device would leave the update no keyboard to give.
	class KeyboardParking {
	public:
		KeyboardParking(MenuPads& pads, std::byte* manager);
		~KeyboardParking();
		KeyboardParking(const KeyboardParking&) = delete;
		KeyboardParking& operator=(const KeyboardParking&) = delete;
		const std::optional<ControllerGive>& Gave() const { return gave_; }
		const KeyboardHolds& Holds() const { return holds_; }

	private:
		std::byte* manager_;
		std::optional<ControllerGive> gave_;
		KeyboardHolds holds_;
		std::array<std::array<std::byte, kEntryBytes>, kEntries> saved_{};
	};
	// Each pad update, before the game's own: the manager, one walk of its devices, and the player's keyboard. That is the
	// remembered keyboard device while its tables read a key, menu or fight; otherwise the last listed keyboard device
	// that may hold the controller entry and reads a menu key (the game's own rule's pick, so Keyboard 1 wins a key both
	// tables have), or, with none remembered, a fight key (a button key with no menu name counts). Only a menu key moves the player to another table, as
	// in the game's own rule. Kept across frames, so the room's release and the match's later bind cannot lose it. The keys
	// are the input driver's last poll (the update polls first), so a first press is seen one update late.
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
	// The player's keyboard (Sample): kept from pad update to pad update, so a room's release and the match's later bind
	// cannot lose it; a pad's assignment forgets it (GiveFightDevice).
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

// The device's own calls, the ones the game's pad update makes: its status (vtable slot 7: 0 when it can be read), held
// menu keys (slot 9), the fight's word its held keys make (slot 12, which the update copies into its entry's word +0x14)
// and whether the update may give it the controller entry (slot 20: never the default keyboard).
bool DeviceConnected(const void* device);
std::uint32_t DevicePressed(const void* device);
std::uint32_t DeviceFightWord(const void* device);
bool DeviceTakesController(const void* device);

} // namespace sfxt::devices
