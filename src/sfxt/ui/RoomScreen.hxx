#pragma once
// The SFxT room (PIVOT_SF4_STYLE "ROOM"): the table's seats P1..P4, the line and the watchers, each player's picks
// and Ready, the host's rules, the members with their pings and the public list, drawn with Ember's V2 kit in SFxT's
// red and its controller navigation. Plain data in (TableView, RoomView.hxx), actions out; nothing here reads the
// network or the game.
// Until the START package wires the room's model into the sidecar, two older views still come here: the legacy
// forced room's RoomView (drawn through the same screen by an adapter) and the native room's (DrawNative).
#include "RoomView.hxx"
#include <ui/MenuNavigation.hxx>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sfxt { namespace ui {
constexpr std::uint16_t NoGem = 0xFFFF;
// One fighter of a team: the game's character code ("RYU"), costume, colour and gem ids.
struct Fighter {
    std::string chara;
    int costume = 0, colour = 0;
    std::uint16_t gems[5] = {NoGem, NoGem, NoGem, NoGem, NoGem};
};
// A seat's team: point, then partner.
struct Pick { Fighter team[2]; };
struct Seat {
    bool occupied = false, local = false, ready = false;
    // P3 and P4 stay locked until 2v2.
    bool locked = false;
    std::string name, connection;
    // Why this player's game differs from the host's ("Different game data: const.lua"); empty when compatible.
    std::string mismatch;
    Pick pick;
    // Its place in the room's line: 0 and 1 play (P1, P2), -1 not in it.
    int place = -1;
};
// Timer 0 is no time limit.
struct Rules { int rounds = 3, timer = 99; };
enum class Phase { Lobby, Starting, InMatch };
// The legacy forced room (Room.cxx) as the sidecar's debug panel reads it; RoomScreen draws it as a TableView.
struct RoomView {
    Seat seats[4];
    bool isHost = false;
    Rules rules;
    std::string stage;
    // The room's code (or ticket). Empty on a joiner that has not joined yet: it pastes one.
    std::string ticket, status;
    Phase phase = Phase::Lobby;
    // The host lists its room publicly.
    bool isPublic = false;
    // This player's input delay in frames, 0 = Auto (from the ping).
    int delay = 0;
    // The public rooms, while a fetch runs, and this game's version to compare theirs with.
    std::vector<ListedRoom> rooms;
    bool listing = false;
    std::string version;
};
// The native room (BUILD_PLAN UI1): with Ember's xlive.dll the game's own online flow plays the lobby and the match,
// so this screen only puts the player in an Ember room first (D10, D15) and shows who else is in it.
enum class NativePhase { Home, Joining, InRoom };
struct NativeMember {
    int seat = -1;
    std::string name;
    bool self = false, host = false, up = true;
    // -1 while the bridge has no measure.
    int rttMs = -1;
    PingBand ping = PingBand::None;
};
struct NativeRoomView {
    NativePhase phase = NativePhase::Home;
    bool isHost = false, isPublic = false;
    // The room came from SFXT_ROOM=hub: the hub runs outside the game, so this instance can neither leave nor list it.
    bool hub = false;
    // Hosting and joining are allowed (expiry), and Leave is this instance's to do (it spawned the bridge).
    bool canOpen = true, canLeave = false;
    // The room's code (or long ticket) to share; empty in a hub or before the host's bridge printed one.
    std::string code, status;
    // A host's long ticket: why it is not a short code (the code service refused or did not answer), else "".
    std::string codeNote;
    // In the room: what to do next in the game's own menus.
    std::string hint;
    // By seat, at most six (D9).
    std::vector<NativeMember> members;
    std::vector<ListedRoom> rooms;
    bool listing = false;
    std::string version;
};
struct NativeAction {
    // Join carries the code in text; SetPublic its flag in on.
    enum class Kind { Host, Join, Browse, Leave, SetPublic, Close };
    Kind kind;
    std::string text;
    bool on = false;
};

struct RosterEntry { std::string code, name; };
// SFxT's 50 PC fighters by the game's table codes (the strings next to its
// character table 0x1346F70). The game's own table replaces it at runtime later.
const std::vector<RosterEntry>& DefaultRoster();
// Ember's V2 look in SFxT's red; once, before the first frame.
void UseLook();

// What the legacy forced room's screen asked for (RoomHandle). SetRules and Start are the legacy room's no-ops.
struct Action {
    enum class Kind { Stand, SetPick, Ready, SetRules, SetStage, Start, CopyTicket, PasteTicket, Close, Browse, SetPublic, SetDelay };
    Kind kind;
    int seat = -1;
    Pick pick;
    Rules rules;
    // Ready's flag, and SetPublic's.
    bool ready = false;
    // SetStage's stage, PasteTicket's clipboard text or a listed room's code.
    std::string text;
    // SetDelay's frames, 0 = Auto.
    int delay = 0;
};

class RoomScreen {
public:
    // Draws the room over the whole window; returns what the player asked for this frame.
    std::vector<TableAction> Draw(const TableView& view, const std::vector<RosterEntry>& roster);
    // The legacy forced room through the same screen: its view as a TableView, the actions back as its own.
    std::vector<Action> Draw(const RoomView& view, const std::vector<RosterEntry>& roster);
    // Opens the team picker on `pick`, as Team does.
    void OpenPicker(const room::Pick& pick);
    // Opens the public room list, as Public rooms does; the host's rules, as Rules does.
    void OpenBrowse() { nav_.Push("browse"); }
    void OpenRules() { nav_.Push("rules"); }
    // The native room over the whole window, in place of the forced one (Draw) when Ember's xlive is loaded.
    std::vector<NativeAction> DrawNative(const NativeRoomView& view);
    // Where the focus is, for the lab's scripted walk (SfxtUiLab --walk), as Ember's shell shows its own.
    const sf4e::ui::MenuNavigation& Navigation() const { return nav_; }
    const sf4e::ui::MenuNavigation& NativeNavigation() const { return online_; }
private:
    void DrawHome(const TableView& view, std::vector<TableAction>& out);
    void DrawTable(const TableView& view, const std::vector<RosterEntry>& roster, std::vector<TableAction>& out);
    void DrawPicker(const TableView& view, const std::vector<RosterEntry>& roster, std::vector<TableAction>& out);
    void DrawRules(const TableView& view, std::vector<TableAction>& out);
    // The public list on `nav`'s "browse" screen: Browse to refresh, Join with the chosen room's code.
    void DrawBrowse(sf4e::ui::MenuNavigation& nav, const std::vector<ListedRoom>& rooms, bool listing, const std::string& version, std::vector<TableAction>& out);
    void DrawOnline(const NativeRoomView& view, std::vector<NativeAction>& out);
    sf4e::ui::MenuNavigation nav_{"room"}, online_{"online"};
    // The stage last drawn (the native room's phase too): a new one focuses its first button.
    TableStage stage_ = TableStage::Home;
    NativePhase phase_ = NativePhase::Home;
    // The picker's slot (0 point, 1 partner) and the picks it edits until Done.
    int slot_ = 0;
    room::Pick pick_;
};
} }
