// Training without the game (src/game/TrainingMode.hxx, MenuFlow's Training entry): the entry's calls and screens, the
// launch's checks and device slots, and the follow machine over the battle's pause task (which battle runs, whether it
// steps, Ember's leave, the pause menu's Character Select turned into the leave, the player's own choices left alone).

#include "game/MenuFlow.hxx"
#include "game/TrainingMode.hxx"

#include <cstdio>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

using Follow = TrainingFollow;

MenuFlowMachine AtMainMenu() {
	MenuFlowMachine m;
	m.MainMenuBuilt();
	CHECK(m.MainMenuTakesInput());
	return m;
}

LaunchFighter Fighter(const char* code) {
	LaunchFighter f;
	for (int i = 0; i < 3; ++i) f.code[static_cast<std::size_t>(i)] = code[i];
	return f;
}

TrainingLaunch Launch() {
	TrainingLaunch launch;
	launch.teams = {LaunchTeam{Fighter("RYU"), Fighter("KEN")}, LaunchTeam{Fighter("KAZ"), Fighter("JIN")}};
	launch.stage = {'U', 'W', 'Z', 0};
	return launch;
}

void TrainingIsEnteredByTheMainMenuAndIsNoEmberBattle() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.RequestEnter(MenuEntry::Training, true));
	CHECK(m.Now() == Screen::EnteringTraining);
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::AlreadyEntering);
	const EnterCalls* calls = m.PadFrame();
	CHECK(calls == &MenuFlowMachine::kTrainingCalls);
	CHECK((*calls)[0].kind == 8 && (*calls)[1].kind == 3 && (*calls)[1].value == 14 && (*calls)[1].transit == 4);
	m.MainMenuGone();
	CHECK(m.Now() == Screen::Training);
	// Not an Ember battle: Start is the game's, nothing leaves by itself, a leave request is not MenuFlow's.
	CHECK(!m.EmberBattle());
	CHECK(m.RequestLeave(LeaveReason::Developer) == LeaveAnswer::NoBattle);
	for (int frame = 0; frame < 2 * MenuFlowMachine::kEnterTimeoutFrames; ++frame) CHECK(!m.PadFrame());
	CHECK(!m.TakeEnterFailed());
	// The pause menu's Main Menu: a main menu is built and takes input.
	m.MainMenuBuilt();
	CHECK(m.MainMenuTakesInput());
	CHECK(m.Now() == Screen::MainMenu);
}

void ATrainingEntryTheMainMenuNeverLeavesFails() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.RequestEnter(MenuEntry::Training, true));
	for (int frame = 0; frame < MenuFlowMachine::kEnterTimeoutFrames + 2; ++frame) m.PadFrame();
	CHECK(m.Now() == Screen::MainMenu);
	CHECK(m.TakeEnterFailed());
}

void TheLaunchIsCheckedAndOnePlayerHoldsSideOne() {
	CHECK(!CheckTrainingLaunch(Launch()));
	TrainingLaunch bad = Launch();
	bad.teams[1].partner.costume = -1;
	CHECK(CheckTrainingLaunch(bad) == TrainingRefusal::BadFighter);
	bad = Launch();
	bad.stage = {'U', 'W', 0, 0};
	CHECK(CheckTrainingLaunch(bad) == TrainingRefusal::BadStage);
	bad = Launch();
	bad.floors = Floors::Fixed(-1);
	CHECK(CheckTrainingLaunch(bad) == TrainingRefusal::BadStage);
	// Side 1's two slots pad entry 0 (the entry the menus read): one player record who tags; side 2's none: the game's
	// two CPU records.
	CHECK(kTrainingDeviceSlots[0] == 0 && kTrainingDeviceSlots[1] == 0 && kTrainingDeviceSlots[2] == -1 && kTrainingDeviceSlots[3] == -1);
}

void EachBattleIsAGenerationAndPausedBattlesDoNotStep() {
	Follow f;
	CHECK(!f.Now(0).running);
	int a = 0, b = 0;
	CHECK(f.PauseTask(&a, 10, 100, Follow::kNone, false).decided == Follow::kNone);
	Follow::View v = f.Now(10);
	CHECK(v.running && v.generation == 1 && !v.stepped && !v.leaving);
	f.PauseTask(&a, 11, 101, Follow::kNone, false);
	CHECK(f.Now(11).stepped);
	f.PauseTask(&a, 12, 101, Follow::kNone, false); // the intro holds it: the task ticks, the battle does not update
	CHECK(f.Now(12).running && !f.Now(12).stepped);
	// The game's pause menu: SFxT's battle goes on updating under it, and it is no step.
	CHECK(!f.Now(12).menuOpen);
	f.PauseTask(&a, 13, 102, Follow::kNone, true);
	CHECK(f.Now(13).running && !f.Now(13).stepped && f.Now(13).menuOpen);
	f.PauseTask(&a, 14, 103, Follow::kNone, true);
	CHECK(!f.Now(14).stepped);
	f.PauseTask(&a, 15, 104, Follow::kNone, false);
	CHECK(f.Now(15).stepped && !f.Now(15).menuOpen);
	CHECK(f.Now(15 + Follow::kStaleFrameEnds).running);
	CHECK(!f.Now(16 + Follow::kStaleFrameEnds).running); // no tick for too long: gone
	// Another battle event is another generation; so is the same address after a gap.
	f.PauseTask(&b, 30, 200, Follow::kNone, false);
	CHECK(f.Now(30).generation == 2);
	f.PauseTask(&b, 40, 210, Follow::kNone, false);
	CHECK(f.Now(40).generation == 3);
}

void EmbersLeaveIsWrittenAtTheNextTickOnce() {
	Follow f;
	int a = 0;
	CHECK(!f.RequestLeave(0)); // no battle
	f.PauseTask(&a, 1, 1, Follow::kNone, false);
	CHECK(f.RequestLeave(1));
	CHECK(!f.RequestLeave(1)); // asked already
	const Follow::Tick tick = f.PauseTask(&a, 2, 2, Follow::kNone, false);
	CHECK(tick.decided == Follow::kMainMenu && !tick.selectAgain);
	CHECK(!f.Now(2).running && f.Now(2).leaving);
	// The game acts on it; the task may tick again on the way out: nothing more is written.
	CHECK(f.PauseTask(&a, 3, 3, Follow::kMainMenu, false).decided == Follow::kMainMenu);
	CHECK(!f.RequestLeave(3));
}

void CharacterSelectBecomesTheLeaveWithASelectRequest() {
	Follow f;
	int a = 0;
	f.PauseTask(&a, 1, 1, Follow::kNone, false);
	const Follow::Tick tick = f.PauseTask(&a, 2, 1, Follow::kCharaSelect, false);
	CHECK(tick.decided == Follow::kMainMenu && tick.selectAgain);
	CHECK(f.Now(2).leaving);
}

void ThePlayersOwnChoicesAreTheGames() {
	for (const int choice : {Follow::kMainMenu, Follow::kCustomize}) {
		Follow f;
		int a = 0;
		f.PauseTask(&a, 1, 1, Follow::kNone, false);
		const Follow::Tick tick = f.PauseTask(&a, 2, 1, choice, false);
		CHECK(tick.decided == choice && !tick.selectAgain);
		CHECK(!f.Now(2).running && f.Now(2).leaving);
		CHECK(!f.RequestLeave(2));
	}
}

TrainingLaunch Launch(DummyAction dummy) {
	TrainingLaunch launch;
	launch.dummyAction = dummy;
	return launch;
}

void AnArmedLaunchWaitsForTheMainMenuThenEntersOnce() {
	TrainingArm arm;
	CHECK(arm.Frame(0, true) == TrainingArm::Step::Idle);
	arm.Arm(Launch(DummyAction::Cpu), 100);
	CHECK(arm.Armed() && !arm.Skips());
	// The costume pass holds the Customize mode: the main menu is not in front yet.
	CHECK(arm.Frame(101, false) == TrainingArm::Step::Waiting);
	CHECK(arm.Frame(150, true) == TrainingArm::Step::Enter);
	arm.Entered(true);
	CHECK(arm.Frame(151, false) == TrainingArm::Step::Waiting); // entering: the main menu is on its way out
	// The mode made binds the launch; its first step's lookup skips, as often as it is asked, until the skip is taken.
	int mode = 0;
	arm.ModeMade(&mode);
	CHECK(arm.Skips() && arm.Skips() && arm.Armed());
	CHECK(arm.Frame(152, false) == TrainingArm::Step::Waiting);
	const std::optional<TrainingArm::Bound> bound = arm.Take();
	CHECK(bound && bound->mode == &mode && bound->launch.dummyAction == DummyAction::Cpu);
	// Filled: the step is asked again, and still skips; nothing more to fill; the main menu back ends it.
	CHECK(!arm.Armed() && arm.Skips() && !arm.Take());
	CHECK(arm.Frame(153, false) == TrainingArm::Step::Idle && arm.Skips());
	CHECK(arm.Frame(154, true) == TrainingArm::Step::Idle && !arm.Skips());
}

void AModeMadeWithNoLaunchIsTheGames() {
	TrainingArm arm;
	int mode = 0;
	arm.ModeMade(&mode);
	CHECK(!arm.Armed() && !arm.Skips() && !arm.Take());
	// A newer launch replaces one not yet handed over; a later mode is the one it binds to.
	arm.Arm(Launch(DummyAction::Stand), 0);
	arm.Arm(Launch(DummyAction::Crouch), 1);
	int other = 0;
	arm.ModeMade(&mode);
	arm.ModeMade(&other);
	const std::optional<TrainingArm::Bound> bound = arm.Take();
	CHECK(bound && bound->mode == &other && bound->launch.dummyAction == DummyAction::Crouch);
}

void AnArmedLaunchIsGivenUp() {
	TrainingArm late;
	late.Arm(TrainingLaunch{}, 0);
	CHECK(late.Frame(TrainingArm::kArmFrameEnds, false) == TrainingArm::Step::Waiting);
	CHECK(late.Frame(TrainingArm::kArmFrameEnds + 1, false) == TrainingArm::Step::GaveUp);
	CHECK(!late.Armed());
	TrainingArm refused;
	refused.Arm(TrainingLaunch{}, 0);
	CHECK(refused.Frame(1, true) == TrainingArm::Step::Enter);
	refused.Entered(false);
	CHECK(!refused.Armed());
	TrainingArm stayed; // MenuFlow gave the entry up: the main menu is in front again
	stayed.Arm(TrainingLaunch{}, 0);
	stayed.Frame(1, true);
	stayed.Entered(true);
	CHECK(stayed.Frame(700, true) == TrainingArm::Step::GaveUp);
	CHECK(!stayed.Armed());
	TrainingArm bound; // the mode was made, but the main menu came back before its first step
	bound.Arm(TrainingLaunch{}, 0);
	bound.Frame(1, true);
	bound.Entered(true);
	int mode = 0;
	bound.ModeMade(&mode);
	CHECK(bound.Frame(2, true) == TrainingArm::Step::GaveUp && !bound.Skips());
}

void TheDummysActionsAreNamed() {
	for (const DummyAction action : {DummyAction::Stand, DummyAction::Crouch, DummyAction::Jump, DummyAction::Cpu, DummyAction::Record,
			 DummyAction::Playback})
		CHECK(DummyActionNamed(Describe(action)) == action);
	CHECK(!DummyActionNamed("3") && !DummyActionNamed(""));
	CHECK(static_cast<int>(DummyAction::Cpu) == 3 && static_cast<int>(DummyAction::Playback) == 7);
}

} // namespace

int main() {
	TrainingIsEnteredByTheMainMenuAndIsNoEmberBattle();
	ATrainingEntryTheMainMenuNeverLeavesFails();
	TheLaunchIsCheckedAndOnePlayerHoldsSideOne();
	EachBattleIsAGenerationAndPausedBattlesDoNotStep();
	EmbersLeaveIsWrittenAtTheNextTickOnce();
	CharacterSelectBecomesTheLeaveWithASelectRequest();
	ThePlayersOwnChoicesAreTheGames();
	AnArmedLaunchWaitsForTheMainMenuThenEntersOnce();
	AModeMadeWithNoLaunchIsTheGames();
	AnArmedLaunchIsGivenUp();
	TheDummysActionsAreNamed();
	std::puts("training_mode_test: ok");
	return 0;
}
