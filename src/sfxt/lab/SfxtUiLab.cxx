// The SFxT room's UI lab: RoomScreen (src/sfxt/ui) in a window of its own with
// made-up rooms and no game or network, the way Ember's UiLab shows the shell.
// The lab plays the host's side: what the screen asks for happens at once.
//
// F1..F8 room states · F9 next size · F12 screenshot (sfxt-uilab-<frame>.bmp)
// SfxtUiLab.exe [--size WxH] [--state N] [--shot <dir>]
//   --shot writes <dir>\<n>-<state>-<W>x<H>.bmp for every state and exits.
#include "../ui/RoomScreen.hxx"
#include <ui/ControllerNavigation.hxx>
#include <ui/GameMenu.hxx>
#include <ui/SelectionArt.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <windows.h>
#include <shellapi.h>
#include <xinput.h>
#include <d3d9.h>
#include <algorithm>
#include <cfloat>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
using namespace sf4e;
using namespace sfxt::ui;
struct Size { int w, h; };
const Size Sizes[] = {{1280, 720}, {1920, 1080}, {1280, 800}, {1366, 768}, {2560, 1440}, {1024, 768}, {800, 600}};
IDirect3DDevice9* device = nullptr;
D3DPRESENT_PARAMETERS present{};
int resizeW = 0, resizeH = 0;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) return 1;
    if (msg == WM_SIZE && w != SIZE_MINIMIZED) { resizeW = LOWORD(l); resizeH = HIWORD(l); return 0; }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hwnd, msg, w, l);
}
void ResizeWindow(HWND hwnd, int w, int h) {
    RECT r{0, 0, w, h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
}
void Reset(int w, int h) {
    ImGui_ImplDX9_InvalidateDeviceObjects();
    present.BackBufferWidth = w; present.BackBufferHeight = h;
    device->Reset(&present);
    ImGui_ImplDX9_CreateDeviceObjects();
}
// The back buffer as a 32-bit BMP (UiLab's).
bool SaveShot(const std::string& path) {
    IDirect3DSurface9 *target = nullptr, *copy = nullptr;
    if (FAILED(device->GetRenderTarget(0, &target))) return false;
    D3DSURFACE_DESC desc{}; target->GetDesc(&desc);
    bool ok = SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, nullptr)) &&
        SUCCEEDED(device->GetRenderTargetData(target, copy));
    target->Release();
    D3DLOCKED_RECT pixels{};
    if (ok) ok = SUCCEEDED(copy->LockRect(&pixels, nullptr, D3DLOCK_READONLY));
    if (ok) {
        BITMAPFILEHEADER file{}; BITMAPINFOHEADER info{};
        file.bfType = 0x4d42; file.bfOffBits = sizeof(file) + sizeof(info); file.bfSize = file.bfOffBits + desc.Width * desc.Height * 4;
        info.biSize = sizeof(info); info.biWidth = desc.Width; info.biHeight = -static_cast<LONG>(desc.Height); info.biPlanes = 1; info.biBitCount = 32;
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file), sizeof(file)); out.write(reinterpret_cast<const char*>(&info), sizeof(info));
        for (UINT y = 0; y < desc.Height; ++y) out.write(static_cast<const char*>(pixels.pBits) + y * pixels.Pitch, desc.Width * 4);
        copy->UnlockRect();
    }
    if (copy) copy->Release();
    return ok;
}
// The first connected XInput pad's menu buttons (UiLab's).
unsigned PadButtons() {
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i, &state) != ERROR_SUCCESS) continue;
        const auto b = state.Gamepad.wButtons;
        unsigned held = (b & XINPUT_GAMEPAD_DPAD_UP ? 1 : 0) | (b & XINPUT_GAMEPAD_DPAD_DOWN ? 2 : 0) |
            (b & XINPUT_GAMEPAD_DPAD_LEFT ? 4 : 0) | (b & XINPUT_GAMEPAD_DPAD_RIGHT ? 8 : 0);
        std::uint32_t physical = 0;
        if (b & XINPUT_GAMEPAD_A) physical |= input::xinput::A;
        if (b & XINPUT_GAMEPAD_B) physical |= input::xinput::B;
        if (b & XINPUT_GAMEPAD_X) physical |= input::xinput::X;
        if (b & XINPUT_GAMEPAD_Y) physical |= input::xinput::Y;
        return ui::ControllerButtons(held, input::PadXInput, physical, input::MenuButtons{});
    }
    return 0;
}
Fighter Team(const char* code, int costume, int colour) {
    Fighter f; f.chara = code; f.costume = costume; f.colour = colour;
    return f;
}
// The states F1..F8 show.
const char* const States[] = {"host-alone", "lobby", "one-ready", "mismatch", "starting", "picker", "joiner", "browse"};
RoomView Room(int state) {
    RoomView v;
    v.isHost = state < 6;
    v.stage = "Random";
    v.ticket = "sfxt1:nodeaxdq7v2c5m3kfj8ygt6wzr4hpe9n0bsl2u4x6c8v0a3d5f7g9j1k3m5n7p";
    v.seats[2].locked = v.seats[3].locked = true;
    if (state >= 6) {
        v.ticket.clear(); v.status = "Not in a room"; v.version = "1-0badf00d";
        v.rooms = {{"7K3M0X1RT9PZ", "Akira", "1-0badf00d", 1, 2}, {"QW3R7Y9P0ZXC", "Ryu main, Kansai", "1-0badf00d", 1, 2}, {"ABCD1234EFGH", "Old build", "1-12345678", 1, 2}};
        return v;
    }
    auto& host = v.seats[0];
    host.occupied = host.local = true; host.name = "FRaccie";
    host.connection = "Host \xC2\xB7 this PC";
    host.pick.team[0] = Team("RYU", 0, 0); host.pick.team[1] = Team("KEN", 1, 4);
    v.status = "Waiting for a player";
    if (state == 0) return v;
    auto& guest = v.seats[1];
    guest.occupied = true; guest.name = "Akira"; guest.connection = "Direct \xC2\xB7 38 ms";
    guest.pick.team[0] = Team("KAZ", 0, 2); guest.pick.team[1] = Team("YOS", 0, 7);
    v.status = "Waiting for Ready";
    if (state >= 2) host.ready = true;
    if (state == 3) { guest.ready = true; guest.mismatch = "Different game data: const.lua"; v.status = "Akira's game differs from yours"; }
    if (state == 4) { guest.ready = true; v.phase = Phase::Starting; v.status = "Starting the match\xE2\x80\xA6"; }
    if (state == 5) v.status = "Picking a team";
    return v;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) { std::wstring a = wide[i]; args.emplace_back(a.begin(), a.end()); }
    int width = 1280, height = 720, state = 1;
    std::string shotDir;
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == "--size") std::sscanf(args[++i].c_str(), "%dx%d", &width, &height);
        else if (args[i] == "--state") state = std::atoi(args[++i].c_str());
        else if (args[i] == "--shot") shotDir = args[++i];
    }
    const bool shots = !shotDir.empty();
    if (shots) state = 0;
    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WindowProc, 0, 0, instance, nullptr, LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, L"SfxtUiLab", nullptr};
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"SFxT room UI lab", WS_OVERLAPPEDWINDOW, 40, 40, width, height, nullptr, nullptr, instance, nullptr);
    ResizeWindow(hwnd, width, height);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    present.Windowed = TRUE; present.SwapEffect = D3DSWAPEFFECT_DISCARD; present.BackBufferFormat = D3DFMT_A8R8G8B8;
    present.BackBufferWidth = width; present.BackBufferHeight = height; present.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &present, &device))) return 1;
    // Scripted shots read the render target, so their window stays hidden.
    if (!shots) ShowWindow(hwnd, SW_SHOWDEFAULT);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX9_Init(device);
    // The repository's art, for the hint bar's prompts.
    ui::SelectionArt art(device, L"", L"" SF4E_LAB_ASSET_ROOT);
    ui::SetMenuArt(&art);
    ui::v2::SetOn(true);

    RoomScreen screen;
    RoomView view = Room(state);
    const auto& roster = DefaultRoster();
    // ponytail: stand-in stage names until the game's stage table is read.
    const std::vector<std::string> stages = {"Random", "Stage 01", "Stage 02", "Stage 03", "Stage 04", "Stage 05"};
    const auto show = [&](int next) {
        state = next; view = Room(state); screen = RoomScreen{};
        if (state == 5) screen.OpenPicker(0, view.seats[0].pick);
        if (state == 7) screen.OpenBrowse();
    };
    show(state);
    std::size_t size = 0;
    int frame = 0, shown = 0;
    for (MSG msg{}; msg.message != WM_QUIT;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (msg.message == WM_QUIT) break;
        if (resizeW && resizeH) { Reset(resizeW, resizeH); width = resizeW; height = resizeH; resizeW = resizeH = 0; }
        if (ui::ApplyTheme((std::max)(ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd), height / 1080.f), 1.f, true)) ImGui_ImplDX9_InvalidateDeviceObjects();
        art.Pump();
        ImGui_ImplDX9_NewFrame(); ImGui_ImplWin32_NewFrame();
        if (shots) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        ImGui::NewFrame();
        ui::SetMenuInput({PadButtons(), ImGui::GetTime()});
        ui::SetMenuGlyphs(PadButtons() ? input::PadXInput : input::PadKeyboard, input::MenuButtons{});
        for (int k = 0; k < static_cast<int>(std::size(States)); ++k) if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_F1 + k))) show(k);
        if (ImGui::IsKeyPressed(ImGuiKey_F9)) { size = (size + 1) % std::size(Sizes); ResizeWindow(hwnd, Sizes[size].w, Sizes[size].h); }
        const bool snap = ImGui::IsKeyPressed(ImGuiKey_F12);

        // The host's side: each action happens at once.
        for (const auto& a : screen.Draw(view, roster, stages)) {
            auto* seat = a.seat >= 0 ? &view.seats[a.seat] : nullptr;
            switch (a.kind) {
            case Action::Kind::Sit:
                for (auto& s : view.seats) if (s.local) { seat->pick = s.pick; seat->name = s.name; s = Seat{}; }
                seat->occupied = seat->local = true; seat->ready = false;
                if (seat->name.empty()) seat->name = "FRaccie";
                break;
            case Action::Kind::Stand: *seat = Seat{}; break;
            case Action::Kind::SetPick: seat->pick = a.pick; seat->ready = false; break;
            case Action::Kind::Ready: seat->ready = a.ready; break;
            case Action::Kind::SetRules: view.rules = a.rules; break;
            case Action::Kind::SetStage: view.stage = a.text; break;
            case Action::Kind::Start: view.phase = Phase::Starting; view.status = "Starting the match\xE2\x80\xA6"; break;
            case Action::Kind::CopyTicket: ImGui::SetClipboardText(view.ticket.c_str()); view.status = "Ticket copied"; break;
            case Action::Kind::SetPublic: view.isPublic = a.ready; break;
            case Action::Kind::Browse: case Action::Kind::Close: break;
            case Action::Kind::PasteTicket: view = Room(1); view.isHost = false; view.seats[0].local = false; view.seats[0].name = "Akira";
                view.seats[1].local = true; view.seats[1].name = "FRaccie"; view.status = "Joined"; break;
            }
        }
        if (!shots) {
            ImGui::SetNextWindowPos(ImVec2(8, height - 30.f));
            ImGui::SetNextWindowBgAlpha(.85f);
            ImGui::Begin("Lab", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::TextDisabled("%dx%d  %s  F1-F8 state  F9 size  F12 shot", width, height, States[state]);
            ImGui::End();
        }
        ImGui::EndFrame();
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 19, 18), 1.f, 0);
        device->BeginScene(); ImGui::Render(); ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData()); device->EndScene();
        ++frame;
        if (snap) { char name[64]; std::snprintf(name, sizeof(name), "sfxt-uilab-%d.bmp", frame); SaveShot(name); }
        // Each state settles (fonts, prompt art) for 45 frames, then its picture is saved.
        if (shots && ++shown == 45) {
            char name[96]; std::snprintf(name, sizeof(name), "\\%d-%s-%dx%d.bmp", state + 1, States[state], width, height);
            SaveShot(shotDir + name);
            if (state + 1 == static_cast<int>(std::size(States))) break;
            show(state + 1); shown = 0;
        }
        device->Present(nullptr, nullptr, nullptr, nullptr);
    }
    ImGui_ImplDX9_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext();
    device->Release(); d3d->Release();
    DestroyWindow(hwnd);
    return 0;
}
