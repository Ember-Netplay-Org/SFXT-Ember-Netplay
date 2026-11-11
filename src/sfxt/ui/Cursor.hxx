#pragma once
// The mouse cursor over Ember's screens (BETA2-UI). The game hides the Windows cursor, so while an Ember screen is
// open (the F9 menu, the room / Online Play UI) ImGui draws its own into the frame (io.MouseDrawCursor): it shows in
// exclusive fullscreen, windowed and under Proton alike, as it is only pixels in the game's back buffer. ImGui's
// Win32 backend then sets the Windows cursor to none (SetCursor, never ShowCursor), so there is no second cursor.
// While no screen is open the backend leaves the Windows cursor alone (NoMouseCursorChange): the game's ShowCursor
// count and its own SetCursor are never touched, so closing gives the game back exactly the cursor it had.
#include <imgui.h>

namespace sfxt::ui {

// Before ImGui_ImplWin32_NewFrame, every frame.
inline void EmberCursor(ImGuiIO& io, bool screenOpen) {
	io.MouseDrawCursor = screenOpen;
	if (screenOpen) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
}

// BETA3: which one Ember screen shows this frame, and whether it owns the mouse, the keyboard and the cursor. Beta 2
// drew the curtain (the room board with no input and no cursor) for the whole of the game's Endless lobby once the
// room's overlay closed for it: players saw a second Ember screen they could not use, and F10 only swapped it for the
// overlay. Now the curtain covers only FLOW's walk through the game's menus (BETA5: not the lobby's select and versus,
// which show, with the player's menu presses still held while FLOW picks); on the lobby screen it is the room board itself (the sidecar opens the overlay there, opaque) or nothing
// once the player closes it. Whatever shows with input draws the cursor; nothing else does.
enum class Screen { None, Room, Curtain };
struct Screens {
	Screen shown = Screen::None;
	bool opaque = false; // the game's menus never show through (the curtain; the room board over the game's lobby)
	bool input = false;  // ImGui takes the mouse and the keyboard (WndProc), and draws the cursor (EmberCursor)
};
// `curtain`: FLOW drives the game's menus for the room now (roomlink::Curtain); `inLobby`: in the game's Endless lobby.
inline Screens EmberScreens(bool menuOpen, bool roomOpen, bool curtain, bool inLobby) {
	Screens s;
	s.shown = roomOpen ? Screen::Room : curtain ? Screen::Curtain : Screen::None;
	s.opaque = s.shown == Screen::Curtain || (s.shown == Screen::Room && inLobby);
	s.input = menuOpen || s.shown == Screen::Room;
	return s;
}
// The room board opens by itself on arriving at the game's lobby screen (and on each way back to it after a battle).
inline bool OpensRoomBoard(bool wasOnLobbyScreen, bool onLobbyScreen) { return onLobbyScreen && !wasOnLobbyScreen; }
// BETA5: and closes by itself when the room's match leaves the lobby screen (its select, versus) and whenever an online
// battle shows. Beta 4 left the board, opaque, over the select and into the versus; F10 then swapped it for the curtain.
inline bool ClosesRoomBoard(bool wasOnLobbyScreen, bool onLobbyScreen, bool battleShows) {
	return battleShows || (wasOnLobbyScreen && !onLobbyScreen);
}

} // namespace sfxt::ui
