// The game's Training mode under Ember (TrainingMode.hxx).
#include "TrainingMode.hxx"

#include <mutex>
#include <utility>

#include "CodePatch.hxx"
#include "FramePart.hxx"
#include "GameLog.hxx"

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

std::optional<TrainingRefusal> CheckTrainingLaunch(const TrainingLaunch& launch) {
	for (const LaunchTeam& team : launch.teams)
		if (!ValidFighter(team.point) || !ValidFighter(team.partner)) return TrainingRefusal::BadFighter;
	if (!ThreeLetters(launch.stage) || launch.floors.StartingFloor() < 0) return TrainingRefusal::BadStage;
	return std::nullopt;
}

// ---- the follow machine ----

TrainingFollow::Tick TrainingFollow::PauseTask(const void* battle, long frameEnd, long updates, int decided) {
	// Another battle event, or the same address after a gap (a battle ended and a new one was built there).
	if (battle != battle_ || frameEnd - lastTick_ > kStaleFrameEnds) {
		battle_ = battle;
		++generation_;
		leaveAsked_ = leaving_ = false;
		lastUpdates_ = updates;
	}
	stepped_ = updates != lastUpdates_;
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
	return view;
}

// ---- the arm ----

void TrainingArm::Arm(long frameEnd) {
	armed_ = true;
	entered_ = false;
	since_ = frameEnd;
}

TrainingArm::Step TrainingArm::Frame(long frameEnd, bool mainMenu) {
	if (!armed_) return Step::Idle;
	// Entered and back at the main menu: MenuFlow gave the entry up (it never left the main menu).
	if (entered_ ? mainMenu : frameEnd - since_ > kArmFrameEnds) {
		armed_ = false;
		return Step::GaveUp;
	}
	return !entered_ && mainMenu ? Step::Enter : Step::Waiting;
}

void TrainingArm::Entered(bool asked) {
	if (asked) entered_ = true;
	else armed_ = false;
}

void TrainingArm::Taken() {
	armed_ = false;
}

// ---- the hooks ----

namespace {

// TrainingMode::BattleEvent: its pause menu; PauseMenu::Menu: the decided choice (TrainingFollow's kinds).
constexpr std::size_t kBattleEventPauseMenu = 0xA0, kPauseDecided = 0x30;
// The Setting's first Training option, the dummy's action: its value word ({value, default, min, max}).
constexpr std::size_t kSettingDummyAction = 0x104;

struct Training {
	std::mutex lock;
	TrainingFollow follow;
	std::optional<TrainingLaunch> armed;
	TrainingArm arm;
	bool selectAgain = false;
	// The Training mode made last (ModeEvent's primary object), while an armed launch may still take it.
	void* mode = nullptr;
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
// list replaced (one human on side 1, the menu's device), then the four fighters, the stage and its BGM, and the VS
// screen's list.
void Fill(const Training& t, std::uint8_t* mode, const TrainingLaunch& launch) {
	{
		const fill::ForcedDevices devices(TrainingDeviceSlots(launch.device));
		reinterpret_cast<RequestCreateFn>(t.requestCreate)(mode);
	}
	void* request = fill::RequestOf(mode);
	std::uint8_t* setting = fill::SettingOf(mode);
	if (!request || !setting) {
		GameLog("training: Training's create-request made no Request: the game's own Training follows");
		return;
	}
	if (launch.dummyAction != TrainingLaunch::kGameDummy) *reinterpret_cast<int*>(setting + kSettingDummyAction) = launch.dummyAction;
	fill::CharaInfos info{};
	fill::WriteFighters(request, launch.teams, info);
	fill::WriteStage(request, setting, launch.stage, launch.floors);
	fill::WriteVersusCharas(mode, info, launch.teams);
	GameLog("training: request filled from the launch (%s/%s, dummy %s/%s, on %s floor %d%s, device %d)", launch.teams[0].point.code.data(),
		launch.teams[0].partner.code.data(), launch.teams[1].point.code.data(), launch.teams[1].partner.code.data(), launch.stage.data(),
		launch.floors.StartingFloor(), launch.floors.Change() ? " (floors change)" : "", launch.device);
}

// A Training mode is made: Ember notes it, for the first step's redirect to fill for an armed launch.
void* __stdcall ModeCtorDetour(void* memory) {
	Training& t = T();
	void* mode = reinterpret_cast<ModeCtorFn>(t.modeCtor)(memory);
	std::lock_guard<std::mutex> hold(t.lock);
	t.mode = mode && *static_cast<std::uintptr_t*>(mode) == t.modeVftable ? mode : nullptr;
	if (!t.mode) GameLog("training: a Training mode was made that is not the class the table names: Ember leaves it to the game");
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
		tick = t.follow.PauseTask(battleEvent, FrameEnds(), Frames().updates.load(std::memory_order_relaxed), decided);
		t.selectAgain = t.selectAgain || tick.selectAgain;
	}
	if (tick.decided != decided) {
		GameLog("training: the battle leaves for the main menu (%s), Terminal", tick.selectAgain ? "Character Select chosen: Ember's select" : "asked");
		decided = tick.decided;
	}
	return original(battleEvent, message);
}

// TrainingMode's first step, for an armed launch: the Request filled, then the stage select's Next row: the VS screen.
// The chara select state never starts (its Created handler's Transit Next shows the game's select).
std::optional<FlowRowName> SkipSelectScreens(const FlowRowName& asked) {
	if (asked.state != "TrainingMode" || asked.message != "Init") return std::nullopt;
	Training& t = T();
	std::optional<TrainingLaunch> launch;
	void* mode = nullptr;
	{
		// The main menu's SceneMgr may outlive the mode's first steps: the arm, not the screen, says the entry is Ember's.
		std::lock_guard<std::mutex> hold(t.lock);
		if (!t.arm.Armed() || !t.mode) return std::nullopt;
		launch = std::exchange(t.armed, std::nullopt);
		mode = std::exchange(t.mode, nullptr);
		t.arm.Taken();
	}
	Fill(t, static_cast<std::uint8_t*>(mode), *launch);
	GameLog("training: TrainingMode Init skips the select screens");
	return FlowRowName{"Next", "TrainingStageSelect", "Transit"};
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
	t.installed = AddFlowRedirect(&SkipSelectScreens);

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
	t.armed = launch;
	t.arm.Arm(FrameEnds());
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
	if (step == TrainingArm::Step::GaveUp) t.armed.reset();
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
