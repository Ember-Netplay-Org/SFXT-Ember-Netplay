#pragma once
// The room's link to the sidecar (EMBER-UI): this machine's Ember room (ember::Online over room::Client, BUILD_PLAN
// I12) on EmberNet, for SF4 Ember's Online Play UI in the overlay (RoomOverlay.cxx). The room and its UI are Ember's;
// the battle is the netcode side's: the game's online battle with GGPO on its online hooks (SC2), FLOW walking the
// game's menus underneath. This header is the small interface between the two, and says what each side calls.
//
// The UI side (RoomOverlay.cxx) calls Frame while the overlay is open.
// The netcode side provides (docs/design/online/BUILD_PLAN.md I12, "what the netcode side must provide"):
//   - every line EmberNet_PollLine returns goes to OnLine first (lobby::OnLine passes them on, so both of the
//     sidecar's line pumps do already); a line it takes is the room's alone;
//   - Pump once a frame whether the overlay is open or not, so the room's lines flow during a battle;
//   - a match from TakeMatch is the next online battle: its machines and slots are the battle plan (PL), FLOW takes
//     the fighters through the game's menus to it, everyone else spectates; its end goes back with Report (the
//     winning side, a draw, abandoned, or Failed with why the rollback session did not open);
//   - while FLOW walks the game's menus for the room, Ember's screens stay over them (Curtain, DrawCurtain in
//     RoomOverlay.hxx) without holding the game's menu pads.
#include "room/RoomModel.hxx"

#include <cstdint>
#include <optional>
#include <string>

namespace sfxt::roomlink {

// A line from EmberNet: true when it is a room line (taken), false for the channel's other readers.
bool OnLine(int from, const std::string& line);
// The bridge's members into the room, the room's lines out, its events kept for TakeMatch.
void Pump();
// The match the room started last, once (every machine of the room gets the same one).
std::optional<room::Match> TakeMatch();
// How this machine's battle of `match` ended.
void Report(std::uint32_t match, room::Outcome outcome, const std::string& why = {});
// FLOW is taking this machine through the game's menus for its room (seated, not in a battle): Ember's screens
// should cover them.
bool Curtain();

// The UI side: one frame of Ember's shell over the room, between ImGui's NewFrame and Render.
void Frame();
// One frame of the room board with no input, over the game's menus while FLOW walks them (Curtain).
void FrameCurtain();

} // namespace sfxt::roomlink
