// The game's devices and menu pads (GameDevices.cxx): the menu-device choice, the RTTI class classification, and the
// fight's local entry over a fake device list (fake RTTI, fake device vtables) and a fake pad manager. The pad-manager
// write is the game's usercall (eax manager, ecx menu pad, stack device, ret 4), so the fake is a naked function that
// records the call and writes the entry as the game's PadAssign does.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <variant>
#include <vector>

#include "GameDevices.hxx"
#include "test_support.hxx"

using namespace sfxt::devices;

namespace {

// A game device object: its first word is the vtable pointer; the RTTI chain after it names the class. The status
// (vtable slot 7) and pressed (slot 9) methods read the object's fields.
struct FakeObject {
	void* vtable;
	int status = 0; // 0: the device can be read
	int pressed = 0;
};

// MSVC's x86 RTTI type descriptor: the type_info vtable, a spare word, then the decorated name itself (inline, at +8).
struct FakeTypeDescriptor {
	void* vftable;
	void* spare;
	char name[64];
};

struct FakeClass {
	FakeTypeDescriptor typeDescriptor;
	void* locator[4];        // byte +12 points at the type descriptor
	void* vtable[11];        // [0] is the word before the vtable pointer (the locator); slot n is [n + 1]
};

int __fastcall FakeStatus(void* self, void*) { return static_cast<FakeObject*>(self)->status; }
std::uint32_t __fastcall FakePressed(void* self, void*) { return static_cast<std::uint32_t>(static_cast<FakeObject*>(self)->pressed); }

void MakeClass(FakeClass& type, const char* name) {
	std::memset(&type, 0, sizeof type);
	std::strncpy(type.typeDescriptor.name, name, sizeof type.typeDescriptor.name - 1);
	type.locator[3] = &type.typeDescriptor;
	type.vtable[0] = type.locator;
	type.vtable[1 + 7] = reinterpret_cast<void*>(&FakeStatus);
	type.vtable[1 + 9] = reinterpret_cast<void*>(&FakePressed);
}

void MakeObject(FakeObject& object, FakeClass& type, int status = 0, int pressed = 0) {
	object.vtable = &type.vtable[1];
	object.status = status;
	object.pressed = pressed;
}

// The fake pad manager's write: record the usercall's arguments and store the device in the entry (56 bytes an entry),
// as the game's PadAssign does. Naked: eax manager, ecx menu pad, stack device, ret 4.
void* g_writeManager = nullptr;
int g_writeEntry = -1;
int g_writeDevice = -1;
int g_writeCalls = 0;

extern "C" void __declspec(naked) FakeAssign() {
	__asm {
		mov g_writeManager, eax
		mov g_writeEntry, ecx
		mov edx, [esp + 4]
		mov g_writeDevice, edx
		inc g_writeCalls
		lea edx, [ecx * 8]
		sub edx, ecx
		shl edx, 3
		add edx, eax
		mov ecx, [esp + 4]
		mov dword ptr[edx], ecx
		ret 4
	}
}

// The game's device list as the pad manager's getter returns it, over the test's own pointers.
std::vector<void*> g_objects;
GameDeviceList g_list;

const GameDeviceList* List() {
	g_list.first = g_objects.data();
	g_list.last = g_objects.data() + g_objects.size();
	g_list.end = g_list.last;
	return &g_list;
}

// A pad manager's four entries (56 bytes each, dword 0 the device).
struct FakeManager {
	std::array<unsigned char, MenuPads::kEntries * 56> bytes{};
	std::byte* Data() { return reinterpret_cast<std::byte*>(bytes.data()); }
	int Entry(int entry) const { return *reinterpret_cast<const int*>(bytes.data() + entry * 56); }
	void SetEntry(int entry, int device) { *reinterpret_cast<int*>(bytes.data() + entry * 56) = device; }
};

// One fake device list with the game's classes: XInput pads, DirectInput, the default keyboard, and two virtual
// keyboards (the last one types).
struct FakeDevices {
	FakeClass padClass, directClass, defaultClass, keyboardBClass, keyboardAClass;
	FakeObject pad0, pad1, pad2, pad3, direct, keyboardDefault, keyboardB, keyboardA;

	FakeDevices() {
		MakeClass(padClass, ".?AVPadDevice@QLOC@SFTK@XG@@");
		MakeClass(directClass, ".?AVDirectInputDevice@QLOC@SFTK@XG@@");
		MakeClass(defaultClass, ".?AVDefaultKeyboardDevice@QLOC@SFTK@XG@@");
		MakeClass(keyboardBClass, ".?AVVirtualKeyboardDeviceB@QLOC@SFTK@XG@@");
		MakeClass(keyboardAClass, ".?AVVirtualKeyboardDeviceA@QLOC@SFTK@XG@@");
		MakeObject(pad0, padClass);
		MakeObject(pad1, padClass);
		MakeObject(pad2, padClass);
		MakeObject(pad3, padClass);
		MakeObject(direct, directClass);
		MakeObject(keyboardDefault, defaultClass, 0, 0);
		MakeObject(keyboardB, keyboardBClass, 0, 0);
		MakeObject(keyboardA, keyboardAClass, 0, 0x4000);
		g_objects = {&pad0, &pad1, &pad2, &pad3, &direct, &keyboardDefault, &keyboardB, &keyboardA};
	}
};

void Classes() {
	CHECK(KeyboardClass(".?AVDefaultKeyboardDevice@QLOC@SFTK@XG@@"));
	CHECK(KeyboardClass(".?AVVirtualKeyboardDeviceA@QLOC@SFTK@XG@@"));
	CHECK(KeyboardClass("virtualkeyboarddeviceb")); // case-insensitive
	CHECK(!KeyboardClass(".?AVPadDevice@QLOC@SFTK@XG@@"));
	CHECK(!KeyboardClass(nullptr));
	CHECK(ClassNameHas(".?AVDirectInputDevice@QLOC@SFTK@XG@@", "input"));
	CHECK(!ClassNameHas(".?AVPadDevice@QLOC@SFTK@XG@@", "mouse"));
}

void MenuChoice() {
	const MenuPad pads[] = {{0, true}, {2, true}, {3, false}};
	// The keyboard after a key press, whatever pads are connected.
	CHECK(std::holds_alternative<Keyboard>(ChooseMenuDevice(true, 2, pads)));
	// The pad pressed last; else the first connected pad; else the keyboard.
	CHECK_EQ(std::get<XInputPad>(ChooseMenuDevice(false, 2, pads)).slot, 2);
	CHECK_EQ(std::get<XInputPad>(ChooseMenuDevice(false, -1, pads)).slot, 0);
	CHECK(std::holds_alternative<Keyboard>(ChooseMenuDevice(false, -1, std::span<const MenuPad>())));
}

void FightEntry() {
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0); // fast boot gave entry 0 the first XInput pad
	manager.SetEntry(1, -1);

	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	pads.Sample(manager.Data());
	CHECK_EQ(pads.Devices().Count(), 8);
	CHECK(pads.Devices().At(5).keyboard && pads.Devices().At(7).keyboard);
	CHECK(!pads.Devices().At(0).keyboard);
	CHECK(DeviceConnected(&fake.pad0) && DeviceConnected(&fake.keyboardA)); // status 0: readable
	fake.keyboardA.status = -1;
	CHECK(!DeviceConnected(&fake.keyboardA));
	fake.keyboardA.status = 0;

	// The player typed: the fight's entry takes the keyboard that reads pressed (device 7), not the default keyboard.
	g_writeCalls = 0;
	MenuPads::FightAssignment given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 7);
	CHECK_EQ(*given.previous, 0);
	CHECK_EQ(g_writeCalls, 1);
	CHECK_EQ(g_writeEntry, MenuPads::kFightEntry);
	CHECK_EQ(g_writeDevice, 7);
	CHECK_EQ(manager.Entry(0), 7);

	// Called again: the entry already holds it, so no second write.
	given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::AlreadyThere);
	CHECK_EQ(g_writeCalls, 1);

	// A later pad-driven match puts the pad back.
	given = pads.GiveFightDevice(XInputPad{1});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 1);
	CHECK_EQ(*given.previous, 7);
	CHECK_EQ(manager.Entry(0), 1);

	// Release restores what entry 0 held before the adapter's first write (the boot pick).
	pads.ReleaseFightDevice();
	CHECK_EQ(manager.Entry(0), 0);
	CHECK_EQ(g_writeCalls, 3);
}

void NoKeyboardPress() {
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0);
	fake.keyboardA.pressed = 0;
	fake.keyboardB.pressed = 0;
	fake.keyboardDefault.pressed = 0;
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	pads.Sample(manager.Data());
	g_writeCalls = 0;
	const MenuPads::FightAssignment given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::NoKeyboardPress);
	CHECK_EQ(g_writeCalls, 0);
	CHECK_EQ(manager.Entry(0), 0);
}

void ShiftedList() {
	// The player pressed a key, then a DirectInput device was plugged in: every keyboard's list index moves, but the
	// keyboard object is the same and the fight's entry follows it.
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0);
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	pads.Sample(manager.Data());
	g_writeCalls = 0;
	MenuPads::FightAssignment given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 7);
	FakeObject extra;
	MakeObject(extra, fake.directClass);
	g_objects.insert(g_objects.begin() + 4, &extra);
	pads.Sample(manager.Data());
	CHECK_EQ(pads.Devices().Count(), 9);
	given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 8);
	CHECK_EQ(*given.previous, 7);
}

void LatchedAcrossFrames() {
	// The room's release comes between the menu's key press and the match's bind, and the next pad update need not have a
	// key held. The keyboard the game read a press on stays the remembered device, so the bind re-applies it.
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0);
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	g_writeCalls = 0;
	pads.Sample(manager.Data()); // a key is held this frame
	MenuPads::FightAssignment given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 7);

	fake.keyboardA.pressed = 0;
	pads.Sample(manager.Data()); // the next game frame: no key held
	pads.ReleaseFightDevice();    // the room attaches and releases the entry
	CHECK_EQ(manager.Entry(0), 0);

	given = pads.GiveFightDevice(Keyboard{}); // the match's bind
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 7);
	CHECK_EQ(manager.Entry(0), 7);
	CHECK_EQ(g_writeCalls, 3);
}

void PadReplacesKeyboard() {
	// The menu's device is a pad now: adopting it forgets the keyboard the menu used before, so no later bind can put
	// the keyboard back by itself.
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0);
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	pads.Sample(manager.Data()); // a key was pressed
	g_writeCalls = 0;
	MenuPads::FightAssignment given = pads.GiveFightDevice(XInputPad{1});
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(g_writeCalls, 1);
	fake.keyboardA.pressed = 0;
	pads.Sample(manager.Data());
	given = pads.GiveFightDevice(Keyboard{});
	CHECK(given.result == MenuPads::FightAssignment::Result::NoKeyboardPress);
	CHECK_EQ(manager.Entry(0), 1);
	CHECK_EQ(g_writeCalls, 1);
}

void Navigation() {
	// The menu's device follows navigation, not typing: keyboard menu bits against the pad's menu buttons, a pad press in
	// the same frame winning, as the prompts' device does.
	MenuNavigation navigation;
	CHECK(!navigation.Keyboard());
	navigation.Note(0, 0); // typing: no menu bit
	CHECK(!navigation.Keyboard());
	navigation.Note(0x1, 0); // a menu key (Up)
	CHECK(navigation.Keyboard());
	navigation.Note(0, 0); // released: the keyboard stays the last mover
	CHECK(navigation.Keyboard());
	navigation.Note(0x1, 0x1); // both in one frame: the pad wins
	CHECK(!navigation.Keyboard());
	navigation.Note(0, 0);
	navigation.Note(0x1, 0); // a new key press takes it back
	CHECK(navigation.Keyboard());
}

void TextFieldGatesNavigation() {
	// A text field owns Enter (and the arrows): those bits are the field's, not the menu's, so the fight device keeps the
	// pad even while they are pressed.
	constexpr unsigned kEnter = 16; // MenuInput::Select (Enter) in KeyboardMenuBits
	const MenuPad menuPads[] = {{0, true}};
	MenuNavigation inField;
	inField.Note(MenuNavigationBits(kEnter, true), 0);
	CHECK(!inField.Keyboard());
	CHECK(std::holds_alternative<XInputPad>(ChooseMenuDevice(inField.Keyboard(), -1, menuPads)));

	MenuNavigation inMenu;
	inMenu.Note(MenuNavigationBits(kEnter, false), 0);
	CHECK(inMenu.Keyboard());
	CHECK(std::holds_alternative<Keyboard>(ChooseMenuDevice(inMenu.Keyboard(), -1, menuPads)));
	CHECK_EQ(MenuNavigationBits(kEnter, true), 0u);
	CHECK_EQ(MenuNavigationBits(kEnter, false), kEnter);
}

void TypingKeepsThePad() {
	// Typing-only keyboard use leaves the pad as the menu's and the fight's device; a key-navigated menu gives the
	// keyboard. This is the rule the player sees: MenuNavigation -> ChooseMenuDevice -> GiveFightDevice.
	FakeDevices fake;
	FakeManager manager;
	manager.SetEntry(0, 0);
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	pads.Sample(manager.Data()); // the player typed: a game keyboard press, no menu bit
	const MenuPad menuPads[] = {{0, true}};
	MenuNavigation navigation;
	navigation.Note(0, 0); // typing is not a menu move
	g_writeCalls = 0;
	MenuPads::FightAssignment given = pads.GiveFightDevice(ChooseMenuDevice(navigation.Keyboard(), -1, menuPads));
	CHECK(given.result == MenuPads::FightAssignment::Result::AlreadyThere);
	CHECK_EQ(manager.Entry(0), 0); // the pad stays
	CHECK_EQ(g_writeCalls, 0);

	navigation.Note(0x1, 0); // the player moves the menu with a key
	fake.keyboardA.pressed = 0x40;
	pads.Sample(manager.Data()); // and the game's keyboard reads the press
	given = pads.GiveFightDevice(ChooseMenuDevice(navigation.Keyboard(), -1, menuPads));
	CHECK(given.result == MenuPads::FightAssignment::Result::Assigned);
	CHECK_EQ(*given.device, 7);
	CHECK_EQ(manager.Entry(0), 7);
}

} // namespace

int main() {
	Classes();
	MenuChoice();
	FightEntry();
	NoKeyboardPress();
	ShiftedList();
	LatchedAcrossFrames();
	PadReplacesKeyboard();
	Navigation();
	TextFieldGatesNavigation();
	TypingKeepsThePad();
	std::puts("game devices: ok");
	return 0;
}
