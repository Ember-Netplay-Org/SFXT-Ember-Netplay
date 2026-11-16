// SFxT Ember's UI lab: SF4 Ember's own Online Play UI (its shell, ApplicationShell, through ember::Online, the SFxT
// glue) in a window of its own, in SFxT's red, over made-up rooms and no game or network, the way Ember's UiLab shows
// its shell. The rooms are real: every machine runs SFxT's room (room::Client) on an in-memory bridge, the lab's
// player on ember::Online as the overlay does, the others on their own; the bridge's facts are made up.
//
// 1..9, 0, F1.. the screens · F9 next size · F12 screenshot (sfxt-uilab-<frame>.png)
// SfxtUiLab.exe [--size WxH] [--state N] [--shot <dir>] [--walk <walk.txt>] [--shell sf4|sfxt]
//   --shot writes <dir>\<n>-<screen>-<W>x<H>.png for every screen and exits (the guides' pictures come from here).
//   --walk plays the controller walk (pad and keyboard: Online play, Join, Public rooms, Create to a room, Ready,
//   Leave, Settings and its tabs, Back past Home) by the presses a player makes, and writes a PASS or FAIL line per
//   step to <walk.txt>, as Ember's UiLab --walk does. With --shot the walk runs first. Scripted runs use a clipboard
//   of their own, never the desktop's, and ignore the real pads and mouse.
//   --shell sfxt draws SFxT's own screens (SFXT-SHELL, src/sfxt/ui/shell) over the same states, for the shot-for-shot
//   comparison; the default is SFXT_SHELL's, else sf4. The walk's steps are the sf4 shell's: --walk runs with it only.
// Exit: 0 done, 1 no COM or Direct3D device, 2 a picture not written, 3 a walk step failed.
#include "../FirstStart.hxx"
#include "../NativeRoom.hxx"
#include "../room/RoomClient.hxx"
#include "../ui/EmberOnline.hxx"
#include "../ui/RoomScreen.hxx"
#include "../ui/shell/SfxtShell.hxx"
#include <ui/ApplicationShell.hxx>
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

// PNG through WIC. The lab's target is defined in CMakeLists.txt (with Ember's tests) or tests/ui/ui.cmake (with SFxT's),
// so the two system libraries come in here rather than in either.
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
using namespace sf4e;
namespace room = sfxt::room;
namespace native = sfxt::native;
namespace ember = sfxt::ember;
using Menu = ui::MenuInput;
struct Size { int w, h; };
const Size Sizes[] = {{1280, 720}, {1920, 1080}, {1280, 800}, {1366, 768}, {2560, 1440}, {1024, 768}, {800, 600}};
IDirect3DDevice9* device = nullptr;
D3DPRESENT_PARAMETERS present{};
int resizeW = 0, resizeH = 0;
// A scripted run's clipboard (ImGui's platform hooks point here), so a walk's Copy and Join never touch the desktop's.
std::string clipboard;

// A scripted run takes no keyboard or mouse from the desktop (the owner may type while it runs): only its own presses.
bool scriptedInput = false;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    const bool desktopInput = (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
        msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_INPUT;
    if (!(scriptedInput && desktopInput) && ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) return 1;
    if (msg == WM_SIZE && w != SIZE_MINIMIZED) { resizeW = LOWORD(l); resizeH = HIWORD(l); return 0; }
    // A size larger than the desktop (1920x1080 on a scaled 1080p screen) is kept, not cut to the screen.
    if (msg == WM_GETMINMAXINFO) { auto* info = reinterpret_cast<MINMAXINFO*>(l); info->ptMaxTrackSize = POINT{16384, 16384}; return 0; }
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
// The first connected XInput pad's menu buttons, as the overlay reads them (RoomOverlay.cxx).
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
        if (b & XINPUT_GAMEPAD_BACK) physical |= input::xinput::View;
        if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) physical |= input::xinput::LB;
        if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) physical |= input::xinput::RB;
        return ui::ControllerButtons(held, input::PadXInput, physical, input::MenuButtons{});
    }
    return 0;
}

const char* const kVersion = "1-0badf00d";
const char* const kCode = "7K3M0X1RT9PZ";
const char* const kNames[] = {"FRaccie", "Akira", "Kazuya", "Chun-Li"};
// Round trips to the lab's player, by seat: two good, one fair.
const int kRtt[] = {0, 38, 61, 132};

EmberNetMember Member(int seat, int rttMs) {
    EmberNetMember m{};
    m.seat = seat; m.gen = 1; m.up = 1; m.rttMs = rttMs;
    strncpy_s(m.name, kNames[seat], _TRUNCATE);
    return m;
}

// The lab's room: the player on ember::Online at seat `self` (the overlay's side), the other machines on their own
// room::Client, all on one in-memory bridge that delivers every line in send order (as I2 promises).
struct Lab {
    ember::Online online;
    std::map<int, room::Client> others;
    int self = -1, seats = 0;
    native::Inputs in;
    // The sidecar's flow facts for SFxT's own board (made up, as the bridge's are): every member on the game's lobby
    // screen unless a state says otherwise.
    sfxt::shell::StageFacts facts;
    std::uint32_t now = 1000;
    // What the shell asked of the sidecar since the walk's last press: "host", "join:<code>", "leave", "list", "close".
    std::vector<std::string> effects;

    Lab() {
        in.version = kVersion;
        auto prefs = online.Preferences();
        prefs.displayName = kNames[0];
        online.SetPreferences(prefs);
    }
    // The bridge's members: seats 0..seats-1, this machine at `self` (none while it is not seated).
    void Members() {
        in.members.clear();
        for (int s = 0; s < seats; ++s) in.members.push_back(Member(s, s == self ? 0 : kRtt[(std::abs(s - self)) % 4]));
        in.seated = self >= 0 && self < seats;
        if (in.seated) in.self = in.members[self];
        in.ticket = kCode;
    }
    std::vector<room::Peer> Peers() const {
        std::vector<room::Peer> peers;
        for (const EmberNetMember& m : in.members) peers.push_back({m.seat, m.gen, m.up != 0, m.rttMs, m.name});
        return peers;
    }
    room::Client* Host() { return self == 0 ? online.Client() : others.count(0) ? &others.at(0) : nullptr; }
    room::Client* At(int seat) { return seat == self ? online.Client() : others.count(seat) ? &others.at(seat) : nullptr; }
    // Every machine's members, then every line until none is left; the host starts a full, ready table (ember::Online
    // does on the player's machine; the lab does on another host's, as its overlay would).
    void Settle() {
        for (int round = 0; round < 8; ++round) {
            now += 16;
            online.Pump(now, in);
            for (auto& [seat, c] : others) c.OnMembers(now, seat, Peers());
            if (self != 0 && others.count(0)) {
                room::Client& host = others.at(0);
                if (const room::State* s = host.Room(); s && s->phase == room::Phase::Lobby && room::StartBlocker(*s) == room::Refusal::None) host.Start(now);
            }
            std::vector<std::pair<int, room::Send>> sends;
            for (const room::Send& s : online.TakeSends()) sends.push_back({self, s});
            for (auto& [seat, c] : others) for (const room::Send& s : c.TakeSends()) sends.push_back({seat, s});
            for (const auto& [from, s] : sends) {
                if (from != self && (s.to < 0 || s.to == self)) online.OnLine(from, s.line);
                for (auto& [to, c] : others) if (to != from && (s.to < 0 || s.to == to)) c.OnLine(from, s.line);
            }
            online.TakeEvents();
            for (auto& [seat, c] : others) c.TakeEvents();
        }
    }
    // A room of `count` members with the player at `seat`: the player hosts (seat 0) or joins by code, the others
    // come in after it, as the bridge seats them.
    void Open(int count, int seat) {
        self = seat; seats = count;
        for (int s = 0; s < count; ++s) facts.inLobby[s] = true;
        native::Inputs home = in;
        auto prefs = online.Preferences();
        prefs.displayName = kNames[seat];
        online.SetPreferences(prefs);
        ui::ShellAction open;
        open.preferences = prefs;
        open.command.kind = seat == 0 ? netplay::CommandKind::HostRoom : netplay::CommandKind::JoinInvite;
        open.command.invitation = kCode;
        online.Carry(open, home);
        // Each a team of its own (ember::Online gives the player's seat one too), so a 2v2 side can start.
        const room::Pick teams[] = {{{"RYU", 0, 0}, {"KEN", 0, 0}}, {{"KAZ", 0, 0}, {"JIN", 0, 0}}, {{"GKI", 0, 0}, {"JRI", 0, 0}}, {{"NIN", 0, 0}, {"KIN", 0, 0}}};
        for (int s = 0; s < count; ++s)
            if (s != seat) others.emplace(s, s == 0 ? room::Client::Host(kNames[0], kVersion) : room::Client::Guest(kNames[s], kVersion));
        Members();
        Settle();
        for (auto& [s, c] : others) c.SetPick(teams[s]);
        Settle();
    }
    // The player's own effects, as the overlay carries them out (each at once).
    void Do(const std::vector<native::Effect>& fx) {
        for (const native::Effect& e : fx) {
            switch (e.kind) {
            case native::Effect::Kind::Host:
                // Hosted from the walk's Create: Akira joins by the code a moment later.
                effects.push_back("host"); self = 0; seats = 2;
                others.emplace(1, room::Client::Guest(kNames[1], kVersion));
                facts.inLobby[0] = facts.inLobby[1] = true;

                Members();
                break;
            case native::Effect::Kind::Join: effects.push_back("join:" + e.text); break;
            case native::Effect::Kind::Leave: effects.push_back("leave"); others.clear(); self = -1; seats = 0; Members(); break;
            case native::Effect::Kind::List:
                effects.push_back("list");
                in.rooms = {{"QW3R7Y9P0ZXC", "Akira", kVersion, 3, 6}, {"5HB2K8M1QZ0A", "Kazuya", kVersion, 1, 6},
                    {"Z9X8C7V6B5N4", "Chun-Li", kVersion, 6, 6}, {"P0O9I8U7Y6T5", "Old build", "1-feedface", 2, 6}};
                break;
            case native::Effect::Kind::SetPublic: effects.push_back("public"); break;
            case native::Effect::Kind::Close: effects.push_back("close"); break;
            case native::Effect::Kind::None: break;
            }
        }
    }
};

// The screens the lab shows, in order (the test names its pictures after them).
const char* const States[] = {"online", "create", "create-public", "join", "public-rooms", "room-2", "room-3-winner-stays",
    "room-4-queue", "room-4-2v2", "room-table-options", "room-3-guest-playing", "settings", "settings-room-layout",
    "online-no-save", "join-last-room", "settings-input-delay", "room-delay-row"};
constexpr int kStates = static_cast<int>(std::size(States));

// One screen's lab, with the shell's first push (the screen it opens on after Online play), if any, and a panel the
// screen then opens (`then`, a few frames later).
std::unique_ptr<Lab> Show(int state, std::string& push, std::string& then) {
    auto lab = std::make_unique<Lab>();
    push.clear();
    then.clear();
    const std::string name = States[state];
    if (name == "create") push = "create";
    else if (name == "create-public") { auto p = lab->online.Preferences(); p.roomPublic = true; lab->online.SetPreferences(p); push = "create"; }
    else if (name == "join") push = "join";
    else if (name == "public-rooms") push = "public-rooms";
    else if (name == "settings") push = "tab-player";
    else if (name == "settings-room-layout") { push = "tab-interface"; then = "tab-interface/room-layout"; }
    else if (name == "online-no-save") {
        // A fresh profile: the game has no save yet, so Create, Join and Public rooms wait for its first start.
        lab->in.blocked = sfxt::firststart::kNoSave;
    } else if (name == "join-last-room") {
        // The last room joined, from the settings file: Join opens with its code in the box.
        lab->online.SetLastRoom("5HB2K8M1QZ0A");
        push = "join";
    } else if (name == "settings-input-delay") {
        // Settings, Matches, Room defaults: the input delay row at a fixed 3 frames, Create's Public on.
        auto p = lab->online.Preferences();
        p.autoInputDelay = false; p.inputDelay = 3; p.roomPublic = true;
        lab->online.SetPreferences(p);
        push = "tab-matches"; then = "tab-matches/defaults";
    } else if (name == "room-delay-row") {
        // The table's options in a room of two: the player's delay row (fixed 2 frames), Akira ready on Auto.
        auto p = lab->online.Preferences();
        p.autoInputDelay = false; p.inputDelay = 2;
        lab->online.SetPreferences(p);
        lab->Open(2, 0);
        lab->At(1)->SetReady(true, 0);
        lab->Settle();
        push = "room-table";
    }
    else if (name == "room-2") {
        // Two: the player hosts, Akira joined and is ready.
        lab->Open(2, 0);
        lab->At(1)->SetReady(true, 0);
        lab->Settle();
    } else if (name == "room-3-winner-stays") {
        // Three, after the first set: Akira beat the player and stays, Kazuya sat down, the player queues.
        lab->Open(3, 0);
        lab->At(0)->SetReady(true, 0); lab->At(1)->SetReady(true, 0);
        lab->Settle();
        if (const room::State* s = lab->Host()->Room(); s && s->match) lab->At(1)->Report(s->match->id, room::Outcome::Side2);
        lab->Settle();
        lab->At(2)->SetReady(true, 0);
        lab->Settle();
        // SFxT's board: the player walks back through the game's result screen (chip: result).
        lab->facts.inLobby[0] = false;
    } else if (name == "room-4-queue") {
        // Four at a 1v1 table: the player and Akira seated, Kazuya and Chun-Li in the line.
        lab->Open(4, 0);
        lab->At(1)->SetReady(true, 2);
        lab->Settle();
    } else if (name == "room-4-2v2" || name == "room-table-options") {
        // Four humans at a 2v2 table: FRaccie and Kazuya against Akira and Chun-Li, one pair ready. The host's Table
        // options: Teams, then the rounds and the set.
        if (name == "room-table-options") push = "room-table";
        lab->Open(4, 0);
        room::Rules pairs = lab->Host()->Room()->rules;
        pairs.mode = room::Mode::Pairs; pairs.firstTo = 2;
        lab->Host()->SetRules(pairs);
        lab->Settle();
        lab->At(1)->SetReady(true, 0); lab->At(3)->SetReady(true, 0);
        lab->Settle();
        // SFxT's board: the game's lobby has asked for the partner pairing (Form Team).
        lab->facts.formTeam = sfxt::shell::FormTeam::Asked;
    } else if (name == "room-3-guest-playing") {
        // A guest's view of a match: Akira (host) against Kazuya on the game's online battle, the player in the line.
        lab->Open(3, 2);
        lab->At(2)->SetRole(room::Role::Watch);
        lab->Settle();
        lab->At(2)->SetRole(room::Role::Play);
        lab->At(0)->SetReady(true, 0); lab->At(1)->SetReady(true, 0);
        lab->Settle();
        // SFxT's board: the fighters are past select, in their battle (chips: fighting, watching).
        lab->facts.inLobby[0] = lab->facts.inLobby[1] = false;
        lab->facts.battleLive = true;
    }
    return lab;
}

// A state's push as SFxT's own screens name it: the table's options, and Settings for any of its tabs or panels (the
// tab itself is chosen with Shell::ShowTab). The state list and its pushes stay the sf4 shell's.
std::string SfxtPush(const std::string& push) {
    if (push == "room-table") return sfxt::shell::kRoomOptions;
    if (push.rfind("tab-", 0) == 0 || push.find('/') != std::string::npos) return sfxt::shell::kSettings;
    return push;
}

// What a walk step checks, the frame after its press settled.
struct Probe {
    const ui::MenuNavigation& nav;
    Lab& lab;
};

// The controller walk: each step is one press (a pad button through the menus' pad input, or a key through ImGui as
// the overlay's window procedure gives it), then a check of where the focus went or what the room now holds; its
// outcome is one PASS or FAIL line. A step may first move the focus (Prefer) when the press it checks is not about
// moving there.
class Walk {
public:
    using Check = std::function<std::string(const Probe&)>;
    struct Step {
        std::string name;
        unsigned pad = 0;
        ImGuiKey key = ImGuiKey_None;
        Check check;
        std::string prefer;
    };
    Walk() {
        const auto screenIs = [](std::string screen) { return Check([screen](const Probe& p) {
            return p.nav.Screen() == screen ? std::string() : "on " + p.nav.Screen() + ", not " + screen; }); };
        const auto focusIs = [](std::string id) { return Check([id](const Probe& p) {
            return p.nav.Focus() == id ? std::string() : "focus on " + p.nav.Focus() + ", not " + id; }); };
        const auto did = [](std::string effect, std::string screen) { return Check([effect, screen](const Probe& p) {
            const auto& e = p.lab.effects;
            if (std::find(e.begin(), e.end(), effect) == e.end()) return "no " + effect + " asked";
            return p.nav.Screen() == screen ? std::string() : "on " + p.nav.Screen() + ", not " + screen; }); };
        steps_ = {
            {"pad-online-opens", 0, ImGuiKey_None, screenIs("online")},
            {"pad-down-join", Menu::Down, ImGuiKey_None, focusIs("join")},
            {"pad-down-public", Menu::Down, ImGuiKey_None, focusIs("public-rooms")},
            {"pad-select-public-lists", Menu::Select, ImGuiKey_None, did("list", "public-rooms")},
            {"pad-back-online", Menu::Back, ImGuiKey_None, screenIs("online")},
            {"key-up-join", 0, ImGuiKey_UpArrow, focusIs("join")},
            {"key-enter-join", 0, ImGuiKey_Enter, screenIs("join")},
            {"key-escape-online", 0, ImGuiKey_Escape, screenIs("online")},
            {"key-up-create", 0, ImGuiKey_UpArrow, focusIs("create")},
            {"pad-select-create", Menu::Select, ImGuiKey_None, screenIs("create")},
            {"pad-create-hosts", Menu::Select, ImGuiKey_None, did("host", "room"), "host"},
            {"pad-ready-readies", Menu::Select, ImGuiKey_None, Check([](const Probe& p) {
                const room::Client* c = p.lab.online.Client();
                const room::State* s = c ? c->Room() : nullptr;
                const room::Member* me = s ? s->Find(c->Self()) : nullptr;
                return me && me->ready ? std::string() : std::string("not ready"); }), "ready"},
            {"pad-leave-asks", Menu::Select, ImGuiKey_None, Check([](const Probe& p) {
                return p.nav.Asking() ? std::string() : "no confirmation on " + p.nav.Focus(); }), "leave"},
            {"pad-leave-yes", Menu::Right, ImGuiKey_None, Check([](const Probe& p) {
                return p.nav.ConfirmSelected() ? std::string() : std::string("the confirmation stayed on No"); })},
            {"pad-leave-leaves", Menu::Select, ImGuiKey_None, did("leave", "online")},
            {"pad-back-home", Menu::Back, ImGuiKey_None, screenIs("home")},
            {"pad-home-is-online-and-settings", 0, ImGuiKey_None, focusIs("online")},
            {"pad-down-settings", Menu::Down, ImGuiKey_None, focusIs("settings")},
            {"pad-select-settings", Menu::Select, ImGuiKey_None, screenIs("tab-player")},
            {"pad-rb-next-tab", Menu::NextTab, ImGuiKey_None, screenIs("tab-matches")},
            {"pad-lb-back-tab", Menu::PrevTab, ImGuiKey_None, screenIs("tab-player")},
            {"pad-down-panel", Menu::Down, ImGuiKey_None, Check([this](const Probe& p) {
                return p.nav.Focus() != settingsFocus_ ? std::string() : "focus stayed on " + p.nav.Focus(); })},
            {"key-escape-home", 0, ImGuiKey_Escape, screenIs("home")},
            {"pad-back-closes", Menu::Back, ImGuiKey_None, Check([](const Probe& p) {
                const auto& e = p.lab.effects;
                return std::find(e.begin(), e.end(), "close") != e.end() ? std::string() : std::string("Ember's UI did not close"); })},
        };
    }
    // This frame's pad buttons; the key's press and release go to ImGui's IO directly.
    unsigned Frame(ui::MenuNavigation& nav, Lab& lab, const std::function<void(bool, const std::string&, const std::string&)>& say) {
        if (done_) return 0;
        const Step& step = steps_[index_];
        if (rest_ == 0) {
            if (step.name == "pad-down-panel") settingsFocus_ = nav.Focus();
            if (!step.prefer.empty()) nav.Prefer(step.prefer);
            lab.effects.clear();
        }
        ++rest_;
        // Held for 3 frames, released for 3, then settled for 10; the step without a press only waits.
        const bool pressing = rest_ <= 3 && (step.pad || step.key != ImGuiKey_None);
        if (step.key != ImGuiKey_None && (rest_ == 1 || rest_ == 4)) ImGui::GetIO().AddKeyEvent(step.key, rest_ == 1);
        if (rest_ < 16) return pressing ? step.pad : 0;
        const std::string why = step.check(Probe{nav, lab});
        say(why.empty(), step.name, why);
        failed_ = failed_ || !why.empty();
        rest_ = 0;
        done_ = ++index_ == steps_.size();
        return 0;
    }
    bool Done() const { return done_; }
    bool Failed() const { return failed_; }
private:
    std::vector<Step> steps_;
    std::size_t index_ = 0;
    int rest_ = 0;
    bool done_ = false, failed_ = false;
    std::string settingsFocus_;
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) { std::wstring a = wide[i]; args.emplace_back(a.begin(), a.end()); }
    int width = 1280, height = 720, state = 0;
    std::string shotDir, walkFile;
    const char* shellEnv = std::getenv("SFXT_SHELL");
    bool sfxtShell = shellEnv && !std::strcmp(shellEnv, "sfxt");
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == "--size") std::sscanf(args[++i].c_str(), "%dx%d", &width, &height);
        else if (args[i] == "--state") state = std::atoi(args[++i].c_str());
        else if (args[i] == "--shot") shotDir = args[++i];
        else if (args[i] == "--walk") walkFile = args[++i];
        else if (args[i] == "--shell") sfxtShell = args[++i] == "sfxt";
    }
    state = (std::max)(0, (std::min)(state, kStates - 1));
    const bool shots = !shotDir.empty();
    std::ofstream walkLog;
    if (!walkFile.empty() && !sfxtShell) walkLog.open(walkFile, std::ios::trunc);
    bool walking = walkLog.is_open();
    const bool scripted = shots || walking;
    if (scripted) state = 0;
    scriptedInput = scripted;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WindowProc, 0, 0, instance, nullptr, LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, L"SfxtUiLab", nullptr};
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"SFxT Ember UI lab", WS_OVERLAPPEDWINDOW, 40, 40, width, height, nullptr, nullptr, instance, nullptr);
    ResizeWindow(hwnd, width, height);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    present.Windowed = TRUE; present.SwapEffect = D3DSWAPEFFECT_DISCARD; present.BackBufferFormat = D3DFMT_A8R8G8B8;
    present.BackBufferWidth = width; present.BackBufferHeight = height; present.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &present, &device))) return 1;
    // Scripted runs read the render target and feed their own presses, so their window stays hidden.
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
    // The repository's art: the menu backdrop and the prompts.
    ui::SelectionArt art(device, L"", L"" SF4E_LAB_ASSET_ROOT);
    ui::SetMenuArt(&art);
    sfxt::ui::UseLook();

    std::unique_ptr<ui::ApplicationShell> shell;
    std::unique_ptr<sfxt::shell::Shell> custom;
    std::unique_ptr<Lab> lab;
    std::string push, then;
    int pushAt = 0;
    const auto show = [&](int next) {
        state = next;
        if (sfxtShell) custom = std::make_unique<sfxt::shell::Shell>();
        else shell = std::make_unique<ui::ApplicationShell>();
        lab = Show(state, push, then);
        pushAt = 3;
    };
    // A state's pushes, onto whichever shell draws.
    const auto pushScreen = [&](const std::string& screen) {
        if (!sfxtShell) return shell->Navigation().Push(screen);
        custom->Navigation().Push(SfxtPush(screen));
        if (screen.rfind("tab-", 0) == 0) custom->ShowTab(screen.substr(0, screen.find('/')));
    };
    show(state);
    Walk walk;
    // The fonts and art settle for this many frames before a walk presses or a picture is saved.
    constexpr int SettleFrames = 45;
    std::size_t size = 0;
    int frame = 0, shown = 0, exitCode = 0;
    for (MSG msg{}; msg.message != WM_QUIT;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (msg.message == WM_QUIT) break;
        if (resizeW && resizeH) { Reset(resizeW, resizeH); width = resizeW; height = resizeH; resizeW = resizeH = 0; }
        // The game's scale rule, as the overlay's: the picture's height over 1080 lines, never below 1.
        if (ui::ApplyTheme((std::max)(1.f, height / 1080.f), 1.f)) ImGui_ImplDX9_InvalidateDeviceObjects();
        art.Pump();
        ImGui_ImplDX9_NewFrame(); ImGui_ImplWin32_NewFrame();
        if (scripted) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        unsigned held = scripted ? 0 : PadButtons();
        if (walking && frame > SettleFrames)
            held = walk.Frame(shell->Navigation(), *lab, [&](bool pass, const std::string& step, const std::string& detail) {
                walkLog << (pass ? "PASS " : "FAIL ") << step << (detail.empty() ? "" : ": " + detail) << std::endl;
            });
        ImGui::NewFrame();
        ui::SetMenuInput({held, ImGui::GetTime()});
        ui::SetMenuGlyphs(held || (!scripted && PadButtons()) ? input::PadXInput : input::PadKeyboard, input::MenuButtons{});
        if (!scripted) for (int k = 0; k < kStates; ++k)
            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_F1 + k))) show(k);
        if (!scripted && ImGui::IsKeyPressed(ImGuiKey_F9)) { size = (size + 1) % std::size(Sizes); ResizeWindow(hwnd, Sizes[size].w, Sizes[size].h); }
        const bool snap = !scripted && ImGui::IsKeyPressed(ImGuiKey_F12);

        // The screen a state opens on, once the shell is on Online play.
        if (pushAt > 0 && --pushAt == 0 && !push.empty()) pushScreen(push);
        if (!then.empty() && pushAt == 0 && shown == 6) pushScreen(then);
        lab->Settle();
        if (sfxtShell) lab->Do(custom->Frame(lab->online, lab->in, lab->facts, true));
        else lab->Do(lab->online.Frame(*shell, lab->in));

        ImGui::EndFrame();
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 19, 18), 1.f, 0);
        device->BeginScene(); ImGui::Render(); ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData()); device->EndScene();
        ++frame; ++shown;
        if (snap) { char name[64]; std::snprintf(name, sizeof(name), "sfxt-uilab-%d.png", frame); SaveShot(name); }
        if (walking && walk.Done()) {
            walking = false;
            if (walk.Failed()) exitCode = 3;
            if (!shots) break;
            show(0); shown = 0;
        }
        // Each screen settles, then its picture is saved.
        if (shots && !walking && shown == SettleFrames) {
            char name[96]; std::snprintf(name, sizeof(name), "\\%d-%s-%dx%d.png", state + 1, States[state], width, height);
            if (!SaveShot(shotDir + name) && !exitCode) exitCode = 2;
            if (state + 1 == kStates) break;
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
