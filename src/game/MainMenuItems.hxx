#pragma once

// The game's main menu item that leads into its own online menus: LIVE Battle, entry 2 of the top window's item jump
// table (docs/design/online/ADDRESSES.md top.jt2 and top.case2, ONLINE_FLOW.md). Ember's xlive is offline only, so those
// menus can only search forever. With an owner, choosing the item asks the owner first. When the owner takes it, the
// game's case never runs: the selection handler's own exit runs instead, with the window's busy flag cleared so it takes
// input again (FRaccie's OnlineItemCase did the same). Otherwise the game's case runs as before. The LIVE item (entry 9,
// the Games for Windows LIVE guide, XShowGuideUI) opens no online menu and stays the game's. Includes: Windows.

#include "BattleAddresses.hxx"

#include <cstdint>

namespace sfxt::game {

// The top window's item jump table, the selection handler's exit and the busy flag's offset in the window, as VAs at the
// preferred base (the busy flag is an offset).
struct MainMenuTable {
	std::uintptr_t cases = 0;
	std::uintptr_t exit = 0;
	std::uint32_t busyOffset = 0;
};
const MainMenuTable& MainMenuTableFor(ExeBuild build);

constexpr int kLiveBattleItem = 2;

// Game thread, as the item is chosen: true takes the item from the game.
using MenuItemOwner = bool (*)(int item);

// Puts the owner's case into the table's LIVE Battle entry in the image at `image`. False, with nothing changed, when the
// entry cannot be written. Once per process: the entry keeps the game's case for the owner's refusals.
bool RouteLiveBattleItem(const MainMenuTable& table, MenuItemOwner owner, const void* image = MainImage());

} // namespace sfxt::game
