#pragma once
// The SFxT room (docs/design/SFXT_ROOM.md): up to four members over the netplay bridge's
// star (the host and three guests), host-authoritative, winner stays. The members wait in a
// line; its first two play (P1, P2), each with the team they picked in the room. When both
// are ready the host starts, and their sidecars force that match (picks, stage, both players
// human) into the next Versus. The winner stays at the front, the loser goes to the back.
#include <string>
#include <vector>

#include "ui/RoomScreen.hxx"

namespace sfxt {

// Read the peer's room lines and act on them; call once a frame.
void RoomPump();
// The match's Battle::Setting (Match.cxx): its P1 player sends its own serialized, P2 takes
// P1's (pumps the room lines; false until it has come).
bool RoomLeads();
void RoomSendSetting(const std::string& hex);
// This player's input delay choice in frames, 0 = Auto.
int RoomInputDelay();
bool RoomTakeSetting(std::string& hex);
// What the room screen draws this frame.
ui::RoomView RoomViewNow();
// The public room list as RoomViewNow shows it (NetRoomList's lines parsed); `listing` while a fetch runs. The
// native room (RoomOverlay's DrawNative) takes only this, not the whole forced room's view.
std::vector<ui::ListedRoom> ListedRoomsNow(bool& listing);
// The version on the public room list (the room protocol and the game data), as RoomViewNow's.
const std::string& RoomVersion();
// The parts RoomVersion is hashed from (the game data, the voice language, the sim class), for the log.
const std::string& RoomFingerprint();
// The game data the rooms want ("Complete PC Fix v1.2") and, when this game is an outdated release of it, how to fix
// that ("This game is Complete PC Fix v1.1: update it to v1.2", else ""): patch::GameDataNames, once, as the fingerprint.
const std::string& RoomDataTarget();
const std::string& RoomDataUpdate();
// What the room screen asked for (RoomScreen::Draw's result).
void RoomHandle(const std::vector<ui::Action>& actions);
// Computes the room version (the data fingerprint: the manifest, every gameplay file's bytes) so the room
// screen's first frame does not; from a thread of the sidecar's own at start. A caller that comes first waits.
void WarmRoomVersion();
// Stage codes the host can pick (const.lua "fields", type NORMAL and the bosses).
const std::vector<std::string>& RoomStages();

} // namespace sfxt
