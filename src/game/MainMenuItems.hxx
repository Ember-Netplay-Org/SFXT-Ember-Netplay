#pragma once

// The game's main menu item that leads into its own online menus: LIVE Battle, entry 2 of the top window's item jump
// table (docs/design/online/ADDRESSES.md top.jt2 and top.case2, ONLINE_FLOW.md). Ember's xlive is offline only, so those
// menus can only search forever. With an owner, choosing the item asks the owner first. When the owner takes it, the
// game's case never runs: the selection handler's own exit runs instead, with the window's busy flag cleared so it takes
// input again (FRaccie's OnlineItemCase did the same). Otherwise the game's case runs as before. The LIVE item (entry 9,
// the Games for Windows LIVE guide, XShowGuideUI) opens no online menu and stays the game's. Includes: Windows.

#include "HookSet.hxx"
#include "PortAddresses.hxx"

#include <cstdint>

namespace sfxt::game {

constexpr int kLiveBattleItem = 2;

// Game thread, as the item is chosen: true takes the item from the game.
using MenuItemOwner = bool (*)(int item);

// The owner's case for the LIVE Battle entry of the top window's item jump table (PortAddresses liveBattle: the table, the
// game's case it must hold, the selection handler's exit and the window's busy flag) in the image at `image`, as a slot of
// `hooks`: it goes in, verified, with the rest of the set, or not at all. Once per process; the game's case stays the one
// the owner's refusals run.
void RouteLiveBattleItem(HookSet& hooks, const PortAddresses::LiveBattle& table, MenuItemOwner owner, const void* image = MainImage());

} // namespace sfxt::game
