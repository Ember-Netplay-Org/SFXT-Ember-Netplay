#pragma once
// The SFxT room, phase 1 (docs/design/SFXT_ROOM.md): two seats over the netplay
// bridge, host-authoritative. The host sits in seat 0 (P1 side), the joiner in seat 1.
// Each player picks a team in the room; when both are ready the host starts and both
// sidecars force that match (picks, stage, both players human) into the next Versus.
#include <string>
#include <vector>

#include "ui/RoomScreen.hxx"

namespace sfxt {

// Read the peer's room lines and act on them; call once a frame.
void RoomPump();
// The match's Battle::Setting (Match.cxx): the host sends its own serialized, the guest
// takes the host's (pumps the room lines; false until it has come).
bool RoomHost();
void RoomSendSetting(const std::string& hex);
// This player's input delay choice in frames, 0 = Auto.
int RoomInputDelay();
bool RoomTakeSetting(std::string& hex);
// What the room screen draws this frame.
ui::RoomView RoomViewNow();
// What the room screen asked for (RoomScreen::Draw's result).
void RoomHandle(const std::vector<ui::Action>& actions);
// Stage codes the host can pick (const.lua "fields", type NORMAL and the bosses).
const std::vector<std::string>& RoomStages();

} // namespace sfxt
