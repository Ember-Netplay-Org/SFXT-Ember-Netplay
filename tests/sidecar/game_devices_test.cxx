// The game's devices and menu pads (GameDevices.cxx): the menu-device choice, the RTTI class classification, and the
// fight's local entry over a fake device list (fake RTTI, fake device vtables) and a fake pad manager. The pad-manager
// write is the game's usercall (eax manager, ecx menu pad, stack device, ret 4), so the fake is a naked function that
// records the call and writes the entry as the game's PadAssign does.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "GameDevices.hxx"
#include "test_support.hxx"

using namespace sfxt::devices;

namespace {

// A game device object: its first word is the vtable pointer; the RTTI chain after it names the class. The status
// (vtable slot 7), pressed (slot 9), fight word (slot 12) and controller (slot 20) methods read the object's fields.
struct FakeObject {
	void* vtable;
	int status = 0; // 0: the device can be read
	int pressed = 0; // held menu keys
	int fight = 0;   // held fight keys
	int takesController = 1; // the game may give it the controller entry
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
	void* vtable[22];        // [0] is the word before the vtable pointer (the locator); slot n is [n + 1]
};

int __fastcall FakeStatus(void* self, void*) { return static_cast<FakeObject*>(self)->status; }
std::uint32_t __fastcall FakePressed(void* self, void*) { return static_cast<std::uint32_t>(static_cast<FakeObject*>(self)->pressed); }
std::uint32_t __fastcall FakeFight(void* self, void*) { return static_cast<std::uint32_t>(static_cast<FakeObject*>(self)->fight); }
int __fastcall FakeTakesController(void* self, void*) { return static_cast<FakeObject*>(self)->takesController; }

void MakeClass(FakeClass& type, const char* name) {
	std::memset(&type, 0, sizeof type);
	std::strncpy(type.typeDescriptor.name, name, sizeof type.typeDescriptor.name - 1);
	type.locator[3] = &type.typeDescriptor;
	type.vtable[0] = type.locator;
	type.vtable[1 + 7] = reinterpret_cast<void*>(&FakeStatus);
	type.vtable[1 + 9] = reinterpret_cast<void*>(&FakePressed);
	type.vtable[1 + 12] = reinterpret_cast<void*>(&FakeFight);
	type.vtable[1 + 20] = reinterpret_cast<void*>(&FakeTakesController);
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

// A pad manager's four entries (56 bytes each, dword 0 the device), then its words: +0xE4 the controller entry.
struct FakeManager {
	std::array<unsigned char, 0xF0> bytes{};
	FakeManager() { SetController(-1); }
	std::byte* Data() { return reinterpret_cast<std::byte*>(bytes.data()); }
	int Entry(int entry) const { return *reinterpret_cast<const int*>(bytes.data() + entry * 56); }
	void SetEntry(int entry, int device) { *reinterpret_cast<int*>(bytes.data() + entry * 56) = device; }
	void SetController(int entry) { *reinterpret_cast<int*>(bytes.data() + MenuPads::kControllerOffset) = entry; }
	int Controller() const { return *reinterpret_cast<const int*>(bytes.data() + MenuPads::kControllerOffset); }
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
		keyboardDefault.takesController = 0; // the game's DefaultKeyboardDevice vf20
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

// The game's device list as the keyboard plan sees it, in the game's order: XInput slots 0-3, the default keyboard, then
// Keyboard 2 (VirtualKeyboardDeviceB) and Keyboard 1 (VirtualKeyboardDeviceA).
constexpr int kDefaultKeyboard = 4, kKeyboard2 = 5, kKeyboard1 = 6;

std::vector<Device> GameOrder() {
	std::vector<Device> devices(7);
	for (int pad = 0; pad < 4; ++pad) devices[static_cast<std::size_t>(pad)].takesController = true;
	devices[kDefaultKeyboard].keyboard = true; // never the controller
	devices[kKeyboard2] = {nullptr, "", true, true};
	devices[kKeyboard1] = {nullptr, "", true, true};
	return devices;
}

bool Parks(const KeyboardHolds& holds, KeyboardHold hold) { return holds.Items().size() == 1 && holds.Items()[0] == hold; }

void Plan() {
	const std::vector<Device> devices = GameOrder();
	using Entries = std::array<int, kMenuEntries>;
	const auto plan = [&](Entries entries, int controller, std::optional<int> player) { return PlanKeyboard(entries, controller, devices, player); };
	constexpr int k1 = kKeyboard1, k2 = kKeyboard2;

	// The controller entry plays Keyboard 1, the player's: Keyboard 2 waits on the first free entry. The default keyboard
	// is not parked (the game never gives it the controller).
	KeyboardPlan p = plan({k1, -1, -1, -1}, 0, k1);
	CHECK(!p.give);
	CHECK(Parks(p.holds, {1, k2}));
	// The game moved it to Keyboard 2, or it plays the default keyboard: Keyboard 1 back, Keyboard 2 parked.
	p = plan({k2, -1, -1, -1}, 0, k1);
	CHECK(p.give == (ControllerGive{k1, k2}));
	CHECK(Parks(p.holds, {1, k2}));
	p = plan({kDefaultKeyboard, -1, -1, -1}, 0, k1);
	CHECK(p.give == (ControllerGive{k1, kDefaultKeyboard}));
	CHECK(Parks(p.holds, {1, k2}));
	// A Keyboard 2 player gets Keyboard 2 back.
	p = plan({k1, -1, -1, -1}, 0, k2);
	CHECK(p.give == (ControllerGive{k2, k1}));
	CHECK(Parks(p.holds, {1, k1}));
	// A pad plays it: no give (the pad's press took it); Keyboard 2 still parked, so a key both keyboards read gives Keyboard 1.
	p = plan({0, -1, -1, -1}, 0, k1);
	CHECK(!p.give);
	CHECK(Parks(p.holds, {1, k2}));
	// The controller entry need not be entry 0, and is never a free entry itself.
	p = plan({-1, -1, k1, -1}, 2, k1);
	CHECK(Parks(p.holds, {0, k2}));
	p = plan({-1, -1, -1, -1}, 0, k1);
	CHECK(!p.give);
	CHECK(Parks(p.holds, {1, k2}));
	// Nothing: no player keyboard, the default keyboard or a pad as the player's, no controller entry or one out of range,
	// a device past the list.
	CHECK(plan({k2, -1, -1, -1}, 0, std::nullopt) == KeyboardPlan{});
	CHECK(plan({k2, -1, -1, -1}, 0, kDefaultKeyboard) == KeyboardPlan{});
	CHECK(plan({k2, -1, -1, -1}, 0, 0) == KeyboardPlan{});
	CHECK(plan({k2, -1, -1, -1}, -1, k1) == KeyboardPlan{});
	CHECK(plan({k2, -1, -1, -1}, 4, k1) == KeyboardPlan{});
	CHECK(plan({k2, -1, -1, -1}, 0, 9) == KeyboardPlan{});
	// Two players on one keyboard (an entry holds each): nothing to give or park. No free entry: nothing parked.
	CHECK(plan({k2, k1, -1, -1}, 0, k1) == KeyboardPlan{});
	p = plan({k1, 0, 1, 2}, 0, k1);
	CHECK(!p.give);
	CHECK(p.holds.Items().empty());
}

// The game's pad update's controller rule (S 0x7A67F0, the device list's lock off): the devices that may be the
// controller, can be read and that no entry holds are the candidates. A controller entry whose device may not hold it
// (the default keyboard) or cannot be read takes every candidate in list order; otherwise only the ones that read a held
// menu key. The last one wins.
void GameControllerRule(FakeManager& manager) {
	const int controller = manager.Controller();
	if (controller < 0 || controller >= MenuPads::kEntries) return;
	const int playing = manager.Entry(controller);
	if (playing < 0 || static_cast<std::size_t>(playing) >= g_objects.size()) return; // the game would read no device
	std::vector<bool> held(g_objects.size());
	for (int entry = 0; entry < MenuPads::kEntries; ++entry)
		if (manager.Entry(entry) >= 0 && static_cast<std::size_t>(manager.Entry(entry)) < held.size()) held[static_cast<std::size_t>(manager.Entry(entry))] = true;
	const auto* object = static_cast<const FakeObject*>(g_objects[static_cast<std::size_t>(playing)]);
	const bool dead = !object->takesController || object->status != 0;
	for (std::size_t device = 0; device < g_objects.size(); ++device) {
		const auto* candidate = static_cast<const FakeObject*>(g_objects[device]);
		if (!held[device] && candidate->takesController && candidate->status == 0 && (dead || candidate->pressed)) manager.SetEntry(controller, static_cast<int>(device));
	}
}

// One pad update as the hook runs it: the parking for the update's scope around the game's rule.
std::optional<ControllerGive> PadUpdate(MenuPads& pads, FakeManager& manager) {
	const MenuPads::KeyboardParking parking(pads, manager.Data());
	GameControllerRule(manager);
	return parking.Gave();
}

// The field report's keyboard, no pad connected: Keyboard 1 set to W A S D and Y U I / H J K. S is also Keyboard 2's down
// and Y its HK (its defaults), so the quarter circle's S reads a menu press on both keyboards and Y a fight press on both.
struct ReportKeyboard {
	FakeDevices fake;
	FakeManager manager;
	MenuPads pads;
	explicit ReportKeyboard(int controllerDevice) {
		g_objects = {&fake.pad0, &fake.pad1, &fake.pad2, &fake.pad3, &fake.keyboardDefault, &fake.keyboardB, &fake.keyboardA};
		for (FakeObject* pad : {&fake.pad0, &fake.pad1, &fake.pad2, &fake.pad3}) pad->status = -1;
		fake.keyboardA.pressed = 0;
		manager.SetEntry(0, controllerDevice);
		for (int entry = 1; entry < MenuPads::kEntries; ++entry) manager.SetEntry(entry, -1);
		manager.SetController(0);
		pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	}
	void HoldS(bool held) { fake.keyboardA.pressed = fake.keyboardB.pressed = held ? 0x2 : 0; }
	void HoldY(bool held) {
		fake.keyboardA.fight = held ? 0x10 : 0;  // LP on Keyboard 1
		fake.keyboardB.fight = held ? 0x800 : 0; // HK on Keyboard 2
	}
};

void TheGameFlipsWithoutParking() {
	// The report: with S held on both keyboards, the game's rule moves the controller entry to the other table every
	// update, so the buttons after it play whichever table it was left on. The default keyboard reading S too changes
	// nothing (it is never the controller).
	ReportKeyboard report(kKeyboard1);
	report.HoldS(true);
	report.fake.keyboardDefault.pressed = 0x2;
	GameControllerRule(report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard2);
	GameControllerRule(report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	GameControllerRule(report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard2);
}

void KeyboardStaysAcrossUpdates() {
	ReportKeyboard report(kKeyboard1);
	report.HoldS(true);
	// A free entry's own words, which the update must not keep anything of.
	std::memset(report.manager.bytes.data() + 56, 0x5A, 56);
	report.manager.SetEntry(1, -1);
	const FakeManager before = report.manager;
	g_writeCalls = 0;
	{
		const MenuPads::KeyboardParking parking(report.pads, report.manager.Data());
		CHECK(!parking.Gave());
		CHECK(Parks(parking.Holds(), {1, kKeyboard2}));
		CHECK_EQ(report.manager.Entry(1), kKeyboard2);
		GameControllerRule(report.manager);
		report.manager.bytes[56 + 20] = 0x11; // the update writes the parked entry's words
	}
	CHECK_EQ(report.manager.Entry(0), kKeyboard1); // Keyboard 1 kept
	CHECK(report.manager.bytes == before.bytes);   // the parked entry is back byte for byte
	CHECK_EQ(g_writeCalls, 0);

	// The next updates park the same and give nothing.
	for (int update = 0; update < 3; ++update) CHECK(!PadUpdate(report.pads, report.manager));
	CHECK(report.manager.bytes == before.bytes);

	// Then Y, a key both keyboards' fight tables have and neither's menu: Keyboard 1 stays the player's.
	report.HoldS(false);
	report.HoldY(true);
	PadUpdate(report.pads, report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	CHECK(report.pads.GiveFightDevice(Keyboard{}).device == kKeyboard1);
}

void KeyboardOnlyBoot() {
	// Fast boot gave the controller entry the default keyboard, which may not hold it: with no key read yet the game gives
	// every candidate in turn, Keyboard 1 last. The player's first key, on both tables, keeps it there.
	ReportKeyboard report(kDefaultKeyboard);
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	report.HoldS(true);
	g_writeCalls = 0;
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	CHECK_EQ(report.manager.Entry(1), -1);
	report.HoldS(false);
	report.HoldY(true);
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	CHECK_EQ(g_writeCalls, 0);
}

void LeftOnKeyboardTwo() {
	// The game left the controller entry on Keyboard 2 (an update before the parking): the player's next key, on both
	// tables, gives Keyboard 1 back through the game's assign, and Keyboard 2 is parked from then on.
	ReportKeyboard report(kKeyboard2);
	report.HoldS(true);
	g_writeCalls = 0;
	CHECK(PadUpdate(report.pads, report.manager) == (ControllerGive{kKeyboard1, kKeyboard2}));
	CHECK_EQ(g_writeCalls, 1);
	CHECK_EQ(g_writeEntry, 0);
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	CHECK_EQ(report.manager.Entry(1), -1);
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
}

void FirstFightKeyPicks() {
	// No keyboard remembered and no menu key yet: a button key alone names the player's keyboard, the last table that
	// reads it, as the game's own rule would.
	ReportKeyboard report(kKeyboard2);
	report.HoldY(true);
	CHECK(PadUpdate(report.pads, report.manager) == (ControllerGive{kKeyboard1, kKeyboard2}));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
}

void KeyboardTwoPlayer() {
	// A menu key only Keyboard 2's tables have makes Keyboard 2 the player's; a key both have keeps it.
	ReportKeyboard report(kKeyboard1);
	report.fake.keyboardB.pressed = 0x40;
	CHECK(PadUpdate(report.pads, report.manager) == (ControllerGive{kKeyboard2, kKeyboard1}));
	CHECK_EQ(report.manager.Entry(0), kKeyboard2);
	report.fake.keyboardB.pressed = 0;
	report.HoldS(true);
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard2);
}

void OtherTablesFightKeyMovesNothing() {
	// A Keyboard 1 player brushes a key only Keyboard 2's fight table has (F, its LP): the game's rule moves nothing on a
	// fight key, and neither does the player's keyboard.
	ReportKeyboard report(kKeyboard1);
	report.HoldS(true);
	PadUpdate(report.pads, report.manager);
	report.HoldS(false);
	report.fake.keyboardB.fight = 0x10;
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
	report.fake.keyboardB.fight = 0;
	report.HoldY(true);
	PadUpdate(report.pads, report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
}

void PadTakesItAndKeyboardTakesBack() {
	// A pad's press takes the controller entry, as in the game; no give follows it. A menu key of the player's keyboard
	// takes it back, and Keyboard 2 (parked) cannot.
	ReportKeyboard report(kKeyboard1);
	report.fake.pad1.status = 0;
	report.HoldS(true);
	PadUpdate(report.pads, report.manager);
	report.HoldS(false);
	report.fake.pad1.pressed = 0x1;
	PadUpdate(report.pads, report.manager);
	CHECK_EQ(report.manager.Entry(0), 1);
	report.fake.pad1.pressed = 0;
	CHECK(!PadUpdate(report.pads, report.manager));
	CHECK_EQ(report.manager.Entry(0), 1);
	report.HoldS(true);
	PadUpdate(report.pads, report.manager);
	CHECK_EQ(report.manager.Entry(0), kKeyboard1);
}

// The game's assign, declining: it leaves the entry as it was (as PadAssign may).
extern "C" void __declspec(naked) FakeAssignDeclines() {
	__asm {
		inc g_writeCalls
		ret 4
	}
}

void DeclinedGiveParksNothing() {
	// The give did not take: nothing is parked around a keyboard device the update could then not leave.
	ReportKeyboard report(kKeyboard2);
	report.pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssignDeclines));
	report.HoldS(true);
	g_writeCalls = 0;
	const FakeManager before = report.manager;
	{
		const MenuPads::KeyboardParking parking(report.pads, report.manager.Data());
		CHECK_EQ(g_writeCalls, 1);
		CHECK(!parking.Gave());
		CHECK(parking.Holds().Items().empty());
	}
	CHECK(report.manager.bytes == before.bytes);
}

void NoManagerNoParking() {
	FakeDevices fake;
	MenuPads pads;
	pads.Install(&List, reinterpret_cast<GameAssign>(&FakeAssign));
	const MenuPads::KeyboardParking parking(pads, nullptr);
	CHECK(!parking.Gave());
	CHECK(parking.Holds().Items().empty());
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
	Plan();
	TheGameFlipsWithoutParking();
	KeyboardStaysAcrossUpdates();
	KeyboardOnlyBoot();
	LeftOnKeyboardTwo();
	FirstFightKeyPicks();
	KeyboardTwoPlayer();
	OtherTablesFightKeyMovesNothing();
	PadTakesItAndKeyboardTakesBack();
	DeclinedGiveParksNothing();
	NoManagerNoParking();
	std::puts("game devices: ok");
	return 0;
}
