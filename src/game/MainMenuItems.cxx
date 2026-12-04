// The main menu's LIVE Battle item (MainMenuItems.hxx).
#include "MainMenuItems.hxx"

#include "CodeWrite.hxx"

namespace sfxt::game {

namespace {

// From FRaccie's build table (Sfxt.hxx before the Ember re-base): topMenuCases, topMenuExit, topMenuBusy.
constexpr MainMenuTable kSteam{0xB38758, 0xB38731, 0x1F0};
constexpr MainMenuTable kCommunity{0xB33C0C, 0xB33BEC, 0x1DC};

MenuItemOwner s_owner;
std::uintptr_t s_native; // the game's case: an absolute address in this image, relocated by the loader
std::uintptr_t s_exit;
std::uint32_t s_busy;

bool __cdecl AskOwner(int item)
{
	return s_owner(item);
}

// The table's entry: the switch jumps here with the window in ebx and every register as the game's case wants it.
__declspec(naked) void LiveBattleCase()
{
	__asm {
		pushad
		push kLiveBattleItem
		call AskOwner
		add esp, 4
		test al, al
		popad                        ; keeps the flags
		jz native
		mov eax, s_busy
		mov dword ptr [ebx + eax], 0 ; the window takes input again
		jmp dword ptr [s_exit]
	native:
		jmp dword ptr [s_native]
	}
}

} // namespace

const MainMenuTable& MainMenuTableFor(ExeBuild build)
{
	return build == ExeBuild::Steam ? kSteam : kCommunity;
}

bool RouteLiveBattleItem(const MainMenuTable& table, MenuItemOwner owner, const void* image)
{
	if (s_owner || !owner) return false;
	auto* entry = reinterpret_cast<std::uintptr_t*>(Resolve(table.cases, image)) + kLiveBattleItem;
	const std::uintptr_t native = *entry, ours = reinterpret_cast<std::uintptr_t>(&LiveBattleCase);
	s_native = native;
	s_exit = reinterpret_cast<std::uintptr_t>(Resolve(table.exit, image));
	s_busy = table.busyOffset;
	s_owner = owner; // before the entry: the game thread may choose the item as soon as it is written
	if (WriteCode(entry, &ours, sizeof ours)) return true;
	s_owner = nullptr;
	return false;
}

} // namespace sfxt::game
