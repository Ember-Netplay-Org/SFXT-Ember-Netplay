#pragma once
// What the room screen (RoomScreen::Draw) draws and what it asks for: plain data, no ImGui. room::Present
// (room/RoomPresenter.hxx) fills it from the room's model and the bridge, the lab from made-up rooms, and the legacy
// forced room from its own view (RoomScreen's adapter) until the START package retires it.
#include "../room/RoomModel.hxx"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace sfxt { namespace ui {
// D9: the bridge refuses a seventh member.
constexpr int kMaxMembers = room::kMaxMembers;
// The longest room code (or ticket) the screens show as a short code; a longer one is the host's long ticket.
constexpr std::size_t kShortCodeMax = 14;
// Ember's ping bands (LatencyMark.hxx): under 80 ms, under 150 ms, above. None for yourself and for a member gone.
enum class PingBand { None, Measuring, Good, Fair, Poor };
// A room on the public list.
struct ListedRoom { std::string code, name, version; int players = 0, capacity = 2; };

// Home: no room (host, join, browse). Joining: the bridge is up, the host's room not here yet.
enum class TableStage { Home, Joining, Lobby, Playing };

struct TableSeat {
    // The table's mode plays this seat (1v1: P1 and P2).
    bool open = false;
    int member = room::kNoMember;
    std::string name;
    // Under the picks: "3 wins in a row", or nothing.
    std::string note;
    bool self = false, ready = false;
    room::Pick pick;
    PingBand ping = PingBand::None;
    int rttMs = -1;
};

struct RoomMember {
    int id = room::kNoMember;
    std::string name;
    // Where it is: "P1 · Ready", "Line #2", "Watching", "Different game data"...
    std::string where;
    bool self = false, host = false;
    // Its line in the danger tone: it cannot play here (other data, other version).
    bool alert = false;
    PingBand ping = PingBand::None;
    int rttMs = -1;
};

struct TableView {
    TableStage stage = TableStage::Home;
    bool isHost = false, isPublic = false;
    // Hosting and joining are allowed now (the test build's expiry).
    bool canOpen = true;
    room::Rules rules;
    std::array<TableSeat, room::kSeats> seats;
    std::array<int, 2> score{0, 0};
    // By member id, then those the bridge has that the room does not (yet).
    std::vector<RoomMember> members;
    // Names, in order.
    std::vector<std::string> line, watching;

    // This player: its table seat (-1 none) and what it may change now.
    int seat = -1;
    room::Role role = room::Role::Play;
    bool ready = false;
    int delay = 0;
    room::Pick pick;
    bool canPick = false, canReady = false, canRole = false, canStart = false;

    std::string status;
    bool alert = false;
    // The last match's result, "" before the first.
    std::string result;
    // The room's code (or the host's long ticket), and why it is a ticket.
    std::string code, codeNote;
    std::vector<ListedRoom> rooms;
    bool listing = false;
    // This game's room version, to mark listed rooms of another.
    std::string version;
};

struct TableAction {
    // Join carries the code in text; SetPublic its flag in on; Ready its flag in on and the delay choice in delay.
    enum class Kind { Host, Join, Browse, Leave, Close, SetPublic, SetPick, Ready, SetRole, SetRules, Start };
    Kind kind;
    std::string text;
    bool on = false;
    int delay = 0;
    room::Pick pick;
    room::Rules rules;
    room::Role role = room::Role::Play;
};
} }
