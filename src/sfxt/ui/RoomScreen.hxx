#pragma once
// The SFxT room (docs/design/SFXT_ROOM.md, UI): four seats, each player's team
// and the host's rules, drawn with Ember's V2 kit and its controller navigation.
// Plain data in, actions out: the sidecar fills a RoomView from its room and
// does what the actions ask. Nothing here reads the network or the game.
#include <ui/MenuNavigation.hxx>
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
struct RosterEntry { std::string code, name; };
// SFxT's 50 PC fighters by the game's table codes (the strings next to its
// character table 0x1346F70). The game's own table replaces it at runtime later.
const std::vector<RosterEntry>& DefaultRoster();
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
    // Where the focus is, for the lab's scripted walk (SfxtUiLab --walk), as Ember's shell shows its own.
    const sf4e::ui::MenuNavigation& Navigation() const { return nav_; }
private:
    void DrawRoom(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages, std::vector<Action>& out);
    void DrawPicker(const RoomView& view, const std::vector<RosterEntry>& roster, std::vector<Action>& out);
    void DrawBrowse(const RoomView& view, std::vector<Action>& out);
    sf4e::ui::MenuNavigation nav_{"room"};
    int seat_ = -1, slot_ = 0;
    Pick pick_;
};
} }
