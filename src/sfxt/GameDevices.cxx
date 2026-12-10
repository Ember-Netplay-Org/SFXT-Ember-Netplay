// The game's input devices and menu pads (GameDevices.hxx).
#include "GameDevices.hxx"

#include <cstring>

namespace sfxt::devices {

namespace {

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool Contains(const char* text, const char* part) {
	if (!text || !part) return false;
	for (; *text; ++text) {
		const char* t = text;
		const char* p = part;
		while (*p && Lower(*t) == *p) {
			++t;
			++p;
		}
		if (!*p) return true;
	}
	return false;
}

// The RTTI class name of a polymorphic object (".?AV..."): its vftable's complete object locator (slot -1) names the
// type descriptor, whose name starts 8 bytes in.
const char* ClassName(const void* object) {
	const std::uint8_t* col = reinterpret_cast<const std::uint8_t*>((*reinterpret_cast<void** const*>(object))[-1]);
	const std::uint8_t* typeDescriptor = *reinterpret_cast<const std::uint8_t* const*>(col + 12);
	return reinterpret_cast<const char*>(typeDescriptor + 8);
}

// The game's pad-manager write, through the usercall the pad manager's assign uses (eax manager, ecx menu pad, stack
// device, ret 4): the same call Ember made at fast boot. False where the build has no x86 usercall to make: the write
// then did not happen, and MenuPads never reports it as though it had.
bool WritePad(std::uintptr_t assign, void* manager, int entry, int device) {
#if defined(_MSC_VER) && defined(_M_IX86)
	uintptr_t fn = assign;
	__asm {
		push device
		mov eax, manager
		mov ecx, entry
		call dword ptr [fn]
	}
	return true;
#else
	(void)assign;
	(void)manager;
	(void)entry;
	(void)device;
	return false;
#endif
}

// One of the device's own no-argument methods, by vtable slot.
int CallDevice(const void* device, std::size_t slot) {
	using MethodFn = int(__thiscall*)(void*);
	void* object = const_cast<void*>(device);
	return reinterpret_cast<MethodFn>((*reinterpret_cast<void***>(object))[slot])(object);
}

} // namespace

bool ClassNameHas(const char* className, const char* part) { return Contains(className, part); }

bool KeyboardClass(const char* className) { return Contains(className, "keyboard"); }

MenuDevice ChooseMenuDevice(bool keyboardLast, int pressedSlot, std::span<const MenuPad> pads) {
	if (keyboardLast) return Keyboard{};
	for (const MenuPad& pad : pads)
		if (pad.connected && pad.slot == pressedSlot) return XInputPad{pad.slot};
	for (const MenuPad& pad : pads)
		if (pad.connected) return XInputPad{pad.slot};
	return Keyboard{};
}

unsigned MenuNavigationBits(unsigned keyboardBits, bool textInput) { return textInput ? 0u : keyboardBits; }

void MenuNavigation::Note(unsigned keyboardBits, unsigned padBits) {
	if (keyboardBits & ~keyboardBits_) keyboard_ = true;
	if (padBits & ~padBits_) keyboard_ = false;
	keyboardBits_ = keyboardBits;
	padBits_ = padBits;
}

bool DeviceConnected(const void* device) { return CallDevice(device, 7) == 0; }
std::uint32_t DevicePressed(const void* device) { return static_cast<std::uint32_t>(CallDevice(device, 9)); }
std::uint32_t DeviceFightWord(const void* device) { return static_cast<std::uint32_t>(CallDevice(device, 12)); }
bool DeviceTakesController(const void* device) { return CallDevice(device, 20) != 0; }

void DeviceList::Sample(DeviceListFn get) {
	const GameDeviceList* list = get ? get() : nullptr;
	void** begin = list ? list->first : nullptr;
	void** end = list ? list->last : nullptr;
	const std::size_t count = begin && end > begin ? static_cast<std::size_t>(end - begin) : 0;
	devices_.resize(count);
	for (std::size_t i = 0; i < count; ++i) {
		Device& device = devices_[i];
		device.object = begin[i];
		device.className = device.object ? ClassName(device.object) : "";
		device.keyboard = KeyboardClass(device.className);
		device.takesController = device.object && DeviceTakesController(device.object);
	}
}

std::optional<std::size_t> DeviceList::IndexOf(const void* object) const {
	for (std::size_t i = 0; i < devices_.size(); ++i)
		if (devices_[i].object == object) return i;
	return std::nullopt;
}

KeyboardPlan PlanKeyboard(const std::array<int, kMenuEntries>& entryDevices, int controllerEntry, std::span<const Device> devices,
                          std::optional<int> playerKeyboard) {
	KeyboardPlan plan;
	const auto device = [&](int index) { return index >= 0 && static_cast<std::size_t>(index) < devices.size() ? &devices[static_cast<std::size_t>(index)] : nullptr; };
	const auto playable = [&](int index) { const Device* d = device(index); return d && d->keyboard && d->takesController; };
	if (controllerEntry < 0 || controllerEntry >= kMenuEntries || !playerKeyboard || !playable(*playerKeyboard)) return plan;
	const int player = *playerKeyboard;
	std::array<int, kMenuEntries> entries = entryDevices;
	const auto entryHolds = [&](int index) { return std::find(entries.begin(), entries.end(), index) != entries.end(); };
	int& controller = entries[static_cast<std::size_t>(controllerEntry)];
	const Device* played = device(controller);
	if (controller != player && played && played->keyboard && !entryHolds(player)) {
		plan.give = ControllerGive{player, controller};
		controller = player;
	}
	// The controller entry is never a free entry: the update reads its device whatever it holds.
	const auto freeEntry = [&](std::size_t entry) { return static_cast<int>(entry) != controllerEntry && entries[entry] < 0; };
	std::size_t free = 0;
	for (int index = 0; device(index); ++index) {
		if (index == player || !playable(index) || entryHolds(index)) continue;
		while (free < entries.size() && !freeEntry(free)) ++free;
		if (free == entries.size()) break;
		plan.holds.Add({static_cast<int>(free), index});
		entries[free] = index;
	}
	return plan;
}

void MenuPads::Install(DeviceListFn list, GameAssign assign) {
	list_ = list;
	assign_ = assign;
}

void MenuPads::Sample(std::byte* manager) {
	manager_ = manager;
	devices_.Sample(list_);
	const std::optional<int> remembered = PressedKeyboard();
	std::optional<std::size_t> last;
	for (std::size_t i = 0; i < devices_.Count(); ++i) {
		const Device& device = devices_.At(i);
		if (!device.keyboard || !device.takesController || !device.object) continue;
		const bool mine = remembered == static_cast<int>(i);
		if (!DevicePressed(device.object) && !((mine || !remembered) && DeviceFightWord(device.object))) continue;
		if (mine) return; // the player's keyboard reads it: it stays
		last = i;
	}
	if (last) keyboard_ = devices_.At(*last).object;
}

MenuPads::KeyboardParking::KeyboardParking(MenuPads& pads, std::byte* manager) : manager_(manager) {
	if (!manager_) return;
	// This update's list: the plan names list indexes, so it walks the list the update is about to read.
	pads.Sample(manager_);
	std::array<int, kEntries> entryDevices{};
	for (std::size_t entry = 0; entry < entryDevices.size(); ++entry)
		std::memcpy(&entryDevices[entry], manager_ + entry * kEntryBytes, sizeof(int));
	int controller = -1;
	std::memcpy(&controller, manager_ + kControllerOffset, sizeof controller);
	const KeyboardPlan plan = PlanKeyboard(entryDevices, controller, pads.devices_.All(), pads.PressedKeyboard());
	if (plan.give) {
		if (!pads.Assign(controller, plan.give->to) || pads.EntryDevice(controller) != plan.give->to) return;
		gave_ = plan.give;
	}
	holds_ = plan.holds;
	for (std::size_t i = 0; i < holds_.Items().size(); ++i) {
		std::byte* entry = manager_ + static_cast<std::size_t>(holds_.Items()[i].entry) * kEntryBytes;
		std::memcpy(saved_[i].data(), entry, kEntryBytes);
		std::memcpy(entry, &holds_.Items()[i].device, sizeof(int));
	}
}

MenuPads::KeyboardParking::~KeyboardParking() {
	for (std::size_t i = 0; i < holds_.Items().size(); ++i)
		std::memcpy(manager_ + static_cast<std::size_t>(holds_.Items()[i].entry) * kEntryBytes, saved_[i].data(), kEntryBytes);
}

std::optional<int> MenuPads::EntryDevice(int entry) const {
	if (!manager_ || entry < 0 || entry >= kEntries) return std::nullopt;
	int device = -1;
	std::memcpy(&device, manager_ + static_cast<std::size_t>(entry) * kEntryBytes, sizeof device);
	return device >= 0 ? std::make_optional(device) : std::nullopt;
}

std::optional<int> MenuPads::PressedKeyboard() const {
	const std::optional<std::size_t> index = devices_.IndexOf(keyboard_);
	if (!index || !devices_.At(*index).keyboard) return std::nullopt;
	return static_cast<int>(*index);
}

MenuPads::FightAssignment MenuPads::GiveFightDevice(const MenuDevice& menu) {
	// One decision: the keyboard remembered from the menu's last press (its current list index, resolved by identity) or
	// the pad's list index; then one rule for what the entry already holds. Adopting a pad forgets the keyboard.
	const std::optional<int> previous = EntryDevice(kFightEntry);
	std::optional<int> device;
	bool keyboard = false;
	if (std::holds_alternative<Keyboard>(menu)) {
		keyboard = true;
		device = PressedKeyboard();
	} else {
		keyboard_ = nullptr;
		const int slot = std::get<XInputPad>(menu).slot;
		if (slot >= 0 && slot < kEntries) device = slot;
	}
	if (!device) return {keyboard ? FightAssignment::Result::NoKeyboardPress : FightAssignment::Result::Unsupported, previous, std::nullopt};
	if (previous == device) return {FightAssignment::Result::AlreadyThere, previous, std::nullopt};
	if (!Assign(kFightEntry, *device)) return {FightAssignment::Result::Unsupported, previous, std::nullopt};
	if (!replacing_) {
		replacing_ = true;
		replaced_ = previous;
	}
	return {FightAssignment::Result::Assigned, device, previous};
}

void MenuPads::ReleaseFightDevice() {
	// The keyboard is not forgotten here: the library releases the entry before the match and re-applies the menu's device
	// at the bind, which is the keyboard the player just used.
	if (!replacing_) return;
	replacing_ = false;
	const std::optional<int> previous = replaced_;
	replaced_.reset();
	if (previous) Assign(kFightEntry, *previous);
	else Assign(kFightEntry, -1);
}

bool MenuPads::Assign(int entry, int device) {
	if (!manager_ || !assign_ || entry < 0 || entry >= kEntries) return false;
	return WritePad(assign_, manager_, entry, device);
}

MenuPads& FightMenuPads() {
	static MenuPads pads;
	return pads;
}

} // namespace sfxt::devices
