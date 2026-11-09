// The SFxT room's UI lab: RoomScreen (src/sfxt/ui) in a window of its own, with no game or network, the way Ember's
// UiLab shows the shell. The room's states run the room's own model: a host and guests (room::Client) on an in-memory
// bridge that delivers their lines in order, the other members played by the lab, this PC's player by the screen
// (room::Present and room::Carry, as the sidecar will). The native room's states (Ember's xlive loaded) run the
// sidecar's NativeRoom.cxx on made-up EmberNet members.
//
// PgUp/PgDn the state · F9 next size · F12 screenshot (sfxt-uilab-<frame>.png)
// SfxtUiLab.exe [--size WxH] [--state N] [--shot <dir>] [--walk <walk.txt>]
//   --shot writes <dir>\<n>-<state>-<W>x<H>.png for every state and exits (the guides' pictures come from here).
//   --walk plays the room by the keys a player presses (RoomWalk): Ready, the team picker, Start, a result and its
//   rotation, every host rule, Watch only, the delay, Copy and Leave, Join by code and from the public list, then
//   every native room action; it writes a PASS or FAIL line per step to <walk.txt>, as Ember's UiLab --walk does. With
//   --shot the walk runs first. Scripted runs use a clipboard of their own, never the desktop's.
// Exit: 0 done, 1 no COM or Direct3D device, 2 a picture not written, 3 a walk step failed.
#include "../NativeRoom.hxx"
#include "../room/RoomPresenter.hxx"
#include "../room/RoomProtocol.hxx"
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
#include <map>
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
namespace room = sfxt::room;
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

// The states PgUp and PgDn show: the room's (on its model), the legacy forced room's, then the native room's (UI1).
const char* const States[] = {"home", "home-closed", "joining", "host-alone", "lobby", "lobby-line", "ready", "playing",
                              "watching", "result", "pairs-lobby", "pairs-playing", "picker", "picker-pairs", "rules", "browse",
                              "legacy-forced", "online-home", "online-joining", "online-host-2", "online-guest-3", "online-host-4"};
enum State { Home, HomeClosed, Joining, HostAlone, Lobby, LobbyLine, Ready, Playing, Watching, Result, PairsLobby,
             PairsPlaying, Picker, PickerPairs, RulesState, Browse, Legacy, FirstOnline };
constexpr int OnlineHome = FirstOnline;
bool IsOnline(int state) { return state >= FirstOnline; }
const char* const Version = "1-0badf00d";
const char* const Code = "7K3M0X1RT9PZ";
const char* const Data = "patch=sfxt-1;gameplay=0011;content=2233";
const std::vector<ListedRoom> Listed = {{Code, "Akira", Version, 1, 6}, {"QW3R7Y9P0ZXC", "Ryu main, Kansai", Version, 3, 6},
                                        {"ABCD1234EFGH", "Old build", "1-12345678", 1, 6}};

// The room on its model: the machines at their bridge seats, this PC's among them, and the lines between them.
struct TableLab {
    struct Seat { int gen = 0; bool up = false; int rttMs = room::kRttUnknown; std::string name; };
    std::map<int, room::Client> machines;
    std::map<int, Seat> seats;
    int local = -1;
    room::Around around;
    // The effects since the walk's last press: "host", "join:<code>", "leave", "list", "public:on|off", "close".
    std::vector<std::string> effects;
    std::vector<room::Event> events; // this PC's
    std::uint32_t random = 0;
    std::uint32_t nowMs = 0; // the lab's states are pictures: no time passes, so a joining guest never waits too long

    room::Client* Local() { const auto at = machines.find(local); return at == machines.end() ? nullptr : &at->second; }
    TableView View() { return room::Present(Local(), around); }
    void Clear() {
        machines.clear(); seats.clear(); local = -1; events.clear();
        around = {};
        around.version = Version; around.name = "FRaccie"; around.rooms = Listed; around.netStatus = "connected";
    }
    // A member at `seat`: a machine of the lab's (`client`), or only a bridge seat (a member of another version).
    void Sit(int seat, const char* name, int rttMs, room::Client client) {
        seats[seat] = {seats.count(seat) ? seats[seat].gen + 1 : 1, true, rttMs, name};
        machines.emplace(seat, std::move(client));
    }
    void Ghost(int seat, const char* name, int rttMs) { seats[seat] = {1, true, rttMs, name}; }
    void Host(const char* name, int rttMs = room::kRttUnknown) { Sit(0, name, rttMs, room::Client::Host(name, Data)); }
    void Guest(int seat, const char* name, int rttMs, const char* data = Data) { Sit(seat, name, rttMs, room::Client::Guest(name, data)); }
    // Every machine sees the members as this PC does (its own round trip unknown), then the lines until none is left.
    void Run() {
        for (auto& [seat, client] : machines) {
            std::vector<room::Peer> peers;
            for (const auto& [at, s] : seats) peers.push_back({at, s.gen, s.up, at == seat ? room::kRttUnknown : s.rttMs, s.name});
            client.OnMembers(nowMs, seat, peers);
        }
        for (bool moved = true; moved;) {
            moved = false;
            for (auto& [seat, client] : machines)
                for (const room::Send& send : client.TakeSends()) {
                    moved = true;
                    for (auto& [to, other] : machines)
                        if (to != seat && (send.to < 0 || send.to == to)) other.OnLine(seat, send.line);
                }
        }
        for (auto& [seat, client] : machines) {
            auto taken = client.TakeEvents();
            if (seat == local) events.insert(events.end(), taken.begin(), taken.end());
        }
    }
    room::Client& At(int seat) { return machines.at(seat); }
    void ReadyAt(int seat, bool ready = true) { At(seat).SetReady(ready, 0); Run(); }
    void PickAt(int seat, const char* point, const char* partner, int colour = 0) { At(seat).SetPick({{point, 0, colour}, {partner, 0, 0}}); Run(); }

    // This PC hosts; Akira joined (and is ready, in `lobby`).
    void HostRoom(bool withGuest, bool guestReady) {
        Clear();
        local = 0;
        around.code = Code;
        Host("FRaccie");
        if (withGuest) Guest(1, "Akira", 38);
        Run();
        if (withGuest) PickAt(1, "GKI", "JRI", 3);
        if (guestReady) ReadyAt(1);
    }
    // The busy room: Akira ready at P2, Kansai Ryu in line, Far Away watching (its ping still measured), Modded on other
    // game data, and Future on another Ember version (the host refused it).
    void BusyRoom() {
        HostRoom(true, true);
        Guest(2, "Kansai Ryu", 112);
        Guest(3, "Far Away", room::kRttUnknown);
        Guest(4, "Modded", 64, "patch=other");
        Ghost(5, "Future", 201);
        Run();
        At(3).SetRole(room::Role::Watch);
        At(0).OnLine(5, "room 2 hello abc Future");
        Run();
    }
    // This PC joined Akira's room: P2 by `seat` order, or in line when the room had more.
    void JoinRoom(int seat) {
        Clear();
        around.code = Code;
        Host("Akira", 38);
        if (seat > 1) Guest(1, "Ryu main", 52);
        Sit(seat, "FRaccie", room::kRttUnknown, room::Client::Guest("FRaccie", Data));
        local = seat;
        Run();
        PickAt(0, "GKI", "JRI");
        if (seat > 1) PickAt(1, "CMY", "CNL", 2);
    }
    // Four players at a 2v2 table, Far Away also in line.
    void PairsRoom(bool start) {
        HostRoom(true, false);
        Guest(2, "Kansai Ryu", 112);
        Guest(3, "Nina main", 71);
        Run();
        room::Rules rules;
        rules.mode = room::Mode::Pairs;
        rules.stage = "ELV";
        At(0).SetRules(rules);
        Run();
        PickAt(2, "CMY", "GUY", 1);
        PickAt(3, "NIN", "KIN");
        if (start) for (int seat = 0; seat < 4; ++seat) ReadyAt(seat);
        else ReadyAt(2);
        Guest(4, "Far Away", 140);
        Run();
        if (start) { At(0).Start(1); Run(); }
    }
    // A fighter other than this PC says how the running match ended.
    void Finish(room::Outcome outcome) {
        const room::State* s = At(0).Room();
        if (!s || !s->match) return;
        for (const auto& slot : s->match->slots)
            if (slot.member != local && machines.count(slot.member)) { At(slot.member).Report(s->match->id, outcome); break; }
        Run();
    }
    // What the screen asked for, carried out as the sidecar will: the room's own asks through room::Carry, the
    // bridge's effects at once (Host opens a room alone, Join one of Akira's, Leave goes home).
    void Do(const TableAction& action) {
        const room::Effect e = room::Carry(Local(), action, around, ++random);
        switch (e.kind) {
        case room::Effect::Kind::None: break;
        case room::Effect::Kind::Host: effects.push_back("host"); HostRoom(false, false); break;
        case room::Effect::Kind::Join: effects.push_back("join:" + e.text); JoinRoom(1); break;
        case room::Effect::Kind::Leave: effects.push_back("leave"); Clear(); break;
        case room::Effect::Kind::List: effects.push_back("list"); break;
        case room::Effect::Kind::Publish: effects.push_back(e.text.empty() ? "public:off" : "public:on"); break;
        case room::Effect::Kind::Close: effects.push_back("close"); break;
        }
        Run();
    }
    void Show(int state) {
        effects.clear();
        switch (state) {
        case HomeClosed: Clear(); around.closed = "the host runs room version 2, this game 1: update both to the same Ember"; break;
        case Joining: Clear(); Sit(1, "FRaccie", room::kRttUnknown, room::Client::Guest("FRaccie", Data)); local = 1;
            around.netStatus = "connecting to the host"; break;
        case HostAlone: HostRoom(false, false); break;
        case Lobby: case Picker: case RulesState: HostRoom(true, true); break;
        case LobbyLine: BusyRoom(); break;
        case Ready: BusyRoom(); ReadyAt(0); break;
        case Playing: BusyRoom(); ReadyAt(0); At(0).Start(3); Run(); break;
        case Watching: JoinRoom(2); ReadyAt(0); ReadyAt(1); At(0).Start(5); Run(); break;
        case Result: BusyRoom(); ReadyAt(0); At(0).Start(3); Run(); Finish(room::Outcome::Side2); break;
        case PairsLobby: case PickerPairs: PairsRoom(false); break;
        case PairsPlaying: PairsRoom(true); break;
        default: Clear(); break;
        }
        events.clear();
    }
};

// The legacy forced room's view (Room.cxx's RoomViewNow): the host and Akira at the front of its line.
RoomView LegacyRoom() {
    RoomView v;
    v.isHost = true;
    v.stage = "UWZ/0";
    v.ticket = Code;
    v.status = "You play Akira next. Pick your team, then Ready.";
    v.version = Version;
    auto& host = v.seats[0];
    host.occupied = host.local = true; host.name = "FRaccie"; host.place = 0; host.connection = "Plays next";
    host.pick.team[0].chara = "RYU"; host.pick.team[1].chara = "KEN";
    auto& guest = v.seats[1];
    guest.occupied = guest.ready = true; guest.name = "Akira"; guest.place = 1; guest.connection = "Plays next";
    guest.pick.team[0].chara = "KAZ"; guest.pick.team[1].chara = "YOS";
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
    in.ticket = Code;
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
        case OnlineHome + 1: model = native::Room(native::Origin::Join, Code); in = Online(-1, {}); break;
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
    const TableView& table;
    const TableLab& lab;
    const NativeRoomView& online;
    const std::string& focus;
    const std::string& screen;
    const std::vector<std::string>& effects;
};

// The room, then every native room action, walked by the keys a player presses at 1280 wide (the side panels beside
// the table and the buttons; the room's buttons five across). Each step is one press (on the state it names, if any)
// or one thing the lab's other members do, then a check of where the focus went or what the room now holds; its
// outcome is one PASS or FAIL line.
class RoomWalk {
public:
    using Say = std::function<void(bool pass, const std::string& step, const std::string& detail)>;
    // This frame's buttons, the lab state to show first (-1: stay), and what the lab's members do (or nothing).
    struct Press { unsigned held = 0; int show = -1; std::function<void(TableLab&)> act; };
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
        return {step.press, -1, step.act};
    }
    bool Done() const { return done_; }
    bool Failed() const { return failed_; }
private:
    static constexpr int RestFrames = 3, SettleFrames = 10;
    using Check = std::function<std::string(const Probe&)>;
    struct Step { std::string name; unsigned press; Check check; int state = -1; std::function<void(TableLab&)> act; };
    static std::string Is(bool ok, const std::string& why) { return ok ? std::string() : why; }
    static Check FocusIs(const std::string& id) {
        return [id](const Probe& p) { return Is(p.focus == id, "focus on " + p.focus + ", not " + id); };
    }
    static Check FocusStarts(const std::string& prefix) {
        return [prefix](const Probe& p) { return Is(p.focus.compare(0, prefix.size(), prefix) == 0, "focus on " + p.focus + ", not " + prefix + "*"); };
    }
    static Check ScreenIs(const std::string& screen) {
        return [screen](const Probe& p) { return Is(p.screen == screen, "screen " + p.screen + ", not " + screen); };
    }
    // A check on the room screen's view.
    static Check Table(std::function<bool(const TableView&)> ok, const std::string& want) {
        return [=](const Probe& p) { return Is(ok(p.table), "the room is not " + want + " (" + p.table.status + ")"); };
    }
    static Check RulesAre(std::function<bool(const room::Rules&)> ok, const std::string& want) {
        return [=](const Probe& p) { return Is(ok(p.table.rules), "the rules are not " + want); };
    }
    static Check Effect(const std::string& effect, TableStage stage) {
        return [=](const Probe& p) {
            if (std::find(p.effects.begin(), p.effects.end(), effect) == p.effects.end())
                return "no " + effect + (p.effects.empty() ? std::string() : ", got " + p.effects.back());
            return Is(p.table.stage == stage, "stage " + std::to_string(static_cast<int>(p.table.stage)));
        };
    }
    static Check ClipboardIs(const std::string& text) {
        return [text](const Probe&) { return Is(clipboard == text, "clipboard \"" + clipboard + "\", not " + text); };
    }
    // The native room's press made its model ask for `effect`, and it is now in `phase` on `screen`.
    static Check Did(const std::string& effect, NativePhase phase, const std::string& screen = "online") {
        return [=](const Probe& p) {
            if (std::find(p.effects.begin(), p.effects.end(), effect) == p.effects.end())
                return "no " + effect + (p.effects.empty() ? std::string() : ", got " + p.effects.back());
            if (p.online.phase != phase) return "phase " + std::to_string(static_cast<int>(p.online.phase)) + ", not " + std::to_string(static_cast<int>(phase));
            return Is(p.screen == screen, "screen " + p.screen + ", not " + screen);
        };
    }
    static Check PublicIs(bool on) {
        return [on](const Probe& p) {
            if (p.online.isPublic != on) return std::string("the room is not ") + (on ? "public" : "private");
            const std::string want = on ? "public:on" : "public:off";
            return Is(std::find(p.effects.begin(), p.effects.end(), want) != p.effects.end(), "no " + want);
        };
    }
    using B = ui::MenuInput;
    using P = NativePhase;
    using T = TableStage;
    // The host's room with Akira ready: Ready, the team (point, partner, Done), Ready again, Start; Akira wins and the
    // room rotates; every rule; Watch only; Your delay; Copy code and Leave. Then home: Join by code from the clipboard
    // the copy filled, Leave; Public rooms and a listed room's join; Back. The buttons: Ready, Team, Watch only, Start,
    // Rules on the first line, Copy and Leave under them (a guest's five on one line).
    std::vector<Step> steps_ = {
        {"table-focus", 0, FocusIs("ready"), Lobby},
        {"table-ready", B::Select, Table([](const TableView& t) { return t.ready && t.canStart; }, "ready to start")},
        {"table-to-team", B::Right, FocusIs("team")},
        {"team-opens", B::Select, ScreenIs("team")},
        {"picker-to-roster", B::Down, FocusIs("chara-0")},
        {"picker-point", B::Select, FocusIs("slot-1")},
        {"picker-to-partner", B::Down, FocusStarts("chara-")},
        {"picker-partner", B::Select, FocusIs("done")},
        {"picker-done", B::Select, Table([](const TableView& t) { return t.pick.point.chara == "RYU" && t.pick.partner.chara != "KEN" && !t.ready; }, "a new team, not ready")},
        {"picker-closed", 0, ScreenIs("room")},
        {"table-to-ready", B::Left, FocusIs("ready")},
        {"table-ready-again", B::Select, Table([](const TableView& t) { return t.canStart; }, "ready to start")},
        {"to-team", B::Right, FocusIs("team")},
        {"to-role", B::Right, FocusIs("role")},
        {"to-start", B::Right, FocusIs("start")},
        {"start-starts", B::Select, Table([](const TableView& t) { return t.stage == T::Playing && t.status == "Your match is on."; }, "playing")},
        {"start-event", 0, [](const Probe& p) { return Is(p.lab.events.size() == 1 && p.lab.events[0].kind == room::Event::Kind::Start, "no start event"); }},
        {"match-over", 0, Table([](const TableView& t) { return t.stage == T::Lobby && t.result == "Match 1: Akira won" && t.seats[0].member == 0; }, "back in the lobby"),
            -1, [](TableLab& lab) { lab.Finish(room::Outcome::Side2); }},
        {"after-focus", 0, FocusIs("ready")},
        {"to-team-2", B::Right, FocusIs("team")},
        {"to-role-2", B::Right, FocusIs("role")},
        {"to-start-2", B::Right, FocusIs("start")},
        {"to-rules", B::Right, FocusIs("rules")},
        {"rules-opens", B::Select, ScreenIs("rules")},
        {"mode-2v2", B::Right, Table([](const TableView& t) { return t.rules.mode == room::Mode::Pairs && t.seats[3].open; }, "2v2 with P3 and P4 open")},
        {"to-rounds", B::Down, FocusIs("rounds")},
        {"rounds-5", B::Right, RulesAre([](const room::Rules& r) { return r.rounds == 5; }, "5 rounds")},
        {"rounds-stop", B::Right, RulesAre([](const room::Rules& r) { return r.rounds == 5; }, "still 5 rounds")},
        {"to-timer", B::Down, FocusIs("timer")},
        {"timer-none", B::Right, RulesAre([](const room::Rules& r) { return r.timer == 0; }, "no time limit")},
        {"to-stage", B::Down, FocusIs("stage")},
        {"stage-first", B::Right, RulesAre([](const room::Rules& r) { return r.stage == "UWZ"; }, "on UWZ")},
        {"stage-random", B::Left, RulesAre([](const room::Rules& r) { return r.stage.empty(); }, "on a random stage")},
        {"stage-wraps", B::Left, RulesAre([](const room::Rules& r) { return r.stage == "PDB"; }, "on PDB")},
        {"stage-select-keeps", B::Select, RulesAre([](const room::Rules& r) { return r.stage == "PDB"; }, "still on PDB")},
        {"to-delay", B::Down, FocusIs("delay")},
        {"delay-shared", B::Right, RulesAre([](const room::Rules& r) { return r.delay == room::DelayPolicy::Shared; }, "a shared delay")},
        {"to-rotation", B::Down, FocusIs("rotation")},
        {"rotation-loser", B::Right, RulesAre([](const room::Rules& r) { return r.rotation == room::Rotation::LoserStays; }, "loser stays")},
        {"to-firstto", B::Down, FocusIs("firstto")},
        {"firstto-2", B::Right, RulesAre([](const room::Rules& r) { return r.firstTo == 2; }, "first to 2")},
        {"to-public", B::Down, FocusIs("public")},
        {"public-on", B::Right, Table([](const TableView& t) { return t.isPublic; }, "public")},
        {"public-effect", 0, Effect("public:on", T::Lobby)},
        {"to-done", B::Down, FocusIs("done")},
        {"rules-done", B::Select, ScreenIs("room")},
        {"rules-to-start", B::Left, FocusIs("start")},
        {"to-role-3", B::Left, FocusIs("role")},
        {"role-watch", B::Select, Table([](const TableView& t) { return t.role == room::Role::Watch && t.seat < 0; }, "watching")},
        {"role-back", B::Select, Table([](const TableView& t) { return t.role == room::Role::Play && t.seat >= 0; }, "seated again")},
        {"to-start-3", B::Right, FocusIs("start")},
        {"to-rules-3", B::Right, FocusIs("rules")},
        {"table-to-delay", B::Right, FocusIs("delay")},
        {"delay-right", B::Right, Table([](const TableView& t) { return t.delay == 1; }, "at 1 frame")},
        {"delay-left", B::Left, Table([](const TableView& t) { return t.delay == 0; }, "at Auto")},
        {"delay-left-stops", B::Left, Table([](const TableView& t) { return t.delay == 0; }, "still at Auto")},
        {"delay-up", B::Up, FocusIs("rules")},
        {"rules-down-to-leave", B::Down, FocusIs("leave")},
        {"leave-to-copy", B::Left, FocusIs("copy")},
        {"copy-copies", B::Select, ClipboardIs(Code)},
        {"to-leave", B::Right, FocusIs("leave")},
        {"leave-leaves", B::Select, Effect("leave", T::Home)},
        {"home-focus", 0, FocusIs("host")},
        {"to-join", B::Down, FocusIs("join")},
        {"join-pastes", B::Select, Effect(std::string("join:") + Code, T::Lobby)},
        {"guest-is-p2", 0, Table([](const TableView& t) { return !t.isHost && t.seat == 1 && t.members.size() == 2; }, "a guest at P2")},
        {"guest-ready", B::Select, Table([](const TableView& t) { return t.ready; }, "ready")},
        {"guest-to-team", B::Right, FocusIs("team")},
        {"guest-to-role", B::Right, FocusIs("role")},
        {"guest-to-copy", B::Right, FocusIs("copy")},
        {"guest-to-leave", B::Right, FocusIs("leave")},
        {"guest-leaves", B::Select, Effect("leave", T::Home)},
        {"home-to-join", B::Down, FocusIs("join")},
        {"home-to-browse", B::Down, FocusIs("browse")},
        {"browse-lists", B::Select, [](const Probe& p) { return Is(p.screen == "browse" && !p.effects.empty() && p.effects.back() == "list", "no list on browse"); }},
        {"to-room-0", B::Down, FocusIs("room-0")},
        {"room-joins", B::Select, Effect(std::string("join:") + Code, T::Lobby)},
        {"room-back-closes", B::Back, Effect("close", T::Lobby)},
        {"online-home", 0, FocusIs("host"), OnlineHome},
        {"online-to-join", B::Down, FocusIs("join")},
        {"online-to-browse", B::Down, FocusIs("browse")},
        {"online-browse-lists", B::Select, Did("list", P::Home, "browse")},
        {"online-to-room-0", B::Down, FocusIs("room-0")},
        {"online-room-joins", B::Select, Did(std::string("join:") + Code, P::InRoom)},
        {"online-room-focus", 0, FocusIs("continue")},
        {"online-to-copy", B::Down, FocusIs("copy")},
        {"online-copy-copies", B::Select, ClipboardIs(Code)},
        {"online-to-leave", B::Down, FocusIs("leave")},
        {"online-leave-leaves", B::Select, Did("leave", P::Home)},
        {"online-home-focus", 0, FocusIs("host")},
        {"online-to-join-again", B::Down, FocusIs("join")},
        {"online-join-pastes", B::Select, Did(std::string("join:") + Code, P::InRoom)},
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
    int width = 1280, height = 720, state = Lobby;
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
    if (walking) state = Lobby;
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
    TableLab table;
    RoomView legacy = LegacyRoom();
    OnlineLab online;
    const auto& roster = DefaultRoster();
    const auto show = [&](int next) {
        state = next; screen = RoomScreen{};
        legacy = LegacyRoom();
        if (IsOnline(state)) online.Show(state);
        else table.Show(state);
        // The screens a button opens, on the room's own view.
        if (state == Picker || state == PickerPairs) screen.OpenPicker(table.View().pick);
        if (state == RulesState) screen.OpenRules();
        if (state == Browse) screen.OpenBrowse();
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
            const TableView tableView = table.View();
            const auto probe = [&] {
                const auto& nav = IsOnline(state) ? screen.NativeNavigation() : screen.Navigation();
                return Probe{tableView, table, nativeView, nav.Focus(), nav.Screen(), IsOnline(state) ? online.effects : table.effects};
            };
            const RoomWalk::Press press = walk.Frame(probe, [&](bool pass, const std::string& step, const std::string& detail) {
                walkLog << (pass ? "PASS " : "FAIL ") << step << (detail.empty() ? "" : ": " + detail) << std::endl;
            });
            if (press.show >= 0) show(press.show);
            if (press.held || press.act) { online.effects.clear(); table.effects.clear(); table.events.clear(); }
            if (press.act) press.act(table);
            held = press.held;
        }
        ui::SetMenuInput({held, ImGui::GetTime()});
        ui::SetMenuGlyphs(held ? input::PadXInput : input::PadKeyboard, input::MenuButtons{});
        if (!scripted && ImGui::IsKeyPressed(ImGuiKey_PageDown)) show((state + 1) % stateCount);
        if (!scripted && ImGui::IsKeyPressed(ImGuiKey_PageUp)) show((state + stateCount - 1) % stateCount);
        if (ImGui::IsKeyPressed(ImGuiKey_F9)) { size = (size + 1) % std::size(Sizes); ResizeWindow(hwnd, Sizes[size].w, Sizes[size].h); }
        const bool snap = ImGui::IsKeyPressed(ImGuiKey_F12);

        if (IsOnline(state)) {
            for (const auto& a : screen.DrawNative(online.model.View(online.in))) online.Do(a);
        } else if (state == Legacy) {
            // The legacy room through the same screen: what it asks for happens to its view at once.
            for (const auto& a : screen.Draw(legacy, roster)) {
                if (a.kind == Action::Kind::Ready) legacy.seats[0].ready = a.ready;
                if (a.kind == Action::Kind::SetStage) legacy.stage = a.text + "/0";
                if (a.kind == Action::Kind::SetDelay) legacy.delay = a.delay;
            }
        } else {
            for (const auto& a : screen.Draw(table.View(), roster)) table.Do(a);
        }
        if (!scripted) {
            ImGui::SetNextWindowPos(ImVec2(8, height - 30.f));
            ImGui::SetNextWindowBgAlpha(.85f);
            ImGui::Begin("Lab", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::TextDisabled("%dx%d  %s  PgUp/PgDn state  F9 size  F12 shot", width, height, States[state]);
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
