#include "RoomOverlay.hxx"
#include "EmberNetClient.hxx"
#include "Expiry.hxx"
#include "Instance.hxx"
#include "NativeRoom.hxx"
#include "Sfxt.hxx"
#include <ui/GameMenu.hxx>
#include <ui/SelectionArt.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <windows.h>
#include <algorithm>
#include <cstdlib>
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

// With Ember's xlive.dll the room is the native one (D15), by the same test as SC1's native bridge spawn (Sidecar.cxx
// NativeRoom), so this screen's Host and Join start the native bridge. Without it the forced room keeps its screen.
// ponytail: the F9 menu's "Portable" checkbox off sends NetHost to the direct-IP room even here; it is a debug switch.
bool NativeActive() { return NativeOnlineEnabled(getenv("SFXT_NATIVE_ONLINE"), EmberNetClient::Get().Version()); }

native::Origin BootOrigin(std::string& code) {
    const instance::RoomSpec room = instance::BootRoom();
    code = room.ticket;
    switch (room.kind) {
    case instance::RoomKind::Host: return native::Origin::Host;
    case instance::RoomKind::Join: return native::Origin::Join;
    case instance::RoomKind::Hub: return native::Origin::Hub;
    case instance::RoomKind::None:
    case instance::RoomKind::Invalid: break;
    }
    return native::Origin::None;
}

// EmberNet and the bridge this frame; the public list comes parsed in the forced room's view (RoomViewNow).
native::Inputs NativeInputs(const ui::RoomView& view) {
    native::Inputs in;
    EmberNetClient& net = EmberNetClient::Get();
    in.seated = net.Self(in.self);
    EmberNetMember members[native::kMaxMembers]{};
    const int count = (std::min)(net.Members(members, native::kMaxMembers), native::kMaxMembers);
    in.members.assign(members, members + (std::max)(count, 0));
    in.ticket = NetTicket();
    in.netStatus = NetStatus();
    if (!expiry::OnlineAllowed()) in.blocked = expiry::Reason();
    in.warning = expiry::Incompatible();
    in.rooms = view.rooms;
    in.listing = view.listing;
    in.version = view.version;
    return in;
}

// SC1's native spawn does the work: NetHost and NetJoin start `sfxt-bridge host|join ... --base B` (StartNativeRoom).
void NativeDo(const native::Effect& effect) {
    switch (effect.kind) {
    case native::Effect::Kind::None: return;
    case native::Effect::Kind::Host: Log("room: native host"); NetHost(); return;
    case native::Effect::Kind::Join: Log("room: native join %s", effect.text.c_str()); NetJoin(effect.text.c_str()); return;
    case native::Effect::Kind::Leave: Log("room: native leave"); NetLeave(); return;
    case native::Effect::Kind::List: NetListRooms(); return;
    case native::Effect::Kind::SetPublic: Log("room: native %s", effect.text.empty() ? "private" : "public"); NetPublic(effect.text); return;
    case native::Effect::Kind::Close: CloseRoomOverlay(); return;
    }
}

void DrawNativeRoom(const ui::RoomView& view) {
    static native::Room room = [] {
        std::string code;
        const native::Origin boot = BootOrigin(code);
        return native::Room(boot, code);
    }();
    const native::Inputs in = NativeInputs(view);
    for (const ui::NativeAction& action : g_screen.DrawNative(room.View(in))) NativeDo(room.Apply(action, in));
}
}

void Prepare(IDirect3DDevice9* device, float height) {
    if (device != g_device) {
        Release();
        g_art = std::make_unique<sf4e::ui::SelectionArt>(device, L"", AssetRoot());
        sf4e::ui::SetMenuArt(g_art.get());
        ui::UseLook();
        g_device = device;
    }
    // The V2 scale rule: the picture's height over 1080 lines, never below 1.
    if (sf4e::ui::ApplyTheme((std::max)(1.f, height / 1080), 1.f)) ImGui_ImplDX9_InvalidateDeviceObjects();
    g_art->Pump();
    FeedPad();
}

std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages) {
    // The native room does its own actions; the forced room's handler (RoomHandle) gets none from it.
    if (!NativeActive()) return g_screen.Draw(view, ui::DefaultRoster(), stages);
    DrawNativeRoom(view);
    return {};
}

void Release() {
    sf4e::ui::SetMenuArt(nullptr);
    g_art.reset();
    g_device = nullptr;
}
} }
