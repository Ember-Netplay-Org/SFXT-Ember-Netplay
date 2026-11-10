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

} // namespace sfxt::ui
