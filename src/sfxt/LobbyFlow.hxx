#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "MenuPad.hxx"

// Room to lobby (BUILD_PLAN §3 FLOW): once a player has hosted or joined an Ember room, the sidecar takes them on
// into the game's own Endless lobby, the way they would walk there themselves. At the main menu it picks the LIVE
// Battle item; the mode flow's `NetworkMode Launch Init` takes the `NM_OnlineBattle Launch Init` row the game's
// invitations use, so the LIVE BATTLE menu is skipped and ONLINE BATTLE opens; in that menu the room host creates
// an Endless lobby and a guest searches for it and joins the first result, both with the settings the player last
// used (the save's own, as the menu's Create and Search windows would pass them). The rules here are plain code on
// flow names and a view of the menu; OnlineLobby.cxx and Match.cxx wire them to the game. Every name is the game's
// flow.emz state, kind or message.
namespace sfxt::lobby {

// SFXT_AUTO_LOBBY: unset, empty or anything but "0" is on. 0 leaves the player (or an e2e flow) to walk there.
bool Enabled(const char* env);

enum class Role { None, Host, Guest };
// How a seated room member enters the lobby (SFXT_LOBBY, LobbyHooks.hxx EntryOf): the direct calls, or FLOW's walk.
enum class Entry { Hooks, Walk };
// Where the main menu's cursor is when the room is up: on LIVE Battle (the room was opened from that item), on
// Arcade (the first main menu since boot, not moved), or not known (the player moved it, or the menu was built again
// and put it back on the last item).
enum class Cursor { OnlineItem, Arcade, Unknown };

enum class Stage {
	Off,      // no room, or SFXT_AUTO_LOBBY=0
	WaitSeat, // hosting or joining: until the bridge seats this instance
	Direct,   // HOOKS (Entry::Hooks): seated: the direct calls (LobbyHooks.hxx) take it to the lobby, until its row
	MainMenu, // seated: closing the room, then LIVE Battle on the main menu
	Network,  // MainMenu Transit Network: until NetworkMode asks for its Init row
	Menu,     // ONLINE BATTLE is opening or open: until it has settled (and, for a guest, the host's lobby is up)
	Issued,   // host: Create sent, until the lobby; guest: Search sent, until its results are listed
	Joining,  // guest: the first result is being joined
	InLobby,  // EndlessBattle Launch Init: done
	LeftLobby, // host: the lobby's own Prev, or a row of ONLINE BATTLE, LIVE BATTLE or the main menu: the lobby is gone
	GaveUp,   // a stage timed out or the player went elsewhere: the rest is the player's
};
const char* StageName(Stage stage);

// The menu pad bits the main menu takes (MenuPad.hxx).
using menupad::kConfirm;
using menupad::kDown;

// Sidecar line protocol v2 addition (BUILD_PLAN §2 I8, FLOW): the room host's sidecar sends this to every other
// member once its Endless lobby is open, and again to each member that comes up later. A guest searches only after
// it, so the game never answers "Could not find a lobby to join" (ID_DLG_NOB_0003, which waits for a press).
constexpr std::string_view kLobbyOpenLine = "lobby open";
bool IsLobbyOpenLine(std::string_view text);
// The room host's seat: its bridge seats its own xlive first (I1), so a guest's host is seat 0.
constexpr int kRoomHostSeat = 0;

// ROOM-BATTLE (I8 addition, like kLobbyOpenLine): every member says when it is on the Endless lobby's screen and when it
// leaves it, to every other member (and `here` again to each member that comes up later). A room match's fighters press
// the lobby's Ready only once every member of the match is there (room/RoomBattle.hxx): one missing from the battle
// would leave its plan invalid. An older sidecar ignores both.
constexpr std::string_view kLobbyHereLine = "lobby here", kLobbyAwayLine = "lobby away";
// 1 here, 0 away, -1 neither.
int LobbyPresenceOf(std::string_view text);

// A mode-flow row by its key, in fastboot::Row's order.
struct Row {
	const char* message;
	const char* state;
	const char* kind;
};
// What NetworkMode's Init takes instead of `NetworkMode Launch Init` (to NetworkMenu): the invitation entry's row, on
// to OnlineBattle (flow.emz `NM_OnlineBattle,Launch,Init,OnlineBattle`).
inline constexpr Row kOnlineBattleEntry{"Init", "NM_OnlineBattle", "Launch"};

// The ONLINE BATTLE menu (OnlineBattle::MenuEvent) as its poll sees it this frame.
struct MenuView {
	bool popupIdle = false;     // no "Transmitting data", "Searching" or "Joining lobby" popup runs (MenuEvent+0xBC)
	bool windowReady = false;   // the menu manager's Endless window exists (Create and Search close it)
	bool resultsListed = false; // the search results are listed (MenuEvent+0xAC == 1)
	int results = 0;            // the session finder's result count
};
enum class MenuAction { None, Create, Search, JoinFirst };

// Frame and time budgets. Frames are calls (one per pad update or menu poll); times are milliseconds.
constexpr int kPressGapFrames = 20;     // between two presses, as the select-screen driving does
constexpr int kConfirmWaitFrames = 120; // a Confirm that brought no `MainMenu Transit Network` is pressed again once
constexpr int kConfirmTries = 2;
constexpr int kSettlePolls = 60;        // ONLINE BATTLE slides in before it takes Create or Search
constexpr int kResultSettlePolls = 10;  // the results list is drawn before the join
// kMainMenuMs counts from the main menu's first ready frame (MainMenuFrame).
// kSeatMs counts from the first main menu frame (the boot before it is not the seat's wait).
// The Direct stage keeps its own budgets (LobbyHooks.hxx): none before the main menu takes input, as MainMenu's.
constexpr uint32_t kSeatMs = 60000, kMainMenuMs = 30000, kNetworkMs = 30000, kHostMenuMs = 30000, kGuestMenuMs = 180000,
                   kIssuedMs = 60000, kJoiningMs = 90000; // BETA3: relay-sized (LobbyHooks.hxx)

class Flow {
public:
	// A native room was hosted (Host) or joined (Guest); Role::None or a second call while one runs does nothing. Once
	// seated, Entry::Hooks goes to the Direct stage (LobbyHooks.hxx), Entry::Walk to the main menu's presses.
	void Arm(Role role, uint32_t now, Entry entry = Entry::Walk);
	// HOOKS: the direct entry fell back while the main menu is still up: FLOW walks the menus from here (MainMenu).
	void WalkInstead(uint32_t now, const std::string& why);
	Entry entry() const { return entry_; }
	// The room was left: off, and the host's lobby is forgotten.
	void Leave();

	// One main menu pad frame (the main menu's SceneMgr exists). menuReady: it takes input (its notices are done, no
	// dialog is up, it has slid in). Returns the button to press this frame, 0 for none. The main menu's budget starts
	// at its first ready frame: until then the notices run (NOTICES.md), and one the player must answer has no deadline.
	uint32_t MainMenuFrame(bool seated, bool menuReady, bool overlayOpen, Cursor cursor);
	// The room overlay should close now (seated, on the way to the lobby).
	bool ClosesOverlay() const { return stage_ == Stage::MainMenu || stage_ == Stage::Direct; }
	// Every mode-flow row lookup: the row to take instead, or null for the game's own.
	const Row* OnFlowRow(std::string_view state, std::string_view kind, std::string_view message, uint32_t now);
	// Every ONLINE BATTLE menu poll, after the game's own: what to do on that menu now.
	MenuAction OnMenuPoll(const MenuView& view, uint32_t now);
	// A sidecar line from seat; a member that is gone.
	void OnLine(int seat, std::string_view text);
	void OnMemberGone(int seat);
	// The stage budgets (any frequent caller).
	void Tick(uint32_t now);

	Role role() const { return role_; }
	Stage stage() const { return stage_; }
	bool HostLobbyOpen() const { return hostLobbyOpen_; }
	// This instance hosts the room's lobby: kLobbyOpenLine goes to the other members. Not once the host has left it
	// (LeftLobby): a guest told before keeps what it heard (a retraction would be a new I8 line), later ones are not told.
	bool Announcing() const { return role_ == Role::Host && stage_ == Stage::InLobby; }
	// On the way to the lobby (armed, not there yet, not given up): the menu poll and the budgets have work.
	bool Underway() const;
	// The main menu's pad frames are the flow's (MainMenuFrame): waiting for the seat, picking LIVE Battle, or the
	// direct entry's calls (HOOKS). Lets the wiring skip its per-frame reads (the seat) the rest of the time.
	bool WantsMainMenuPad() const { return stage_ == Stage::WaitSeat || stage_ == Stage::MainMenu || stage_ == Stage::Direct; }
	// The game's notices on the way to a main menu that takes input are answered for the player (MenuNotices.hxx): the
	// same stages, from the title (a room asked for at boot arms the flow before it) to LIVE Battle chosen.
	bool AnswersNotices() const { return WantsMainMenuPad(); }
	// In the lobby's subtree (InLobby), on its lobby screen (EB_Lobby: from `EndlessBattle Launch Init` or the battle's
	// `EB_Battle Transit Next` back, until an `EB_Lobby Transit` row to the select or the versus), and since when.
	bool OnLobbyScreen() const { return stage_ == Stage::InLobby && onLobby_; }
	uint32_t LobbyScreenSince() const { return lobbyAt_; }
	// Something outside the rules failed (the game's objects are not as expected): the rest is the player's.
	void GiveUp(uint32_t now, std::string why);
	// BETA3: why the flow last gave up (the stage and the reason), for the room board's status and the problem report;
	// empty once it is armed again or left.
	const std::string& GaveUpWhy() const { return gaveUpWhy_; }
	// The log lines of what changed since the last call ("lobby: ..."), oldest first.
	std::vector<std::string> TakeNotes();

private:
	void Go(Stage stage, uint32_t now, std::string note);
	std::string gaveUpWhy_;
	// The main menu's presses from the start (Arm, WalkInstead).
	void ResetWalk();

	Role role_ = Role::None;
	Entry entry_ = Entry::Walk;
	Stage stage_ = Stage::Off;
	uint32_t stageAt_ = 0, armedAt_ = 0, now_ = 0;
	bool hostLobbyOpen_ = false, waitNoted_ = false, waitReadyNoted_ = false, onLobby_ = false;
	uint32_t lobbyAt_ = 0;
	// MainMenu: the presses still to make (front first), frames since the last one, Confirms left.
	std::vector<uint32_t> presses_;
	bool planned_ = false, unknownNoted_ = false, menuReadySeen_ = false, mainMenuSeen_ = false;
	int gap_ = 0, confirmWait_ = -1, confirmsLeft_ = 0;
	int settle_ = 0;
	std::vector<std::string> notes_;
};

} // namespace sfxt::lobby
