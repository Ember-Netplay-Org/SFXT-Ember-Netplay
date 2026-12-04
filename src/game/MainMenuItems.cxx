// The main menu's LIVE Battle item (MainMenuItems.hxx).
#include "MainMenuItems.hxx"


namespace sfxt::game {

namespace {

MenuItemOwner s_owner;
std::uintptr_t s_native; // the game's case (the slot's entry before the hook): an absolute address in this image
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

void RouteLiveBattleItem(HookSet& hooks, const PortAddresses::LiveBattle& table, MenuItemOwner owner, const void* image)
{
	s_owner = owner;
	s_exit = reinterpret_cast<std::uintptr_t>(Resolve(table.exit.va, image));
	s_busy = table.busyOffset;
	auto** entry = reinterpret_cast<void**>(Resolve(table.cases.va, image)) + kLiveBattleItem;
	hooks.AttachSlot(entry, reinterpret_cast<void*>(&LiveBattleCase), reinterpret_cast<void**>(&s_native), "liveBattle.cases",
		Resolve(table.nativeCase.va, image));
}

} // namespace sfxt::game
