#pragma once

// Fight chat over a room's fight in SFxT (the library's docs/design/FIGHT_CHAT.md): the room's feed, the message box the
// message key opens, and the quick lines (F1 to F4 on the keys, View and a direction on the pad). The library holds the
// box and the lines (sf4e::overlay::FightChat()); this file says where SFxT's fight is and what of the game's input the
// box and the chord hold back, as SFV Ember's SfvFightChat does for SFV.
//
// Threads: the window procedure, the pad update and the overlay's frame are all the game thread here (the sidecar turns
// the game's render thread off); the library's box is safe across threads in any case.

#include "sf4e/sf4e__NetplayFacade.hxx"
#include "ui/FightChatBox.hxx"

#include <windows.h>

#include <cstdint>

namespace sfxte::fightchat {

// Where fight chat finds a room's fight this frame: every room match is fought by this PC, and chat keeps off the match
// HUD's panel (`strip`, not valid when none is drawn). `shellShown`: Ember's menu is over the game.
sf4e::ui::FightChatSeat Seat(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown, sf4e::ui::MatchStripBox strip);

// A window message, before Ember's menus see it: true when fight chat took it (the message key opening the box, a quick
// line's key, what the opening press still sends). `free`: the window has the focus and nothing of Ember's holds its keys.
bool TakeMessage(UINT message, WPARAM w, LPARAM l, bool free);
// The message box is open: it holds the window's keys as a menu does, and the game's pads (PadUpdate).
bool HoldsKeys();
// The window lost the focus, or the display is reset: the box closes.
void Release();

// The game's pad update in a room's fight (`fighting`): the pad's chord sends quick lines while they are on and nothing of
// Ember's holds the pad (`menuHolds`). `pad`: the menu device's directions and buttons (SfxtPads' layout). True while the
// game's menu pads are held for fight chat: the box is open (the keyboard is one of the pad manager's devices, and a
// fight's own input is read from them).
bool PadUpdate(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool fighting, bool menuHolds, unsigned pad);
// The bits of this machine's pad word held back from the fight this frame (battle::NetplayBattle::SetLocalHold): the
// directions while the chord is held, as SFV Ember holds them.
std::uint16_t FightHold();

// The quick lines asked for since the last frame (the overlay's frame takes them every frame and sends them only while
// the shell is hidden: a line is for its moment).
unsigned TakeQuickLines();

} // namespace sfxte::fightchat
