#pragma once

// The game's own Training mode, entered and followed by Ember with no game menu (docs/design/EMBER_TRAINING.md). One
// owner of every hook on SFxT's TrainingMode:
//   - the launch: one TrainingLaunch armed at a time; the main menu is asked for Training (MenuFlow::EnterTraining);
//     the mode is noted as it is made; its first step ("TrainingMode Init") runs Training's own
//     create-request with the device list forced to one player on side 1 (the menu's device), writes the four fighters,
//     the stage, its BGM and the VS screen's list (RequestFill), and takes the stage select's Next row instead (MenuFlow's
//     flow redirect): straight to the VS screen, no select screen shown. Training's rules, the dummy's two CPU records
//     and the saved Training options are the game's own;
//   - the battle: the Training battle's pause task (each frame, before the game reads the pause menu's decision) says
//     which battle runs and whether it stepped; it leaves for the main menu on request (the decision Main Menu, the
//     Terminal transit, as the pause menu's own item), and turns the pause menu's Character Select into the same leave
//     with a select request for Ember's shell (the game's select screens are never shown).
// A Training battle is not an Ember battle: Start opens the game's pause menu, nothing drives its update, and it ends only
// when the player or Ember leaves it. Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "Floors.hxx"
#include "HookSet.hxx"
#include "MenuFlow.hxx"
#include "RequestFill.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>

namespace sfxt::game {

// The dummy's action, the pause menu's first Training option (setting::kDummyAction), as Training::Director applies it at
// each round's start (S 0x825910 / C 0x820710): the values whose effect is known (0..10 exist).
enum class DummyAction : int { Stand = 0, Crouch = 1, Jump = 2, Cpu = 3, Record = 6, Playback = 7 };
const char* Describe(DummyAction action);
// "stand", "crouch", "jump", "cpu", "record", "playback" (Describe's words); none for any other.
std::optional<DummyAction> DummyActionNamed(std::string_view name);

struct TrainingLaunch {
	LaunchTeams teams;               // [0] the player's team (side 1), [1] the dummy's (side 2)
	std::array<char, 4> stage{};     // const.lua `fields`: "UWZ"
	Floors floors = Floors::All();   // all floors (the game's default, floors change after a KO), or one fixed
	int device = 0;                  // the player's device: the menu's (MenuFlow::MenuDevice), 0 when it has none
	// The dummy's action the battle starts with; none leaves the game's own (stand: the option is not saved).
	std::optional<DummyAction> dummyAction;
};

enum class TrainingRefusal {
	NotInstalled, // the hooks are not in, or a function the launch calls is not the expected code
	BadFighter,   // a code that is not three letters, a costume or colour below 0, a palette id above kMaxPaletteId
	BadStage,     // a stage code that is not three letters, a floor below 0
	NotEntered,   // the main menu did not take the entry in time (MenuFlow logs its EnterRefusal)
};
const char* Describe(TrainingRefusal refusal);
std::optional<TrainingRefusal> CheckTrainingLaunch(const TrainingLaunch& launch);

// What Training's create-request reads for the slots: side 1's two slots the player's one device (one player record,
// who tags between point and partner), side 2's none (the game makes the dummy's two CPU records itself).
constexpr fill::DeviceSlots TrainingDeviceSlots(int device) {
	return {device, device, -1, -1};
}

// The Training battle, as Ember follows it. Pure: every call is one event, the clocks are the caller's.
class TrainingFollow {
public:
	// A battle that has not had its pause task tick for more frame ends than this is not running (loading, or gone).
	static constexpr long kStaleFrameEnds = 3;
	// The pause task's choices (PauseMenu::Menu +0x30).
	static constexpr int kCustomize = 0, kCharaSelect = 1, kMainMenu = 2, kNone = -1;

	struct Tick {
		int decided = kNone; // what the pause task will act on: the game's, or the leave Ember asks for
		bool selectAgain = false; // the player's Character Select was turned into the leave
	};
	// One pause task tick of the battle event `battle` at frame end `frameEnd`, with the battle's update count `updates`,
	// the pause menu's decision `decided` and whether the pause menu is open (`menuOpen`).
	Tick PauseTask(const void* battle, long frameEnd, long updates, int decided, bool menuOpen);
	// The next tick leaves for the main menu. False when no battle runs or it already leaves.
	bool RequestLeave(long frameEnd);

	struct View {
		bool running = false;     // a Training battle's pause task ticked lately and it is not leaving
		std::uint64_t generation = 0; // which battle (1, 2, ... per battle event this process saw)
		bool stepped = false;     // its battle updated since the tick before with the game's pause menu closed (false: the
		                          // pause menu is open, under which the battle goes on updating, or the intro holds it)
		bool leaving = false;
		bool menuOpen = false;    // the game's pause menu is open (the battle updates under it, its fighters held)
	};
	View Now(long frameEnd) const;

private:
	const void* battle_ = nullptr;
	std::uint64_t generation_ = 0;
	long lastTick_ = -1000;
	long lastUpdates_ = 0;
	bool stepped_ = false;
	bool menuOpen_ = false;
	bool leaveAsked_ = false;
	bool leaving_ = false;
};

// A launch's way into Training, one state. A launch is armed at once and entered when the main menu takes input: the
// costume pass may hold the Customize mode under the shell for a moment and steps aside for an armed launch
// (SfxtCostumes). The Training mode the entry makes binds it; that mode's first step skips the select screens (as often
// as the game asks), and the skip taken first hands the launch over for the fill; the mode stays filled, still skipping,
// until another mode is made or the main menu is back. It is given up when the main menu does not come back within
// kArmFrameEnds, or when the main menu is back before the fill. Pure: the clock is the caller's frame ends, a mode is an
// address the caller gives.
class TrainingArm {
public:
	static constexpr long kArmFrameEnds = 600;
	enum class Step { Idle, Waiting, Enter, GaveUp };
	// Replaces a launch not yet handed over.
	void Arm(const TrainingLaunch& launch, long frameEnd);
	// One frame: what to do now. `mainMenu`: the main menu takes input (MenuFlow's Screen::MainMenu).
	Step Frame(long frameEnd, bool mainMenu);
	// The entry was asked of MenuFlow: `asked` false when it refused at once (the launch goes).
	void Entered(bool asked);
	// The game made a Training mode: a launch armed or bound binds to it.
	void ModeMade(void* mode);
	// The mode's first step is to skip the select screens: a launch is bound, or was filled for it. A lookup: it changes
	// nothing.
	bool Skips() const;
	// The skip was taken: the bound launch and its mode, the first time; none after (the mode is filled).
	struct Bound {
		TrainingLaunch launch;
		void* mode = nullptr;
	};
	std::optional<Bound> Take();
	// A launch is armed or bound, not yet handed over.
	bool Armed() const { return std::holds_alternative<Waiting>(state_) || std::holds_alternative<Bound>(state_); }

private:
	struct Waiting {
		TrainingLaunch launch;
		long since = 0;
		bool entered = false;
	};
	struct Filled {
		void* mode = nullptr;
	};
	std::variant<std::monostate, Waiting, Bound, Filled> state_;
};

// The hooks into `hooks` for the exe at `image`, and the select-screen skip into MenuFlow's flow redirects (call before
// the hooks are committed). Once per process.
void InstallTrainingMode(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
bool TrainingLaunchAvailable();

// Arms the launch (a newer one replaces one not yet taken); PumpTraining enters it. Game thread.
std::optional<TrainingRefusal> ArmTraining(const TrainingLaunch& launch);
// Once a frame: enters an armed launch when the main menu takes input; GaveUp once when it could not (MenuFlow logs why).
TrainingArm::Step PumpTraining();
// A launch is armed and not yet taken by its battle's Request (the costume pass steps aside meanwhile). Any thread.
bool TrainingLaunchArmed();
// The Training battle now (any thread).
TrainingFollow::View TrainingNow();
// Leave the Training battle for the main menu at its next tick. Any thread.
bool LeaveTraining();
// True once after the player chose Character Select in the pause menu (which left for the main menu instead).
bool TakeTrainingSelectAgain();

} // namespace sfxt::game
