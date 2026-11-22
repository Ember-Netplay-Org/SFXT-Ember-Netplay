#include "RoomOverlay.hxx"
#include "Guests.hxx"
#include "MenuPad.hxx"
#include "OnlineLobby.hxx"
#include "Room.hxx"
#include "RoomLink.hxx"
#include "Sfxt.hxx"
#include <ui/ControllerNavigation.hxx>
#include <ui/GameMenu.hxx>
#include <ui/SelectionArt.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <utility>

namespace sfxt { namespace overlay {
namespace {
std::unique_ptr<sf4e::ui::SelectionArt> g_art;
IDirect3DDevice9* g_device;
ui::RoomScreen g_screen;

// assets\selection beside the sidecar DLL, as Ember's recovery window finds its art.
std::wstring AssetRoot() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&AssetRoot), &self);
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    return (std::filesystem::path(path).parent_path() / L"assets" / L"selection").wstring();
}
// An XInput pad adds Ember's other menu buttons (X, Y, View, LB and RB: the Settings tabs, Options), as Ember's own
// overlay reads it (ControllerButtons).
unsigned XInputButtons() {
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i, &state) != ERROR_SUCCESS) continue;
        const auto b = state.Gamepad.wButtons;
        const unsigned held = (b & XINPUT_GAMEPAD_DPAD_UP ? 1 : 0) | (b & XINPUT_GAMEPAD_DPAD_DOWN ? 2 : 0) |
                              (b & XINPUT_GAMEPAD_DPAD_LEFT ? 4 : 0) | (b & XINPUT_GAMEPAD_DPAD_RIGHT ? 8 : 0);
        std::uint32_t physical = 0;
        if (b & XINPUT_GAMEPAD_A) physical |= sf4e::input::xinput::A;
        if (b & XINPUT_GAMEPAD_B) physical |= sf4e::input::xinput::B;
        if (b & XINPUT_GAMEPAD_X) physical |= sf4e::input::xinput::X;
        if (b & XINPUT_GAMEPAD_Y) physical |= sf4e::input::xinput::Y;
        if (b & XINPUT_GAMEPAD_BACK) physical |= sf4e::input::xinput::View;
        if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) physical |= sf4e::input::xinput::LB;
        if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) physical |= sf4e::input::xinput::RB;
        return sf4e::ui::ControllerButtons(held, sf4e::input::PadXInput, physical, sf4e::input::MenuButtons{});
    }
    return 0;
}
// The game's menu pads as the menus' pad input: whatever the game reads as a pad (XInput,
// DirectInput, the Deck's under Proton) moves the room. The game's directions use the
// menus' bits; its confirm and back are 0x40 and 0x80 (MenuPad.hxx).
// A button already held when the room opens (the confirm that chose LIVE) counts once released.
void FeedPad() {
    static int lastFrame;
    static unsigned blocked;
    const unsigned game = MenuPadHeld();
    unsigned held = (game & menupad::kDpad) | (game & menupad::kConfirm ? sf4e::ui::MenuInput::Select : 0) |
                    (game & menupad::kBack ? sf4e::ui::MenuInput::Back : 0) | XInputButtons();
    if (ImGui::GetFrameCount() != lastFrame + 1) blocked = held;
    lastFrame = ImGui::GetFrameCount();
    blocked &= held;
    held &= ~blocked;
    sf4e::ui::SetMenuInput({held, ImGui::GetTime()});
    sf4e::ui::SetMenuGlyphs(held && XInputButtons() ? sf4e::input::PadXInput : sf4e::input::PadKeyboard, sf4e::input::MenuButtons{});
}

// I11 SFXT_SHELL (SFXT-SHELL): which interface the overlay draws on the V2 kit. SFxT's own screens
// (src/sfxt/ui/shell) are the default since Beta 12 (the owner's parity call, 2026-11-16); `sf4` is SF4 Ember's
// shell through the EMBER-UI glue, the way back.
bool SfxtShellWanted() {
    static const bool wanted = [] {
        const char* shell = getenv("SFXT_SHELL");
        const bool on = !(shell && !strcmp(shell, "sf4"));
        Log("room: %s", on ? "SFxT's own screens draw the room (SFXT_SHELL=sf4 for SF4 Ember's shell)"
                           : "SFXT_SHELL=sf4: SF4 Ember's shell draws the room");
        return on;
    }();
    return wanted;
}

}

void Prepare(IDirect3DDevice9* device, float height) {
    if (device != g_device) {
        Release();
        g_art = std::make_unique<sf4e::ui::SelectionArt>(device, L"", AssetRoot());
        sf4e::ui::SetMenuArt(g_art.get());
        sf4e::ui::SetAtlasBuildLog([](const char* line) { Log("overlay: %s", line); });
        ui::UseLook();
        g_device = device;
    }
    // The V2 scale rule: the picture's height over 1080 lines, never below 1, times the player's interface scale.
    if (sf4e::ui::ApplyTheme((std::max)(1.f, height / 1080), roomlink::InterfaceScale())) ImGui_ImplDX9_InvalidateDeviceObjects();
    g_art->Pump();
    FeedPad();
}

std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages) {
    return g_screen.Draw(view, ui::RosterWith(guests::Playable()), stages);
}

void DrawNative() {
    if (SfxtShellWanted()) roomlink::FrameSfxt(true);
    else roomlink::Frame();
}

// A curtain is opaque: the game's online menus under it (the Endless lobby, its select) never show through Ember's
// translucent panels. With `input` it is the room board open over the lobby (ui/Cursor.hxx EmberScreens).
void DrawCurtain(bool input) {
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(16, 10, 10, 255));
    // SFxT's board stays up while FLOW walks (the handoff is a board state, ROOM_CONNECT_UX §5.3.6).
    if (SfxtShellWanted()) roomlink::FrameSfxt(input);
    else roomlink::FrameCurtain(input);
    // BETA4: the game's select and versus under the curtain (the Endless lobby's subtree off its lobby screen): its
    // music plays, its screens do not show, so the curtain says where the game is, and whom its select waits for.
    if (!input && lobby::InEndless() && !lobby::OnLobbyScreen()) {
        const std::string status = roomlink::SelectStatus(SelectWaitShown());
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        const float size = ImGui::GetFontSize() * 1.4f;
        const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, status.c_str());
        const ImVec2 at{(io.DisplaySize.x - text.x) / 2, io.DisplaySize.y * 0.85f};
        draw->AddRectFilled({at.x - 16, at.y - 8}, {at.x + text.x + 16, at.y + text.y + 8}, IM_COL32(0, 0, 0, 200), 6);
        draw->AddText(ImGui::GetFont(), size, at, IM_COL32(240, 240, 240, 255), status.c_str());
    }
}

void Release() {
    sf4e::ui::SetMenuArt(nullptr);
    g_art.reset();
    g_device = nullptr;
}
} }
