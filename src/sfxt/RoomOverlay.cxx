#include "RoomOverlay.hxx"
#include "../ui/GameMenu.hxx"
#include "../ui/SelectionArt.hxx"
#include "../ui/Theme.hxx"
#include "../ui/V2.hxx"
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <filesystem>
#include <memory>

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
// The first connected pad's menu buttons as ImGui's gamepad keys (the screen's navigation reads those).
// ponytail: the game still sees the pad too; hold its menu input while the room is open once the pad manager hook exists.
void FeedPad() {
    static WORD last;
    WORD held = 0;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i, &state) == ERROR_SUCCESS) { held = state.Gamepad.wButtons; break; }
    }
    static const struct { WORD mask; ImGuiKey key; } map[] = {
        {XINPUT_GAMEPAD_DPAD_UP, ImGuiKey_GamepadDpadUp}, {XINPUT_GAMEPAD_DPAD_DOWN, ImGuiKey_GamepadDpadDown},
        {XINPUT_GAMEPAD_DPAD_LEFT, ImGuiKey_GamepadDpadLeft}, {XINPUT_GAMEPAD_DPAD_RIGHT, ImGuiKey_GamepadDpadRight},
        {XINPUT_GAMEPAD_A, ImGuiKey_GamepadFaceDown}, {XINPUT_GAMEPAD_B, ImGuiKey_GamepadFaceRight},
        {XINPUT_GAMEPAD_X, ImGuiKey_GamepadFaceLeft}, {XINPUT_GAMEPAD_Y, ImGuiKey_GamepadFaceUp},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, ImGuiKey_GamepadL1}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, ImGuiKey_GamepadR1},
        {XINPUT_GAMEPAD_BACK, ImGuiKey_GamepadBack}, {XINPUT_GAMEPAD_START, ImGuiKey_GamepadStart}};
    for (const auto& m : map) if ((held ^ last) & m.mask) ImGui::GetIO().AddKeyEvent(m.key, (held & m.mask) != 0);
    last = held;
}
}

void Prepare(IDirect3DDevice9* device, float height) {
    if (device != g_device) {
        Release();
        g_art = std::make_unique<sf4e::ui::SelectionArt>(device, L"", AssetRoot());
        sf4e::ui::SetMenuArt(g_art.get());
        sf4e::ui::v2::SetOn(true);
        g_device = device;
    }
    // The V2 scale rule: the picture's height over 1080 lines, never below 1.
    if (sf4e::ui::ApplyTheme((std::max)(1.f, height / 1080), 1.f, true)) ImGui_ImplDX9_InvalidateDeviceObjects();
    g_art->Pump();
    FeedPad();
}

std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages) {
    return g_screen.Draw(view, ui::DefaultRoster(), stages);
}

void Release() {
    sf4e::ui::SetMenuArt(nullptr);
    g_art.reset();
    g_device = nullptr;
}
} }
