// The game's Training mode under Ember (TrainingMode.hxx).
#include "TrainingMode.hxx"

#include <mutex>
#include <utility>

#include "CodePatch.hxx"
#include "FramePart.hxx"
#include "GameLog.hxx"
#include "Setting.hxx"

namespace sfxt::game {

const char* Describe(TrainingRefusal refusal) {
	switch (refusal) {
	case TrainingRefusal::NotInstalled: return "Training launches are not installed in this build";
	case TrainingRefusal::BadFighter: return "a fighter is not one the game names";
	case TrainingRefusal::BadStage: return "the stage is not one the game names";
	case TrainingRefusal::NotEntered: return "the main menu did not take the entry";
	}
	return "?";
}

const char* Describe(DummyAction action) {
	switch (action) {
	case DummyAction::Stand: return "stand";
	case DummyAction::Crouch: return "crouch";
	case DummyAction::Jump: return "jump";
	case DummyAction::Cpu: return "cpu";
	case DummyAction::Record: return "record";
	case DummyAction::Playback: return "playback";
	}
	return "?";
}

std::optional<DummyAction> DummyActionNamed(std::string_view name) {
	for (const DummyAction action : {DummyAction::Stand, DummyAction::Crouch, DummyAction::Jump, DummyAction::Cpu, DummyAction::Record,
			 DummyAction::Playback})
		if (name == Describe(action)) return action;
	return std::nullopt;
}

std::optional<TrainingRefusal> CheckTrainingLaunch(const TrainingLaunch& launch) {
	return CheckCast<TrainingRefusal>(launch.teams, launch.stage, launch.floors);
}

// ---- the follow machine ----

TrainingFollow::Tick TrainingFollow::PauseTask(const void* battle, long frameEnd, long updates, int decided, bool menuOpen) {
	// Another battle event, or the same address after a gap (a battle ended and a new one was built there).
	if (battle != battle_ || frameEnd - lastTick_ > kStaleFrameEnds) {
		battle_ = battle;
		++generation_;
		leaveAsked_ = leaving_ = false;
		lastUpdates_ = updates;
	}
	// SFxT's Training battle goes on updating under its pause menu: a step is an update with the menu closed.
	stepped_ = updates != lastUpdates_ && !menuOpen;
	menuOpen_ = menuOpen;
	lastUpdates_ = updates;
	lastTick_ = frameEnd;
	Tick tick{decided, false};
	if (leaving_) return tick;
	if (decided == kCharaSelect) {
		tick.decided = kMainMenu;
		tick.selectAgain = true;
	} else if (decided == kNone && leaveAsked_) {
		tick.decided = kMainMenu;
	}
	leaving_ = tick.decided != kNone;
	return tick;
}

bool TrainingFollow::RequestLeave(long frameEnd) {
	if (!Now(frameEnd).running || leaveAsked_) return false;
	leaveAsked_ = true;
	return true;
}

TrainingFollow::View TrainingFollow::Now(long frameEnd) const {
	View view;
	const bool fresh = battle_ && frameEnd - lastTick_ <= kStaleFrameEnds;
	view.running = fresh && !leaving_;
	view.generation = generation_;
	view.stepped = view.running && stepped_;
	view.leaving = fresh && leaving_;
	view.menuOpen = fresh && menuOpen_;
	return view;
}

// ---- the arm ----

void TrainingArm::Arm(const TrainingLaunch& launch, long frameEnd) {
	state_ = Waiting{launch, frameEnd, false};
}

TrainingArm::Step TrainingArm::Frame(long frameEnd, bool mainMenu) {
	if (std::holds_alternative<Filled>(state_)) {
		if (mainMenu) state_ = std::monostate{};
		return Step::Idle;
	}
	if (std::holds_alternative<std::monostate>(state_)) return Step::Idle;
	// Entered (or bound) and back at the main menu: MenuFlow gave the entry up, or the mode never took the launch.
	const Waiting* waiting = std::get_if<Waiting>(&state_);
	const bool entered = !waiting || waiting->entered;
	if (entered ? mainMenu : frameEnd - waiting->since > kArmFrameEnds) {
		state_ = std::monostate{};
		return Step::GaveUp;
	}
	return !entered && mainMenu ? Step::Enter : Step::Waiting;
}

void TrainingArm::Entered(bool asked) {
	Waiting* waiting = std::get_if<Waiting>(&state_);
	if (!waiting) return;
	if (asked) waiting->entered = true;
	else state_ = std::monostate{};
}

void TrainingArm::ModeMade(void* mode) {
	if (Waiting* waiting = std::get_if<Waiting>(&state_)) state_ = Bound{waiting->launch, mode};
	else if (Bound* bound = std::get_if<Bound>(&state_)) bound->mode = mode;
	else state_ = std::monostate{}; // the player's own Training (or a mode after the filled one): the game's
}

bool TrainingArm::Skips() const {
	return std::holds_alternative<Bound>(state_) || std::holds_alternative<Filled>(state_);
}

std::optional<TrainingArm::Bound> TrainingArm::Take() {
	const Bound* bound = std::get_if<Bound>(&state_);
	if (!bound) return std::nullopt;
	Bound taken = *bound;
	state_ = Filled{taken.mode};
	return taken;
}

// ---- the hooks ----

namespace {

// TrainingMode::BattleEvent: its pause menu; PauseMenu::Menu: the decided choice (TrainingFollow's kinds), and its shown
// word, not 0 while the menu is open (Battle::Menu vf6 S 0x80D2F0 draws a menu while +0x14 is set and +0x18 is not;
// opening and closing it, run pz1: 0, 1 with the menu up, 0 once Back closed it; vf2 and vf12 clear it).
constexpr std::size_t kBattleEventPauseMenu = 0xA0, kPauseShown = 0x14, kPauseDecided = 0x30;

struct Training {
	std::mutex lock;
	TrainingFollow follow;
	TrainingArm arm;
	bool selectAgain = false;
	// The image's functions (each detoured target becomes its trampoline when HookSet commits).
	std::uintptr_t requestCreate = 0;
	void* modeCtor = nullptr;
	void* pauseTask = nullptr;
	std::uintptr_t modeVftable = 0;
	std::uintptr_t pauseMenuVftable = 0;
	bool installed = false;
	const HookSet* hooks = nullptr;
};
Training& T() {
	static Training training;
	return training;
}

using RequestCreateFn = void(__thiscall*)(void* mode);
using ModeCtorFn = void*(__stdcall*)(void* memory);
using TaskFn = int(__thiscall*)(void* battleEvent, int message);

int& IntAt(void* object, std::size_t offset) {
	return *reinterpret_cast<int*>(static_cast<std::uint8_t*>(object) + offset);
}

long FrameEnds() {
	return Frames().frameEnds.load(std::memory_order_relaxed);
}

// What Training's select screens would have made: the Request from Training's create-request with this machine's device
// list replaced (one human on side 1, the menu's device), the dummy's action, the cast (the four fighters, the stage and
// its BGM) and the VS screen's list.
void Fill(const Training& t, std::uint8_t* mode, const TrainingLaunch& launch) {
	{
		const fill::ForcedDevices devices(TrainingDeviceSlots(launch.device));
		reinterpret_cast<RequestCreateFn>(t.requestCreate)(mode);
	}
	const std::optional<fill::ModeRequest> made = fill::RequestMade(mode);
	if (!made) {
		GameLog("training: Training's create-request made no Request: the game's own Training follows");
		return;
	}
	if (launch.dummyAction) IntAt(made->setting, setting::kDummyAction) = static_cast<int>(*launch.dummyAction);
	fill::WriteVersusCharas(mode, fill::WriteCast(*made, launch.teams, launch.stage, launch.floors), launch.teams);
	GameLog("training: request filled from the launch (%s/%s, dummy %s/%s %s, on %s floor %d%s, device %d)", launch.teams[0].point.code.data(),
		launch.teams[0].partner.code.data(), launch.teams[1].point.code.data(), launch.teams[1].partner.code.data(),
		launch.dummyAction ? Describe(*launch.dummyAction) : "as the game has it", launch.stage.data(), launch.floors.StartingFloor(),
		launch.floors.Change() ? " (floors change)" : "", launch.device);
}

// A Training mode is made: an armed launch binds to it, for its first step to skip the select screens.
void* __stdcall ModeCtorDetour(void* memory) {
	Training& t = T();
	void* mode = reinterpret_cast<ModeCtorFn>(t.modeCtor)(memory);
	if (!mode || *static_cast<std::uintptr_t*>(mode) != t.modeVftable) {
		GameLog("training: a Training mode was made that is not the class the table names: Ember leaves it to the game");
		return mode;
	}
	std::lock_guard<std::mutex> hold(t.lock);
	t.arm.ModeMade(mode);
	return mode;
}

int __fastcall PauseTaskDetour(void* battleEvent, void*, int message) {
	Training& t = T();
	const auto original = reinterpret_cast<TaskFn>(t.pauseTask);
	void* pauseMenu = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(battleEvent) + kBattleEventPauseMenu);
	if (!pauseMenu || *static_cast<std::uintptr_t*>(pauseMenu) != t.pauseMenuVftable) return original(battleEvent, message);
	int& decided = IntAt(pauseMenu, kPauseDecided);
	TrainingFollow::Tick tick;
	{
		std::lock_guard<std::mutex> hold(t.lock);
		tick = t.follow.PauseTask(battleEvent, FrameEnds(), Frames().updates.load(std::memory_order_relaxed), decided,
			IntAt(pauseMenu, kPauseShown) != 0);
		t.selectAgain = t.selectAgain || tick.selectAgain;
	}
	if (tick.decided != decided) {
		GameLog("training: the battle leaves for the main menu (%s), Terminal", tick.selectAgain ? "Character Select chosen: Ember's select" : "asked");
		decided = tick.decided;
	}
	return original(battleEvent, message);
}

bool IsTrainingInit(const FlowRowName& asked) {
	return asked.state == "TrainingMode" && asked.message == "Init";
}

// TrainingMode's first step, for a bound launch: the stage select's Next row, the VS screen. The chara select state never
// starts (its Created handler's Transit Next shows the game's select). The main menu's SceneMgr may outlive the mode's
// first steps: the arm, not the screen, says the entry is Ember's.
std::optional<FlowRowName> SkipSelectScreens(const FlowRowName& asked) {
	if (!IsTrainingInit(asked)) return std::nullopt;
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	if (!t.arm.Skips()) return std::nullopt;
	return FlowRowName{"Next", "TrainingStageSelect", "Transit"};
}

// The skip taken: the bound launch's Request filled, before the VS screen reads it.
void FillSkipped(const FlowRowName& asked) {
	if (!IsTrainingInit(asked)) return;
	Training& t = T();
	std::optional<TrainingArm::Bound> bound;
	{
		std::lock_guard<std::mutex> hold(t.lock);
		bound = t.arm.Take();
	}
	if (!bound) return;
	Fill(t, static_cast<std::uint8_t*>(bound->mode), bound->launch);
	GameLog("training: TrainingMode Init skips the select screens");
}

} // namespace

void InstallTrainingMode(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	const auto& a = addresses.training;
	if (!a.requestCreate.Present() || !PatternMatchesAt(a.requestCreate.prologue, Resolve(a.requestCreate.va, image))) {
		GameLog("training: Training's create-request is not in place (%08zx): no Training launches", static_cast<std::size_t>(a.requestCreate.va));
		return;
	}
	if (!fill::Install(hooks, addresses, image)) return;
	Training& t = T();
	t.requestCreate = reinterpret_cast<std::uintptr_t>(Resolve(a.requestCreate.va, image));
	t.modeCtor = Resolve(a.modeCtor.va, image);
	t.modeVftable = reinterpret_cast<std::uintptr_t>(Resolve(a.modeEvent.va, image));
	t.pauseTask = Resolve(a.pauseTask.va, image);
	t.pauseMenuVftable = reinterpret_cast<std::uintptr_t>(Resolve(a.pauseMenu.va, image));
	t.hooks = &hooks;
	hooks.Attach(&t.modeCtor, reinterpret_cast<void*>(&ModeCtorDetour), "training.modeCtor", a.modeCtor.prologue);
	hooks.Attach(&t.pauseTask, reinterpret_cast<void*>(&PauseTaskDetour), "training.pauseTask", a.pauseTask.prologue);
	t.installed = AddFlowRedirect({&SkipSelectScreens, &FillSkipped});
}

bool TrainingLaunchAvailable() {
	const Training& t = T();
	return t.installed && t.hooks && t.hooks->Committed() && fill::Available();
}

std::optional<TrainingRefusal> ArmTraining(const TrainingLaunch& launch) {
	if (!TrainingLaunchAvailable()) return TrainingRefusal::NotInstalled;
	if (const std::optional<TrainingRefusal> refusal = CheckTrainingLaunch(launch)) return refusal;
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	t.arm.Arm(launch, FrameEnds());
	return std::nullopt;
}

TrainingArm::Step PumpTraining() {
	Training& t = T();
	TrainingArm::Step step;
	{
		std::lock_guard<std::mutex> hold(t.lock);
		step = t.arm.Frame(FrameEnds(), CurrentScreen() == Screen::MainMenu);
	}
	// MenuFlow's lock is its own: the entry is asked without this module's.
	const bool asked = step == TrainingArm::Step::Enter && !EnterTraining();
	std::lock_guard<std::mutex> hold(t.lock);
	if (step == TrainingArm::Step::Enter) {
		t.arm.Entered(asked);
		step = asked ? TrainingArm::Step::Waiting : TrainingArm::Step::GaveUp;
	}
	return step;
}

bool TrainingLaunchArmed() {
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	return t.arm.Armed();
}

TrainingFollow::View TrainingNow() {
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	return t.follow.Now(FrameEnds());
}

bool LeaveTraining() {
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	const bool asked = t.follow.RequestLeave(FrameEnds());
	GameLog("training: leave for the main menu %s", asked ? "asked" : "not asked (no Training battle runs, or it already leaves)");
	return asked;
}

bool TakeTrainingSelectAgain() {
	Training& t = T();
	std::lock_guard<std::mutex> hold(t.lock);
	return std::exchange(t.selectAgain, false);
}

} // namespace sfxt::game
