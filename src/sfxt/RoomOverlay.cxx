#include "RoomOverlay.hxx"
#include "Sfxt.hxx"
#include <ui/GameMenu.hxx>
#include <ui/SelectionArt.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <windows.h>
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
// The game's menu pads as the menus' pad input: whatever the game reads as a pad (XInput,
// DirectInput, the Deck's under Proton) moves the room. The game's directions use the
// menus' bits; its confirm and back are 0x40 and 0x80.
// A button already held when the room opens (the confirm that chose LIVE) counts once released.
void FeedPad() {
    static int lastFrame;
    static unsigned blocked;
    unsigned game = MenuPadHeld();
    if (ImGui::GetFrameCount() != lastFrame + 1) blocked = game;
    lastFrame = ImGui::GetFrameCount();
    blocked &= game;
    game &= ~blocked;
    sf4e::ui::MenuInput input;
    input.held = (game & 0xF) | (game & 0x40 ? sf4e::ui::MenuInput::Select : 0) | (game & 0x80 ? sf4e::ui::MenuInput::Back : 0);
    sf4e::ui::SetMenuInput(input);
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
