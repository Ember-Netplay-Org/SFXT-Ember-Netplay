// The game's input devices and menu pads (GameDevices.hxx).
#include "GameDevices.hxx"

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

bool DeviceConnected(const void* device) {
	using StatusFn = int(__thiscall*)(void*);
	void* object = const_cast<void*>(device);
	return reinterpret_cast<StatusFn>((*reinterpret_cast<void***>(object))[7])(object) == 0;
}

std::uint32_t DevicePressed(const void* device) {
	using PressedFn = int(__thiscall*)(void*);
	void* object = const_cast<void*>(device);
	return static_cast<std::uint32_t>(reinterpret_cast<PressedFn>((*reinterpret_cast<void***>(object))[9])(object));
}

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
	}
}

std::optional<std::size_t> DeviceList::IndexOf(const void* object) const {
	for (std::size_t i = 0; i < devices_.size(); ++i)
		if (devices_[i].object == object) return i;
	return std::nullopt;
}

void MenuPads::Install(DeviceListFn list, GameAssign assign) {
	list_ = list;
	assign_ = assign;
}

void MenuPads::Sample(std::byte* manager) {
	manager_ = manager;
	devices_.Sample(list_);
	for (std::size_t i = 0; i < devices_.Count(); ++i) {
		const Device& device = devices_.At(i);
		if (device.keyboard && device.object && DevicePressed(device.object)) {
			keyboard_ = device.object;
			break;
		}
	}
}

std::optional<int> MenuPads::EntryDevice(int entry) const {
	if (!manager_ || entry < 0 || entry >= kEntries) return std::nullopt;
	const int device = *reinterpret_cast<const int*>(manager_ + static_cast<std::size_t>(entry) * kEntryBytes);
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
