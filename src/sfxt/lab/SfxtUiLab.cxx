// The SFxT room's UI lab: RoomScreen (src/sfxt/ui) in a window of its own with
// made-up rooms and no game or network, the way Ember's UiLab shows the shell.
// The lab plays the host's side: what the screen asks for happens at once. The
// native room's states (Ember's xlive loaded) run the sidecar's own model
// (NativeRoom.cxx) on made-up EmberNet members.
//
// F1..F8 the forced room's states, 1..5 the native room's · F9 next size · F12 screenshot (sfxt-uilab-<frame>.png)
// SfxtUiLab.exe [--size WxH] [--state N] [--shot <dir>] [--walk <walk.txt>]
//   --shot writes <dir>\<n>-<state>-<W>x<H>.png for every state and exits (the guides' pictures come from here).
//   --walk plays the forced lobby's Rules rows and every native room action by the keys a player presses (RoomWalk)
//   and writes a PASS or FAIL line per step to <walk.txt>, as Ember's UiLab --walk does. With --shot the walk runs
//   first. Scripted runs use a clipboard of their own, never the desktop's.
// Exit: 0 done, 1 no COM or Direct3D device, 2 a picture not written, 3 a walk step failed.
#include "../NativeRoom.hxx"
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
#include <wincodec.h>
#include <xinput.h>
#include <d3d9.h>
#include <algorithm>
#include <cfloat>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

// PNG through WIC. The lab's target is defined in CMakeLists.txt (with Ember's tests) or tests/ui/ui.cmake (with SFxT's),
// so the two system libraries come in here rather than in either.
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
using namespace sf4e;
using namespace sfxt::ui;
namespace native = sfxt::native;
struct Size { int w, h; };
const Size Sizes[] = {{1280, 720}, {1920, 1080}, {1280, 800}, {1366, 768}, {2560, 1440}, {1024, 768}, {800, 600}};
IDirect3DDevice9* device = nullptr;
D3DPRESENT_PARAMETERS present{};
int resizeW = 0, resizeH = 0;
// A scripted run's clipboard (ImGui's platform hooks point here), so a walk's Copy and Join never touch the desktop's.
std::string clipboard;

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
// Releases a COM pointer when it goes out of scope.
template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};
// `bgrx` (32-bit rows `pitch` apart, the X byte ignored) as a PNG at `path`. The back buffer's alpha is whatever
// ImGui left there, so the picture is written opaque.
bool WritePng(const std::string& path, const void* bgrx, UINT width, UINT height, UINT pitch) {
    const std::wstring file(path.begin(), path.end());
    Com<IWICImagingFactory> factory;
    Com<IWICBitmap> bitmap;
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory.p)))) return false;
    if (FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, pitch, pitch * height,
        static_cast<BYTE*>(const_cast<void*>(bgrx)), &bitmap))) return false;
    if (FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE))) return false;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || FAILED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache))) return false;
    if (FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))) return false;
    // WriteSource converts to the format the PNG encoder settles on (24-bit BGR for this one).
    return SUCCEEDED(frame->SetSize(width, height)) && SUCCEEDED(frame->WriteSource(bitmap.p, nullptr)) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}
// The back buffer as a PNG.
bool SaveShot(const std::string& path) {
    Com<IDirect3DSurface9> target, copy;
    if (FAILED(device->GetRenderTarget(0, &target))) return false;
    D3DSURFACE_DESC desc{}; target->GetDesc(&desc);
    if (FAILED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, nullptr)) ||
        FAILED(device->GetRenderTargetData(target.p, copy.p)))
        return false;
    D3DLOCKED_RECT pixels{};
    if (FAILED(copy->LockRect(&pixels, nullptr, D3DLOCK_READONLY))) return false;
    const bool ok = WritePng(path, pixels.pBits, desc.Width, desc.Height, static_cast<UINT>(pixels.Pitch));
    copy->UnlockRect();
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
// The states the number keys show: the forced room's (EP), then the native room's (UI1).
const char* const States[] = {"host-alone", "lobby", "one-ready", "mismatch", "starting", "picker", "joiner", "browse",
                              "online-home", "online-joining", "online-host-2", "online-guest-3", "online-host-4"};
constexpr int LobbyState = 1, FirstOnline = 8, OnlineHome = FirstOnline;
bool IsOnline(int state) { return state >= FirstOnline; }
const char* const Version = "1-0badf00d";
const std::vector<ListedRoom> Listed = {{"7K3M0X1RT9PZ", "Akira", Version, 1, 2}, {"QW3R7Y9P0ZXC", "Ryu main, Kansai", Version, 1, 2},
                                        {"ABCD1234EFGH", "Old build", "1-12345678", 1, 2}};
RoomView Room(int state) {
    RoomView v;
    v.isHost = state < 6;
    v.stage = "Random";
    v.ticket = "sfxt1:nodeaxdq7v2c5m3kfj8ygt6wzr4hpe9n0bsl2u4x6c8v0a3d5f7g9j1k3m5n7p";
    v.seats[2].locked = v.seats[3].locked = true;
    if (state >= 6) {
        v.ticket.clear(); v.status = "Not in a room"; v.version = Version;
        v.rooms = Listed;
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

// A made-up EmberNet member (I6): seat, generation, name and the bridge's round trip (kRttUnknown while measured).
EmberNetMember Member(int seat, const char* name, int rttMs) {
    EmberNetMember m{};
    m.seat = seat; m.gen = 1; m.up = 1; m.rttMs = rttMs;
    m.ina = static_cast<unsigned>(seat + 1) << 24 | 1u << 16; // 00 00 g s+1 in memory
    m.xuid = 0x0009000000000000ull | static_cast<unsigned>(seat);
    strncpy_s(m.name, name, _TRUNCATE);
    return m;
}
// The native room as the sidecar sees it: this PC seated at `self` among `others`, or not seated with none.
native::Inputs Online(int self, std::vector<EmberNetMember> others) {
    native::Inputs in;
    in.version = Version;
    in.rooms = Listed;
    in.ticket = "7K3M0X1RT9PZ";
    in.netStatus = "connected";
    if (self < 0) { in.netStatus = "joining the room"; return in; }
    in.seated = true;
    in.self = Member(self, "FRaccie", native::kRttUnknown);
    others.push_back(in.self);
    in.members = others;
    return in;
}
// A native state's model and inputs, and what the lab does with the model's effects (each happens at once).
struct OnlineLab {
    native::Room model;
    native::Inputs in;
    // The effects since the walk's last press: "host", "join:<code>", "leave", "list", "public:on|off", "close".
    std::vector<std::string> effects;
    void Show(int state) {
        effects.clear();
        switch (state) {
        case OnlineHome: model = native::Room(); in = Online(-1, {}); in.netStatus = "idle"; break;
        case OnlineHome + 1: model = native::Room(native::Origin::Join, "7K3M0X1RT9PZ"); in = Online(-1, {}); break;
        case OnlineHome + 2: model = native::Room(native::Origin::Host); in = Online(0, {Member(1, "Akira", 38)}); break;
        case OnlineHome + 3:
            model = native::Room(native::Origin::Join, "QW3R7Y9P0ZXC");
            in = Online(2, {Member(0, "Akira", 38), Member(1, "Kansai Ryu", 112)});
            break;
        default:
            model = native::Room(native::Origin::Host);
            in = Online(0, {Member(1, "Akira", 38), Member(2, "Kansai Ryu", 112), Member(3, "Far Away", native::kRttUnknown)});
            model.Apply({NativeAction::Kind::SetPublic, {}, true}, in);
            break;
        }
    }
    void Do(const NativeAction& action) {
        const native::Effect e = model.Apply(action, in);
        switch (e.kind) {
        case native::Effect::Kind::None: return;
        case native::Effect::Kind::Host: effects.push_back("host"); in = Online(0, {Member(1, "Akira", 38)}); return;
        case native::Effect::Kind::Join: effects.push_back("join:" + e.text); in = Online(1, {Member(0, "Akira", 38)}); return;
        case native::Effect::Kind::Leave: effects.push_back("leave"); in = Online(-1, {}); in.netStatus = "idle"; return;
        case native::Effect::Kind::List: effects.push_back("list"); return;
        case native::Effect::Kind::SetPublic: effects.push_back(e.text.empty() ? "public:off" : "public:on"); return;
        case native::Effect::Kind::Close: effects.push_back("close"); return;
        }
    }
};

// What a walk step checks, the frame after its press.
struct Probe {
    const RoomView& room;
    const NativeRoomView& online;
    const std::string& focus;
    const std::string& screen;
    const std::vector<std::string>& effects;
};

// The forced lobby's Rules rows, then every native room action, walked by the keys a player presses at 1280 wide (the
// side panels beside the tables and the buttons). The forced part checks that Left/Right step the word-valued rows
// (Stage, Your delay) and that Select no longer does (the V2 line dropped Select stepping). Each step is one press
// (on the state it names, if any), then a check of where the focus went or what the room or the lab now holds; its
// outcome is one PASS or FAIL line.
class RoomWalk {
public:
    using Say = std::function<void(bool pass, const std::string& step, const std::string& detail)>;
    // This frame's buttons, and the lab state to show first (-1: stay).
    struct Press { unsigned held = 0; int show = -1; };
    Press Frame(const std::function<Probe()>& probe, const Say& say) {
        if (done_) return {};
        // A press is held for one frame and released for RestFrames, so each one is a fresh press, never a repeat.
        if (rest_ > 0) { --rest_; return {}; }
        if (pressed_) {
            pressed_ = false;
            const Step& step = steps_[at_];
            const std::string why = step.check(probe());
            say(why.empty(), step.name, why);
            failed_ |= !why.empty();
            // A missed focus leaves every later press on the wrong row: the rest would only repeat the failure.
            if (!why.empty() || ++at_ == steps_.size()) done_ = true;
            rest_ = RestFrames;
            return {};
        }
        const Step& step = steps_[at_];
        // A state shown first settles before its press.
        if (step.state >= 0 && shown_ != static_cast<int>(at_)) { shown_ = static_cast<int>(at_); rest_ = SettleFrames; return {0, step.state}; }
        pressed_ = true;
        return {step.press};
    }
    bool Done() const { return done_; }
    bool Failed() const { return failed_; }
private:
    static constexpr int RestFrames = 3, SettleFrames = 10;
    using Check = std::function<std::string(const Probe&)>;
    struct Step { std::string name; unsigned press; Check check; int state = -1; };
    static Check FocusIs(const std::string& id) {
        return [id](const Probe& p) { return p.focus == id ? std::string() : "focus on " + p.focus + ", not " + id; };
    }
    static Check StageIs(const std::string& stage) {
        return [stage](const Probe& p) { return p.room.stage == stage ? std::string() : "stage " + p.room.stage + ", not " + stage; };
    }
    static Check DelayIs(int delay) {
        return [delay](const Probe& p) {
            return p.room.delay == delay ? std::string() : "delay " + std::to_string(p.room.delay) + ", not " + std::to_string(delay);
        };
    }
    // The press made the model ask for `effect`, and the room is now in `phase` on `screen`.
    static Check Did(const std::string& effect, NativePhase phase, const std::string& screen = "online") {
        return [=](const Probe& p) {
            if (std::find(p.effects.begin(), p.effects.end(), effect) == p.effects.end())
                return "no " + effect + (p.effects.empty() ? std::string() : ", got " + p.effects.back());
            if (p.online.phase != phase) return "phase " + std::to_string(static_cast<int>(p.online.phase)) + ", not " + std::to_string(static_cast<int>(phase));
            return p.screen == screen ? std::string() : "screen " + p.screen + ", not " + screen;
        };
    }
    static Check PublicIs(bool on) {
        return [on](const Probe& p) {
            if (p.online.isPublic != on) return std::string("the room is not ") + (on ? "public" : "private");
            const std::string want = on ? "public:on" : "public:off";
            return std::find(p.effects.begin(), p.effects.end(), want) != p.effects.end() ? std::string() : "no " + want;
        };
    }
    static Check ClipboardIs(const std::string& text) {
        return [text](const Probe&) { return clipboard == text ? std::string() : "clipboard \"" + clipboard + "\", not " + text; };
    }
    using B = ui::MenuInput;
    using P = NativePhase;
    // The forced route from the host's own seat: across the table to the Rules panel, down to Stage, then Your delay.
    // The stages are the lab's six, Random first; Your delay runs Auto (0) to 5 and stops at both ends.
    // The native route: Public rooms and a listed room's join, Copy code and Leave, Join by code from the clipboard the
    // copy filled, Host with Public on and off, Back, then Continue.
    std::vector<Step> steps_ = {
        {"to-seat-1", B::Right, FocusIs("seat-1"), LobbyState},
        {"to-rounds", B::Right, FocusIs("rounds")},
        {"to-timer", B::Down, FocusIs("timer")},
        {"to-stage", B::Down, FocusIs("stage")},
        {"stage-right", B::Right, StageIs("Stage 01")},
        {"stage-left", B::Left, StageIs("Random")},
        {"stage-left-wraps", B::Left, StageIs("Stage 05")},
        {"stage-right-wraps", B::Right, StageIs("Random")},
        {"stage-select-keeps", B::Select, StageIs("Random")},
        {"stage-select-stays", B::Select, FocusIs("stage")},
        {"to-public", B::Down, FocusIs("public")},
        {"to-delay", B::Down, FocusIs("delay")},
        {"delay-right", B::Right, DelayIs(1)},
        {"delay-right-again", B::Right, DelayIs(2)},
        {"delay-left", B::Left, DelayIs(1)},
        {"delay-left-auto", B::Left, DelayIs(0)},
        {"delay-left-stops", B::Left, DelayIs(0)},
        {"delay-select-keeps", B::Select, DelayIs(0)},
        {"online-home", 0, FocusIs("host"), OnlineHome},
        {"online-to-join", B::Down, FocusIs("join")},
        {"online-to-browse", B::Down, FocusIs("browse")},
        {"online-browse-lists", B::Select, Did("list", P::Home, "browse")},
        {"online-to-room-0", B::Down, FocusIs("room-0")},
        {"online-room-joins", B::Select, Did("join:7K3M0X1RT9PZ", P::InRoom)},
        {"online-room-focus", 0, FocusIs("continue")},
        {"online-to-copy", B::Down, FocusIs("copy")},
        {"online-copy-copies", B::Select, ClipboardIs("7K3M0X1RT9PZ")},
        {"online-to-leave", B::Down, FocusIs("leave")},
        {"online-leave-leaves", B::Select, Did("leave", P::Home)},
        {"online-home-focus", 0, FocusIs("host")},
        {"online-to-join-again", B::Down, FocusIs("join")},
        {"online-join-pastes", B::Select, Did("join:7K3M0X1RT9PZ", P::InRoom)},
        {"online-to-copy-again", B::Down, FocusIs("copy")},
        {"online-to-leave-again", B::Down, FocusIs("leave")},
        {"online-leave-again", B::Select, Did("leave", P::Home)},
        {"online-host-hosts", B::Select, Did("host", P::InRoom)},
        {"online-host-to-copy", B::Down, FocusIs("copy")},
        {"online-host-to-public", B::Down, FocusIs("public")},
        {"online-public-on", B::Right, PublicIs(true)},
        {"online-public-off", B::Left, PublicIs(false)},
        {"online-back-closes", B::Back, Did("close", P::InRoom)},
        {"online-up-to-copy", B::Up, FocusIs("copy")},
        {"online-up-to-continue", B::Up, FocusIs("continue")},
        {"online-continue-closes", B::Select, Did("close", P::InRoom)},
    };
    std::size_t at_ = 0;
    int rest_ = 0, shown_ = -1;
    bool pressed_ = false, done_ = false, failed_ = false;
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) { std::wstring a = wide[i]; args.emplace_back(a.begin(), a.end()); }
    int width = 1280, height = 720, state = LobbyState;
    std::string shotDir, walkFile;
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == "--size") std::sscanf(args[++i].c_str(), "%dx%d", &width, &height);
        else if (args[i] == "--state") state = std::atoi(args[++i].c_str());
        else if (args[i] == "--shot") shotDir = args[++i];
        else if (args[i] == "--walk") walkFile = args[++i];
    }
    const int stateCount = static_cast<int>(std::size(States));
    state = (std::max)(0, (std::min)(state, stateCount - 1));
    const bool shots = !shotDir.empty();
    std::ofstream walkLog;
    if (!walkFile.empty()) walkLog.open(walkFile, std::ios::trunc);
    bool walking = walkLog.is_open();
    // Scripted runs: the walk first, then the pictures from the first state.
    const bool scripted = shots || walking;
    if (walking) state = LobbyState;
    else if (shots) state = 0;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WindowProc, 0, 0, instance, nullptr, LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, L"SfxtUiLab", nullptr};
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"SFxT room UI lab", WS_OVERLAPPEDWINDOW, 40, 40, width, height, nullptr, nullptr, instance, nullptr);
    ResizeWindow(hwnd, width, height);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    present.Windowed = TRUE; present.SwapEffect = D3DSWAPEFFECT_DISCARD; present.BackBufferFormat = D3DFMT_A8R8G8B8;
    present.BackBufferWidth = width; present.BackBufferHeight = height; present.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &present, &device))) return 1;
    // Scripted runs read the render target and feed their own keys, so their window stays hidden.
    if (!scripted) ShowWindow(hwnd, SW_SHOWDEFAULT);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX9_Init(device);
    if (scripted) {
        auto& platform = ImGui::GetPlatformIO();
        platform.Platform_GetClipboardTextFn = [](ImGuiContext*) { return clipboard.c_str(); };
        platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) { clipboard = text ? text : ""; };
    }
    // The repository's art, for the hint bar's prompts.
    ui::SelectionArt art(device, L"", L"" SF4E_LAB_ASSET_ROOT);
    ui::SetMenuArt(&art);
    UseLook();

    RoomScreen screen;
    RoomView view = Room(state);
    OnlineLab online;
    const auto& roster = DefaultRoster();
    // ponytail: stand-in stage names until the game's stage table is read.
    const std::vector<std::string> stages = {"Random", "Stage 01", "Stage 02", "Stage 03", "Stage 04", "Stage 05"};
    const auto show = [&](int next) {
        state = next; view = Room(state); screen = RoomScreen{};
        if (IsOnline(state)) online.Show(state);
        if (state == 5) screen.OpenPicker(0, view.seats[0].pick);
        if (state == 7) screen.OpenBrowse();
    };
    show(state);
    RoomWalk walk;
    // The fonts and prompt art settle for this many frames before a walk presses or a picture is saved.
    constexpr int SettleFrames = 45;
    std::size_t size = 0;
    int frame = 0, shown = 0, exitCode = 0;
    for (MSG msg{}; msg.message != WM_QUIT;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (msg.message == WM_QUIT) break;
        if (resizeW && resizeH) { Reset(resizeW, resizeH); width = resizeW; height = resizeH; resizeW = resizeH = 0; }
        if (ui::ApplyTheme((std::max)(ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd), height / 1080.f), 1.f)) ImGui_ImplDX9_InvalidateDeviceObjects();
        art.Pump();
        ImGui_ImplDX9_NewFrame(); ImGui_ImplWin32_NewFrame();
        if (scripted) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        ImGui::NewFrame();
        // Scripted runs ignore the real pads: a pad on this PC (a test bot's virtual one) once opened the picker in
        // the middle of the pictures.
        unsigned held = scripted ? 0 : PadButtons();
        if (walking && frame > SettleFrames) {
            const NativeRoomView nativeView = online.model.View(online.in);
            const auto probe = [&] {
                const auto& nav = IsOnline(state) ? screen.NativeNavigation() : screen.Navigation();
                return Probe{view, nativeView, nav.Focus(), nav.Screen(), online.effects};
            };
            const RoomWalk::Press press = walk.Frame(probe, [&](bool pass, const std::string& step, const std::string& detail) {
                walkLog << (pass ? "PASS " : "FAIL ") << step << (detail.empty() ? "" : ": " + detail) << std::endl;
            });
            if (press.show >= 0) show(press.show);
            if (press.held) online.effects.clear();
            held = press.held;
        }
        ui::SetMenuInput({held, ImGui::GetTime()});
        ui::SetMenuGlyphs(held ? input::PadXInput : input::PadKeyboard, input::MenuButtons{});
        if (!scripted) for (int k = 0; k < stateCount; ++k) {
            const ImGuiKey key = static_cast<ImGuiKey>(IsOnline(k) ? ImGuiKey_1 + k - FirstOnline : ImGuiKey_F1 + k);
            if (ImGui::IsKeyPressed(key)) show(k);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F9)) { size = (size + 1) % std::size(Sizes); ResizeWindow(hwnd, Sizes[size].w, Sizes[size].h); }
        const bool snap = ImGui::IsKeyPressed(ImGuiKey_F12);

        if (IsOnline(state)) {
            for (const auto& a : screen.DrawNative(online.model.View(online.in))) online.Do(a);
        } else for (const auto& a : screen.Draw(view, roster, stages)) {
            // The host's side: each action happens at once.
            auto* seat = a.seat >= 0 ? &view.seats[a.seat] : nullptr;
            switch (a.kind) {
            case Action::Kind::Stand: *seat = Seat{}; break;
            case Action::Kind::SetPick: seat->pick = a.pick; seat->ready = false; break;
            case Action::Kind::Ready: seat->ready = a.ready; break;
            // As in the game, which plays its own rules (the guides' pictures show what the game does).
            case Action::Kind::SetRules: break;
            case Action::Kind::SetStage: view.stage = a.text; break;
            case Action::Kind::SetDelay: view.delay = a.delay; break;
            case Action::Kind::Start: view.phase = Phase::Starting; view.status = "Starting the match\xE2\x80\xA6"; break;
            case Action::Kind::CopyTicket: ImGui::SetClipboardText(view.ticket.c_str()); view.status = "Ticket copied"; break;
            case Action::Kind::SetPublic: view.isPublic = a.ready; break;
            case Action::Kind::Browse: case Action::Kind::Close: break;
            case Action::Kind::PasteTicket: view = Room(1); view.isHost = false; view.seats[0].local = false; view.seats[0].name = "Akira";
                view.seats[1].local = true; view.seats[1].name = "FRaccie"; view.status = "Joined"; break;
            }
        }
        if (!scripted) {
            ImGui::SetNextWindowPos(ImVec2(8, height - 30.f));
            ImGui::SetNextWindowBgAlpha(.85f);
            ImGui::Begin("Lab", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::TextDisabled("%dx%d  %s  F1-F8, 1-5 state  F9 size  F12 shot", width, height, States[state]);
            ImGui::End();
        }
        ImGui::EndFrame();
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 19, 18), 1.f, 0);
        device->BeginScene(); ImGui::Render(); ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData()); device->EndScene();
        ++frame;
        if (snap) { char name[64]; std::snprintf(name, sizeof(name), "sfxt-uilab-%d.png", frame); SaveShot(name); }
        if (walking && walk.Done()) {
            walking = false;
            if (walk.Failed()) exitCode = 3;
            if (!shots) break;
            show(0); shown = 0;
        }
        // Each state settles, then its picture is saved.
        if (shots && !walking && ++shown == SettleFrames) {
            char name[96]; std::snprintf(name, sizeof(name), "\\%d-%s-%dx%d.png", state + 1, States[state], width, height);
            if (!SaveShot(shotDir + name) && !exitCode) exitCode = 2;
            if (state + 1 == stateCount) break;
            show(state + 1); shown = 0;
        }
        device->Present(nullptr, nullptr, nullptr, nullptr);
    }
    ImGui_ImplDX9_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext();
    device->Release(); d3d->Release();
    DestroyWindow(hwnd);
    CoUninitialize();
    return exitCode;
}
