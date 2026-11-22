#pragma once
// SFXT-SHELL (BUILD_PLAN "SFXT-SHELL", ROOM_CONNECT_UX §5): what SFxT's own screens show, built from the room
// (room::State), the bridge's facts (native::Inputs and the native room's view) and the sidecar's flow facts
// (StageFacts), with no SF4 Ember view model in between. No ImGui and no kit: the unit test
// (tests/ui/sfxt_shell_test.cxx) builds every view on made-up rooms; the screens (SfxtShell.hxx) only draw them.
#include "../../FirstStart.hxx"
#include "../../NativeRoom.hxx"
#include "../../room/RoomModel.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::shell {

// Where a member is in the game's own flow (ROOM_CONNECT_UX §5.3 item 5): the board's answer to "why hasn't the match
// started".
enum class Stage { JoiningLobby, InLobby, InSelect, Fighting, Watching, Result };
// "joining lobby", "in lobby", "in select", "fighting", "watching", "result".
const char* StageWord(Stage stage);
// A view's severity; the screens map it onto the kit's palette when they draw.
enum class Tone { Neutral, Success, Pending, Error };
Tone StageTone(Stage stage);

// The 2v2 partner pairing in the game's lobby (Form Team, U7): asked, answered by the asked machine, formed.
enum class FormTeam { None, Asked, Answered, Formed };
// "", "Form Team asked", "Form Team answered", "Team formed".
const char* FormTeamWord(FormTeam progress);

// What the sidecar knows beyond the room and the bridge. In the game RoomLink.cxx builds it from the facts the room
// already gets (the members' `lobby here` lines, this machine's lobby screen, the flow's progress and problem lines,
// RoomBattle's battle); the lab and the tests make it up.
struct StageFacts {
	// By member id (its bridge seat): on the game's Endless lobby screen.
	std::array<bool, room::kMaxMembers> inLobby{};
	// The way to the game's lobby (a neutral line) and what went wrong (an error line), as Online::SetStatus has them.
	std::string progress, problem;
	// The match's battle has planned: select is over, the fight is on.
	bool battleLive = false;
	FormTeam formTeam = FormTeam::None;
	// Why the last room ended for this machine (Online::ClosedWhy), "" while it runs.
	std::string closed;
};

struct MemberRow {
	int id = room::kNoMember;
	std::string name;
	bool self = false, host = false, ready = false, compatible = true;
	room::Role role = room::Role::Play;
	int delay = 0; // 0 = Auto
	ui::PingBand ping = ui::PingBand::None;
	int rttMs = -1;
	// None for a member on other game data: it is in no flow (a Fingerprint banner says why).
	std::optional<Stage> stage;
	int seat = -1;  // its table seat 0..3, or -1
	int place = -1; // its place in the line from 0, or -1
};

struct LineEntry {
	int id = room::kNoMember;
	std::string name;
	int place = 0;
};
// A 2v2 side: its two seats' members (P1 and P3, or P2 and P4) and the pairing's progress.
struct TeamView {
	std::array<int, 2> members{room::kNoMember, room::kNoMember};
	FormTeam progress = FormTeam::None;
};
// The running match: who fights whom, the set's score, and whether this machine watches it.
struct MatchStrip {
	bool running = false;
	std::uint32_t id = 0;
	std::string side1, side2; // its fighters' names per side, "FRaccie & Kazuya"
	std::array<int, 2> score{0, 0};
	bool watchingHere = false;
};

enum class BlockerKind { Closed, NoSave, GameData, Expired, Warning, Fingerprint, BridgeGone, Handoff, Problem };
struct Banner {
	BlockerKind kind = BlockerKind::Problem;
	std::string text;
	Tone tone = Tone::Neutral;
};

struct Board {
	std::string code, codeNote; // the room's code to share, and why a host's is a long ticket
	bool isHost = false, listed = false, hub = false, canLeave = false;
	room::Rules rules;
	room::Phase phase = room::Phase::Lobby;
	std::vector<MemberRow> members; // in room order (by id)
	std::vector<LineEntry> line;    // the 1v1 line in order
	std::array<TeamView, 2> teams;  // 2v2 only: side 1 (seats 0 and 2), side 2 (seats 1 and 3)
	MatchStrip strip;
	std::vector<Banner> banners; // worst first
	bool selfIn = false;         // this machine is a member of the room's state
	bool selfReady = false, selfCompatible = true, selfFights = false;
	int selfDelay = 0, selfSeat = -1;
	room::Role selfRole = room::Role::Play;
	// "You play next", "You are 2nd in line", or "" (seated, or not in the line).
	std::string selfPlaceLine;
	room::Refusal startBlocker = room::Refusal::None;
};

// The room board for member `self` (room::kNoMember before the bridge seated it). Pure: every rule is
// sfxt_shell_test's.
Board BuildBoard(const room::State& s, int self, const ui::NativeRoomView& nv, const native::Inputs& in, const StageFacts& facts);
// A room whose host has sent no state (not yet, or an Ember without the room lines, or the e2e hub): the bridge's
// members only, nobody seated, no stages; the same banners.
Board PresenceBoard(const ui::NativeRoomView& nv, const native::Inputs& in, const StageFacts& facts);

// The stage chip:
//   a member on other game data                    none
//   Playing, the member fights the match           in lobby while still there, else fighting once the battle is
//                                                  live, else in select
//   Playing, the member watches it                 watching
//   Playing, neither (joined during the match)     in lobby, else joining lobby
//   Lobby, on the lobby screen                     in lobby
//   Lobby, not there, after the room's last match  result (walking back through the game's result and rematch)
//   Lobby, otherwise                               joining lobby
std::optional<Stage> StageOf(const room::State& s, const room::Member& m, const StageFacts& facts);

// The banners, worst first: the room closed for this machine (facts.closed); no save yet (in.blocked is
// firststart::kNoSave); any other block (expiry); the server's warning; each member on other game data, by name (the
// room keeps a member's fingerprint match only, not which file differs); the bridge gone (not seated and no members,
// in a room this machine had reached: a guest that has the host's state, a host whose room had another member, or a
// bridge that never started); while this machine's match hands over to the game's lobby, the way there; a problem the
// sidecar reports.
std::vector<Banner> BannersOf(const room::State* s, int self, const native::Inputs& in, const StageFacts& facts);

// Words the screens share.
std::string PlaceText(int place); // 0 "You play next", n "You are <n+1>th in line" (2nd, 3rd, 4th, ...)
std::string DelayWord(int delay); // 0 "Auto", n "<n> f"
std::string ModeWord(room::Mode mode);
std::string RotationWord(room::Rotation rotation);
std::string TimerWord(int timer); // 0 "No limit"
// The Defender fix, as the release notes word it: what to do when the antivirus took sfxt-bridge.exe.
extern const char* const kDefenderFix;

// A public room as its card shows it: the bridge's list (`!public`, sfxt-rooms) with the version lock
// EmberOnline::PublicRoomsOf has. The list carries no mode and no ping (ui::ListedRoom): the card shows neither.
struct RoomCard {
	std::string code, name, version;
	int players = 0, capacity = 2;
	bool joinable = true; // its version is this game's
	bool full = false;
	std::string lockNote; // another protocol: "the host runs room version <theirs>, this game <ours>: update both"; the
	                      // same protocol on other data: dataAdvice (native::DataAdvice)
};
std::vector<RoomCard> BuildRoomCards(const std::vector<ui::ListedRoom>& rooms, const std::string& version, const std::string& dataAdvice);

// Why Online play's Create, Join and Public rooms are closed now (in.blocked), "" when they are open.
std::string EntryBlocker(const native::Inputs& in);

// Join's line under the code box: the sidecar's NetStatus in plain words, told apart by its fault (in.netFault, never
// by the prose). The bridge did not start (with the Defender fix), the bridge too old, the code service's refusals (no
// room with that code, not a code, busy, unreachable), nobody answering at the code (a closed room or an offline host),
// a join's bridge that stopped without a reason, the room closing (closedWhy: the host left, another room version) are
// errors; anything else is the connect line as it goes (neutral).
struct JoinLine {
	std::string text;
	Tone tone = Tone::Neutral;
};
JoinLine JoinStatus(const native::Inputs& in, const std::string& closedWhy);

// Join's last failure (Beta 14 retest): a failed join ends itself in the same step as its fault (Online::Pump), so the
// screen keeps the error line it had while joining, shown until the player edits the code or joins again (Clear).
struct JoinOutcome {
	bool joining = false; // the last Step's
	std::string failure;
	// One Join frame: true when a join just ended (the code box then takes the room's last code, "" for a dead one).
	bool Step(bool joiningNow, const JoinLine& line) {
		const bool ended = joining && !joiningNow;
		if (joiningNow) failure.clear();
		else if (ended && line.tone == Tone::Error) failure = line.text;
		joining = joiningNow;
		return ended;
	}
	void Clear() { failure.clear(); }
};

} // namespace sfxt::shell
