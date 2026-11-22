#pragma once
// The SFxT room (docs/design/SFXT_ROOM.md, UI): four seats, each player's team
// and the host's rules, drawn with Ember's V2 kit and its controller navigation.
// Plain data in, actions out: the sidecar fills a RoomView from its room and
// does what the actions ask. Nothing here reads the network or the game.
// With Ember's xlive.dll the native room (DrawNative) replaces it: the Online
// home, then the room's members, its code and what to open in the game next.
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
};
// Timer 0 is no time limit.
struct Rules { int rounds = 3, timer = 99; };
enum class Phase { Lobby, Starting, InMatch };
// A room on the public list.
struct ListedRoom { std::string code, name, version; int players = 0, capacity = 2; };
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
// D9: the bridge refuses a seventh member (native::kMaxMembers is this).
constexpr int kMaxMembers = 6;
// The longest room code (or ticket) the screens show as a short code; a longer one is the host's long ticket.
constexpr std::size_t kShortCodeMax = 14;
// Ember's ping bands (LatencyMark.hxx): under 80 ms, under 150 ms, above. None for yourself and for a member gone.
enum class PingBand { None, Measuring, Good, Fair, Poor };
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
// DefaultRoster with the guests of `guests` (a guests::Guest mask, those the sidecar made playable) at the end.
const std::vector<RosterEntry>& RosterWith(std::uint8_t guests);
// Ember's V2 look in SFxT's red; once, before the first frame.
void UseLook();

struct Action {
    // SetRules is kept for when rules travel over the room (UI2, EMBER_PORT open question 5); nothing asks for it
    // yet, since Rounds and Timer are information rows.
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
    std::vector<Action> Draw(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages);
    // Opens the team picker on `seat`'s pick, as Select on your own seat does.
    void OpenPicker(int seat, const Pick& pick);
    // Opens the public room list, as Browse rooms does.
    void OpenBrowse() { nav_.Push("browse"); }
    // The native room over the whole window, in place of the forced one (Draw) when Ember's xlive is loaded.
    std::vector<NativeAction> DrawNative(const NativeRoomView& view);
    // Where the focus is, for the lab's scripted walk (SfxtUiLab --walk), as Ember's shell shows its own.
    const sf4e::ui::MenuNavigation& Navigation() const { return nav_; }
    const sf4e::ui::MenuNavigation& NativeNavigation() const { return online_; }
private:
    void DrawRoom(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages, std::vector<Action>& out);
    void DrawPicker(const RoomView& view, const std::vector<RosterEntry>& roster, std::vector<Action>& out);
    // The public list on `nav`'s "browse" screen: Browse to refresh, PasteTicket with the chosen room's code.
    void DrawBrowse(sf4e::ui::MenuNavigation& nav, const std::vector<ListedRoom>& rooms, bool listing, const std::string& version, std::vector<Action>& out);
    void DrawOnline(const NativeRoomView& view, std::vector<NativeAction>& out);
    sf4e::ui::MenuNavigation nav_{"room"}, online_{"online"};
    // The native room's phase last drawn: a new one focuses its first button (Host, Cancel, Continue).
    NativePhase phase_ = NativePhase::Home;
    int seat_ = -1, slot_ = 0;
    Pick pick_;
};
} }
