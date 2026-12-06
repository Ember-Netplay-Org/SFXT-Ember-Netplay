#pragma once

// Where the game's menus are, and the ways Ember moves them without a pad (docs/design/EMBER_VERSUS_RE.md Q3-Q6,
// docs/design/EMBER_MATCH_FLOW.md, docs/design/EMBER_COSTUMES.md, docs/design/EMBER_TRAINING.md): into Versus, Training
// or the Customize mode (a fighter's colour editor) from the main menu, and out of a Versus battle to the main menu. One
// owner of every hook on the game's menu flow:
//   - the main menu's SceneMgr (its constructor and deleting destructor) and the step after which the main menu takes
//     input (its notices are done): whether the main menu is in front;
//   - the mode flow's row lookup (every Launch and Transit the game takes): logged as "flow: <state> <kind> <message>",
//     and the redirects other modules ask for (fast boot's intro skip, VersusLaunch's select-screen skip);
//   - SceneMgr::OnMenu, which the Versus and Customize windows' confirms call: Ember calls it the same way to enter them;
//   - the menu pads' update: one in-process press of a menu button a module asks for (PressMenuButton), after Ember's
//     hold, on the pad the game's menus read;
//   - the Versus battle's per-frame UPDATE task, which reads the pause menu's decided choice (+0x44) first: Ember writes
//     2 there (Main Menu, the "Terminal" transit) to leave the battle. After the result (the win pose has played, the
//     result menu is never made) or at any time on request.
// A battle is Ember's when VersusLaunch started it (LaunchedBattleStarting): only an Ember battle leaves by itself, has
// Start masked (a pause on one machine alone desynchronises netplay) and treats a chosen pause item as a Leave.
// Everything runs on the game thread (the sidecar turns the render thread off); the state is behind a lock anyway, as
// the main menu's ready step was never proven to run on the pad update's thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sfxt::game {

// Where the game is, as far as Ember needs to know.
enum class Screen {
	Elsewhere,       // the boot, the title, or one of the game's own modes
	MainMenuLoading, // the main menu's SceneMgr exists, its notices are not done: it takes no input yet
	MainMenu,        // the main menu takes input
	EnteringVersus,  // Ember asked the main menu for Versus; the VS screen has not started the battle yet
	EnteringCustomize, // Ember asked the main menu for the Customize mode; the main menu is still up
	Customizing,     // the Customize mode Ember entered runs (its select or its editor), until a main menu is built
	EnteringTraining, // Ember asked the main menu for Training; the main menu is still up
	Training,        // the Training mode Ember entered runs (VS screen, battle, pause menu), until a main menu is built
	BattleLoading,   // an Ember battle's Request is filled and its battle is being built (VS screen, loading)
	BattleRunning,   // an Ember battle runs (its UPDATE task has ticked)
	BattleFinished,  // its result is final (the win pose has played): it is leaving for the main menu
	LeavingBattle,   // it was asked to leave before its end, and is leaving for the main menu
};
const char* Describe(Screen screen);

// Why Ember cannot enter Versus now.
enum class EnterRefusal {
	NotInstalled,    // the hooks are not in (another exe, or the commit failed)
	NotAtMainMenu,   // the main menu does not take input
	AlreadyEntering, // an entry is under way
	NoMenuListener,  // the main menu's SceneMgr has no mode listener (+0x4C) yet
};
const char* Describe(EnterRefusal refusal);

// Why an Ember battle leaves.
enum class LeaveReason {
	ResultFinal, // the battle finished; the result is final
	PeerLost,    // the other machine is gone
	Aborted,     // the room ended the match
	PauseChosen, // a pause menu item was chosen on this machine (it should never open)
	LaunchFault, // the Request could not be built as the launch says
	Developer,   // a developer's command
	ReplayEnded, // a replay played its last recorded frame
	ReplayStopped, // the player stopped watching a replay before its end (ember/ReplayPlayback::Stop)
};
const char* Describe(LeaveReason reason);

// What RequestLeaveBattle did.
enum class LeaveAnswer {
	Pending,          // the battle leaves at its next UPDATE task tick
	AlreadyRequested, // a leave was already asked for (its reason stands)
	AlreadyLeaving,   // the battle is already leaving
	NoBattle,         // no Ember battle is loading or running
};
const char* Describe(LeaveAnswer answer);

// One SceneMgr::OnMenu call: kind, value, transit (EMBER_VERSUS_RE Q3).
struct MenuCall {
	int kind;
	int value;
	int transit;
};
using EnterCalls = std::array<MenuCall, 2>;

// The main menu's modes Ember enters, each by its window's confirm: the transit names Versus (2), Training (4: what the
// player-entry screen's confirm sends, PlayerEntryCoordinator vf52, EMBER_TRAINING.md) or CustomizeChara (10,
// "Customize a character's color": EMBER_COSTUMES.md).
enum class MenuEntry { Versus, Training, Customize };
const char* Describe(MenuEntry entry);

// The Versus battle's result as its progress counts it: each side's rounds won, and the winner (-1: a draw, or not
// known). `known` false when the progress could not be read.
struct BattleOutcome {
	bool known = false;
	std::array<int, 2> roundsWon{};
	int winnerSide = -1;
};

// The pure state machine behind the hooks, testable without the game. Every call is one event.
class MenuFlowMachine {
public:
	// An entry: its window's confirm, made from the main menu's top window on the first pad update after the entry was
	// asked for (no window needed: the runs of 2026-12-03); then how long the main menu may stay up before the entry
	// counts as failed.
	static constexpr EnterCalls kVersusCalls{{{8, -1, -1}, {3, 14, 2}}};
	static constexpr EnterCalls kTrainingCalls{{{8, -1, -1}, {3, 14, 4}}};
	static constexpr EnterCalls kCustomizeCalls{{{8, -1, -1}, {3, 14, 10}}};
	static constexpr int kEnterTimeoutFrames = 600;
	// Each entry: the screen while the main menu is still up, its calls, and its name.
	struct Entry {
		Screen entering;
		const EnterCalls* calls;
		const char* name;
	};
	static const Entry& EntryOf(MenuEntry entry);
	static bool Entering(Screen screen) {
		return screen == Screen::EnteringVersus || screen == Screen::EnteringTraining || screen == Screen::EnteringCustomize;
	}

	Screen Now() const { return screen_; }
	// An Ember battle is loading, running or leaving (Start is masked, a pause item is a Leave).
	bool EmberBattle() const;

	void MainMenuBuilt();
	void MainMenuGone();
	// True when this made the main menu the one in front (the first ready step since it was built).
	bool MainMenuTakesInput();

	// The main menu is to enter `entry`: the calls go out on the next pad update. `listener`: the SceneMgr has one.
	std::optional<EnterRefusal> RequestEnter(MenuEntry entry, bool listener);
	// One pad update: the entry's calls when they are due now. Counts the entry's frames and gives it up after its
	// timeout (TakeEnterFailed then says so once).
	const EnterCalls* PadFrame();
	// True once after an entry was given up (the main menu stayed up past the timeout).
	bool TakeEnterFailed();

	// VersusLaunch has filled a Request and the battle is being built from it.
	void LaunchedBattleStarting();
	// The Ember battle's UPDATE task, before the game's own: whether to write Main Menu into the pause menu now.
	// `finished`: the battle reports its end; `pauseChoice`: a pause menu exit was chosen on this machine.
	std::optional<LeaveReason> BattleTick(bool finished, bool pauseChoice);
	LeaveAnswer RequestLeave(LeaveReason reason);
	// How the last Ember battle left, once it has.
	std::optional<LeaveReason> LastLeave() const { return lastLeave_; }

private:
	Screen screen_ = Screen::Elsewhere;
	MenuEntry entry_ = MenuEntry::Versus;
	int enterFrame_ = 0;
	bool menuLeft_ = false; // the main menu's SceneMgr went during the entry: Versus is on its way
	bool enterFailed_ = false;
	std::optional<LeaveReason> pendingLeave_;
	std::optional<LeaveReason> lastLeave_;
};

// A row of the mode flow, by its three names (message, state, kind: "Next", "VersusStageSelect", "Transit").
struct FlowRowName {
	std::string_view message, state, kind;
};
// A module's redirect of the mode flow. `row` is asked for every row the game looks up, in the order the redirects were
// added: the first row given is taken instead of the one asked for. It is a lookup: it changes nothing, and the game may
// ask it again for the same step. `taken` (optional) is told each time the game is given that row, which is the step the
// module acts on (a launch fills the Request the step's screens read). The names must outlive the call (string literals).
struct FlowRedirect {
	std::optional<FlowRowName> (*row)(const FlowRowName& asked) = nullptr;
	void (*taken)(const FlowRowName& asked) = nullptr;
};

// The WIN of a room game that may go on in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in place"): while it holds,
// the UPDATE task opens no result menu and writes no Main Menu, so the game stays on its WIN and the prompt's answer
// decides (the battle's own Restart, or the leave). The room's battle owns the answer; it installs one plain function
// here, as the battle hooks are installed (game thread: the UPDATE task).
using ResultHold = bool (*)();
// One per process; null (the default, and before the room's battle installs) means every finished Ember battle leaves.
void SetResultHold(ResultHold holding);

// The hooks, into `hooks`, for the exe loaded at `image`, and `onMainMenu`, called on the game thread each time a main
// menu first takes input (the sidecar's log line). MenuFlow acts once `hooks` has committed. Once per process.
void InstallMenuFlow(HookSet& hooks, const BattleAddresses& addresses, void (*onMainMenu)(), const void* image = MainImage());
// Before the hooks are committed. False after it, or without a `row`.
bool AddFlowRedirect(FlowRedirect redirect);

Screen CurrentScreen();
bool MainMenuInFront();
// Start masked, a pause item is a Leave: VersusLaunch's battle from its Request to the main menu.
bool EmberBattleOn();

// Enter Versus from the main menu (the calls go out on the next pad updates). Any thread.
std::optional<EnterRefusal> EnterVersus();
// Enter the Customize mode from the main menu, likewise. Any thread.
std::optional<EnterRefusal> EnterCustomize();
// Enter Training from the main menu, likewise (TrainingMode arms the battle it becomes). Any thread.
std::optional<EnterRefusal> EnterTraining();
// One press of `buttons` (menu pad bits: 0x40 confirm, 0x80 back) on the next pad update, on the pad the menus read
// (held, pressed and repeat, for that one update). Any thread.
void PressMenuButton(std::uint32_t buttons);
// True once after an entry was given up. Any thread.
bool TakeEnterFailed();
// Leave the Ember battle for the main menu. Any thread.
LeaveAnswer RequestLeaveBattle(LeaveReason reason);
// The last Ember battle's result, read on the frame it finished; and how it left.
std::optional<BattleOutcome> LastOutcome();
std::optional<LeaveReason> LastLeave();

// VersusLaunch's: its Request is filled and its battle starts (VersusEvent::Started).
void LaunchedBattleStarting();

// The pad manager has updated its four menu pad entries (game/MenuPadHold.hxx layout), before any menu reads them:
// the entry's calls go out here, a module's press is made, and Start leaves an Ember battle's entries (a Start press on
// a pad with a device is noted first: an Ember battle's intro skip asks with it).
void MenuPadsUpdated(std::uint32_t* entries);

// The last Start press the menu pads' update saw, once: an Ember battle's intro skip asks with it
// (netplay/IntroSkipPrompt.hxx). Game thread.
bool TakeStartPress();

} // namespace sfxt::game
