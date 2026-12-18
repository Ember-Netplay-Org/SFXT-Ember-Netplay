// Where the game's menus are, entering Versus and leaving a battle (MenuFlow.hxx).
#include "MenuFlow.hxx"

#include <windows.h>

#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "GameLog.hxx"
#include "GameString.hxx"
#include "VersusRematch.hxx"
#include "MenuPadHold.hxx"

namespace sfxt::game {

const char* Describe(Screen screen) {
	switch (screen) {
	case Screen::Elsewhere: return "elsewhere";
	case Screen::MainMenuLoading: return "main menu (loading)";
	case Screen::MainMenu: return "main menu";
	case Screen::EnteringVersus: return "entering Versus";
	case Screen::EnteringCustomize: return "entering Customize";
	case Screen::Customizing: return "customizing";
	case Screen::EnteringTraining: return "entering Training";
	case Screen::Training: return "training";
	case Screen::BattleLoading: return "battle loading";
	case Screen::BattleRunning: return "battle running";
	case Screen::BattleFinished: return "battle finished";
	case Screen::LeavingBattle: return "leaving the battle";
	}
	return "?";
}

const char* Describe(EnterRefusal refusal) {
	switch (refusal) {
	case EnterRefusal::NotInstalled: return "the menu hooks are not in";
	case EnterRefusal::NotAtMainMenu: return "the main menu is not in front";
	case EnterRefusal::AlreadyEntering: return "an entry is under way";
	case EnterRefusal::NoMenuListener: return "the main menu has no mode listener yet";
	}
	return "?";
}

const MenuFlowMachine::Entry& MenuFlowMachine::EntryOf(MenuEntry entry) {
	static const Entry versus{Screen::EnteringVersus, &kVersusCalls, "Versus"};
	static const Entry training{Screen::EnteringTraining, &kTrainingCalls, "Training"};
	static const Entry customize{Screen::EnteringCustomize, &kCustomizeCalls, "Customize"};
	switch (entry) {
	case MenuEntry::Versus: return versus;
	case MenuEntry::Training: return training;
	case MenuEntry::Customize: return customize;
	}
	return versus;
}

const char* Describe(MenuEntry entry) {
	return MenuFlowMachine::EntryOf(entry).name;
}

const char* Describe(LeaveReason reason) {
	switch (reason) {
	case LeaveReason::ResultFinal: return "result final";
	case LeaveReason::PeerLost: return "peer lost";
	case LeaveReason::Aborted: return "aborted";
	case LeaveReason::PauseChosen: return "a pause item was chosen";
	case LeaveReason::LaunchFault: return "launch fault";
	case LeaveReason::Developer: return "developer";
	case LeaveReason::ReplayEnded: return "the replay ended";
	case LeaveReason::ReplayStopped: return "the player stopped the replay";
	}
	return "?";
}

const char* Describe(LeaveAnswer answer) {
	switch (answer) {
	case LeaveAnswer::Pending: return "pending";
	case LeaveAnswer::AlreadyRequested: return "already requested";
	case LeaveAnswer::AlreadyLeaving: return "already leaving";
	case LeaveAnswer::NoBattle: return "no Ember battle";
	}
	return "?";
}

// ---- The machine ----

bool MenuFlowMachine::EmberBattle() const {
	return screen_ == Screen::BattleLoading || screen_ == Screen::BattleRunning || screen_ == Screen::BattleFinished ||
	       screen_ == Screen::LeavingBattle;
}

// A main menu is built: whatever was before (a battle leaving, the title, an entry that never left) is over.
void MenuFlowMachine::MainMenuBuilt() {
	screen_ = Screen::MainMenuLoading;
	pendingLeave_.reset();
}

// The main menu's SceneMgr goes: an entry's way out of the main menu, or the player's own. Customize and Training are
// not Ember battles: each mode is up once the main menu is gone, until the next main menu is built.
void MenuFlowMachine::MainMenuGone() {
	if (screen_ == Screen::EnteringVersus) menuLeft_ = true;
	if (screen_ == Screen::EnteringCustomize) screen_ = Screen::Customizing;
	if (screen_ == Screen::EnteringTraining) screen_ = Screen::Training;
	if (screen_ == Screen::MainMenu || screen_ == Screen::MainMenuLoading) screen_ = Screen::Elsewhere;
}

bool MenuFlowMachine::MainMenuTakesInput() {
	if (screen_ != Screen::MainMenuLoading) return false;
	screen_ = Screen::MainMenu;
	return true;
}

std::optional<EnterRefusal> MenuFlowMachine::RequestEnter(MenuEntry entry, bool listener) {
	if (Entering(screen_)) return EnterRefusal::AlreadyEntering;
	if (screen_ != Screen::MainMenu) return EnterRefusal::NotAtMainMenu;
	if (!listener) return EnterRefusal::NoMenuListener;
	screen_ = EntryOf(entry).entering;
	entry_ = entry;
	enterFrame_ = 0;
	menuLeft_ = false;
	return std::nullopt;
}

const EnterCalls* MenuFlowMachine::PadFrame() {
	if (!Entering(screen_)) return nullptr;
	const int frame = enterFrame_++;
	if (frame == 0) return EntryOf(entry_).calls;
	// The calls are out; the main menu's SceneMgr goes once Versus starts (MainMenuGone leaves this state as it is: the
	// battle's own start moves it on). Still at the main menu this long after: the entry failed.
	if (!menuLeft_ && frame > kEnterTimeoutFrames) {
		screen_ = Screen::MainMenu;
		enterFailed_ = true;
	}
	return nullptr;
}

bool MenuFlowMachine::TakeEnterFailed() {
	const bool failed = enterFailed_;
	enterFailed_ = false;
	return failed;
}

void MenuFlowMachine::LaunchedBattleStarting() {
	screen_ = Screen::BattleLoading;
	lastLeave_.reset();
}

std::optional<LeaveReason> MenuFlowMachine::BattleTick(bool finished, bool pauseChoice) {
	if (screen_ == Screen::BattleLoading) screen_ = Screen::BattleRunning;
	if (screen_ != Screen::BattleRunning) return std::nullopt; // leaving: the game's own task takes it from here
	if (pauseChoice && !pendingLeave_) pendingLeave_ = LeaveReason::PauseChosen;
	if (pendingLeave_) {
		screen_ = Screen::LeavingBattle;
		lastLeave_ = pendingLeave_;
		pendingLeave_.reset();
		return lastLeave_;
	}
	if (!finished) return std::nullopt;
	screen_ = Screen::BattleFinished;
	lastLeave_ = LeaveReason::ResultFinal;
	return lastLeave_;
}

LeaveAnswer MenuFlowMachine::RequestLeave(LeaveReason reason) {
	if (screen_ == Screen::BattleFinished || screen_ == Screen::LeavingBattle) return LeaveAnswer::AlreadyLeaving;
	// Asked while the main menu is on its way to Versus: the battle leaves at its first tick.
	if (screen_ != Screen::EnteringVersus && screen_ != Screen::BattleLoading && screen_ != Screen::BattleRunning)
		return LeaveAnswer::NoBattle;
	if (pendingLeave_) return LeaveAnswer::AlreadyRequested;
	pendingLeave_ = reason;
	return LeaveAnswer::Pending;
}

// ---- The hooks ----

namespace {

// MainMenu::SceneMgr: the mode listener, whose vf0 takes a transit's name (OnMenu kind 3).
constexpr std::size_t kSceneMgrListener = 0x4C;
// VersusMode::BattleEvent: the battle (vf9 its end, vf19 its progress), the pause menu.
constexpr std::size_t kBattleEventBattle = 0x98, kBattleEventPauseMenu = 0xB0;
constexpr int kBattleProgressSlot = 19;
// PauseMenu::Menu: the decided choice (-1 none, 2 Main Menu: the UPDATE task's Terminal) and the chosen one awaiting its
// Yes/No box.
constexpr std::size_t kPauseDecided = 0x44, kPausePending = 0x48;
constexpr int kPauseMainMenu = 2, kPauseNone = -1;
// The progress the battle hands out (vf19, a shared_ptr): its two team records (vector at +0x74, 0x304 bytes each), each
// with its rounds won at +0x50 (FRaccie's TeamResults, mapped from his winner-stays matches on the time state).
constexpr std::size_t kProgressTeams = 0x74, kTeamRecord = 0x304, kTeamRoundsWon = 0x50;
// A pad entry's held, pressed and repeat words (MenuPadHold.hxx's layout).
template <class F> void EachButtonWord(std::uint32_t* entries, int pad, F&& f) {
	for (const std::size_t word : {kMenuPadHeldWord, kMenuPadPressedWord, kMenuPadRepeatWord})
		f(entries[static_cast<std::size_t>(pad) * kMenuPadEntryWords + word]);
}

// A pad entry's device word (-1: no device).
std::int32_t PadDevice(const std::uint32_t* entries, int pad) {
	return static_cast<std::int32_t>(entries[static_cast<std::size_t>(pad) * kMenuPadEntryWords + kMenuPadDeviceWord]);
}

struct Flow {
	std::mutex lock;
	MenuFlowMachine machine;
	const HookSet* hooks = nullptr; // committed: MenuFlow acts
	void* sceneMgr = nullptr;
	std::optional<BattleOutcome> outcome;
	void (*onMainMenu)() = nullptr;
	ResultHold resultHold = nullptr; // the room's WIN, while it holds the result for the rematch prompt
	std::vector<FlowRedirect> redirects; // added before the hooks commit, read only after
	std::string lastFlow;
	std::uint32_t press = 0; // PressMenuButton's, for the next pad update
	bool startPressed = false; // game thread, consumed once by the battle
	// The image's functions (each target becomes its trampoline when HookSet commits).
	void* sceneMgrCtor = nullptr;
	void* sceneMgrDtor = nullptr;
	void* flowRow = nullptr;
	void* updateTask = nullptr;
	void* pauseOpen = nullptr;
	void* onMenu = nullptr;
	std::uintptr_t pauseMenuVftable = 0;
};
Flow& F() {
	static Flow flow;
	return flow;
}
std::uintptr_t s_mainMenuReady; // the naked hook jumps through it

bool Committed(const Flow& f) {
	return f.hooks && f.hooks->Committed();
}

void* Word(void* object, std::size_t offset) {
	return *reinterpret_cast<void**>(static_cast<std::uint8_t*>(object) + offset);
}
int& IntAt(void* object, std::size_t offset) {
	return *reinterpret_cast<int*>(static_cast<std::uint8_t*>(object) + offset);
}
void* Slot(void* object, int slot) {
	return (*static_cast<void***>(object))[slot];
}

// An object's RTTI class name (complete object locator at vftable - 4, type descriptor +12, name +8).
const char* ClassOf(void* object) {
	const auto* locator = static_cast<const std::uint8_t*>(static_cast<void**>(*static_cast<void**>(object))[-1]);
	return reinterpret_cast<const char*>(*reinterpret_cast<const std::uint8_t* const*>(locator + 12) + 8);
}

// A shared_ptr the game handed out ({object, counts}): its use count goes, then, at zero, the object and its weak count.
void Release(void* counts) {
	if (!counts) return;
	auto* uses = reinterpret_cast<volatile long*>(static_cast<std::uint8_t*>(counts) + 4);
	if (InterlockedDecrement(uses)) return;
	reinterpret_cast<void(__thiscall*)(void*)>(Slot(counts, 1))(counts);
	auto* weak = reinterpret_cast<volatile long*>(static_cast<std::uint8_t*>(counts) + 8);
	if (!InterlockedDecrement(weak)) reinterpret_cast<void(__thiscall*)(void*, int)>(Slot(counts, 0))(counts, 1);
}

// The finished battle's result from its progress.
BattleOutcome ReadOutcome(void* battle) {
	void* progress[2] = {};
	reinterpret_cast<void(__thiscall*)(void*, void**)>(Slot(battle, kBattleProgressSlot))(battle, progress);
	BattleOutcome outcome;
	if (progress[0]) {
		auto* const* teams = reinterpret_cast<std::uint8_t* const*>(static_cast<std::uint8_t*>(progress[0]) + kProgressTeams);
		if (teams[0] && teams[1] - teams[0] == static_cast<std::ptrdiff_t>(2 * kTeamRecord)) {
			outcome.known = true;
			for (int side = 0; side < 2; ++side)
				outcome.roundsWon[side] = *reinterpret_cast<const int*>(teams[0] + side * kTeamRecord + kTeamRoundsWon);
			if (outcome.roundsWon[0] != outcome.roundsWon[1]) outcome.winnerSide = outcome.roundsWon[0] > outcome.roundsWon[1] ? 0 : 1;
		}
		// The progress has no vftable (the battle's own data): only the battle is named.
		GameLog("menu: battle %s, progress %p: %s, rounds won %d-%d", ClassOf(battle), progress[0],
			outcome.known ? "read" : "no two team records", outcome.roundsWon[0], outcome.roundsWon[1]);
	}
	Release(progress[1]);
	return outcome;
}

void* __stdcall SceneMgrCtorDetour(void* self, void* a2) {
	Flow& f = F();
	void* result = reinterpret_cast<void*(__stdcall*)(void*, void*)>(f.sceneMgrCtor)(self, a2);
	std::lock_guard<std::mutex> hold(f.lock);
	f.sceneMgr = self;
	f.machine.MainMenuBuilt();
	return result;
}

void* __fastcall SceneMgrDtorDetour(void* self, void*, unsigned flags) {
	Flow& f = F();
	{
		std::lock_guard<std::mutex> hold(f.lock);
		if (self == f.sceneMgr) {
			f.sceneMgr = nullptr;
			f.machine.MainMenuGone();
		}
	}
	return reinterpret_cast<void*(__thiscall*)(void*, unsigned)>(f.sceneMgrDtor)(self, flags);
}

void __cdecl MainMenuReady() {
	Flow& f = F();
	bool inFront;
	{
		std::lock_guard<std::mutex> hold(f.lock);
		inFront = f.machine.MainMenuTakesInput();
	}
	if (inFront && f.onMainMenu) f.onMainMenu();
}

// The main menu's "takes input" step (usercall: eax its event, kept for the game).
__declspec(naked) void MainMenuReadyDetour() {
	__asm {
		pushad
		pushfd
		call MainMenuReady
		popfd
		popad
		jmp dword ptr [s_mainMenuReady]
	}
}

using FlowRowFn = const void*(__fastcall*)(const void* message, void* map, const void* state, const void* kind);

// "flow: <state> <kind> <message>", once per new step (a screen that asks again for the same row logs once).
void LogFlow(Flow& f, const FlowRowName& row) {
	std::string line = std::string(row.state) + " " + std::string(row.kind) + " " + std::string(row.message);
	if (line == f.lastFlow) return;
	GameLog("flow: %s", line.c_str());
	f.lastFlow = std::move(line);
}

const void* __fastcall FlowRowDetour(const std::uint8_t* message, void* map, const std::uint8_t* state, const std::uint8_t* kind) {
	Flow& f = F();
	const auto lookup = reinterpret_cast<FlowRowFn>(f.flowRow);
	const FlowRowName asked{ViewOf(message), ViewOf(state), ViewOf(kind)};
	LogFlow(f, asked);
	for (const FlowRedirect& redirect : f.redirects) {
		const std::optional<FlowRowName> row = redirect.row(asked);
		if (!row) continue;
		const GameString taken[3] = {GameString(row->message), GameString(row->state), GameString(row->kind)};
		if (const void* found = lookup(&taken[0], map, &taken[1], &taken[2])) {
			if (redirect.taken) redirect.taken(asked);
			return found;
		}
		GameLog("flow: no row %.*s %.*s %.*s, the game's own is taken", static_cast<int>(row->state.size()), row->state.data(),
			static_cast<int>(row->kind.size()), row->kind.data(), static_cast<int>(row->message.size()), row->message.data());
	}
	return lookup(message, map, state, kind);
}

int __fastcall UpdateTaskDetour(void* battleEvent, void*, int a2) {
	Flow& f = F();
	const auto original = reinterpret_cast<int(__thiscall*)(void*, int)>(f.updateTask);
	void* pauseMenu = Word(battleEvent, kBattleEventPauseMenu);
	void* battle = Word(battleEvent, kBattleEventBattle);
	if (!pauseMenu || !battle || *static_cast<std::uintptr_t*>(pauseMenu) != f.pauseMenuVftable || !EmberBattleOn())
		return original(battleEvent, a2);
	const bool finished = BattleFinished(battle);
	// The WIN of a game that may go on in place: the room's battle holds it for the rematch prompt, which decides the
	// battle's own Restart or the leave (the prompt's frames). Read outside the lock: the answer is the room's, on the
	// game thread this task runs on.
	ResultHold hold = nullptr;
	{
		std::lock_guard<std::mutex> reading(f.lock);
		hold = f.resultHold;
	}
	const bool held = finished && hold && hold();
	const bool pauseChoice = IntAt(pauseMenu, kPausePending) != kPauseNone || IntAt(pauseMenu, kPauseDecided) != kPauseNone;
	std::optional<LeaveReason> leave;
	{
		std::lock_guard<std::mutex> writing(f.lock);
		leave = f.machine.BattleTick(finished && !held, pauseChoice);
	}
	// The prompt holds the WIN: the result menu is not opened and the battle does not leave.
	if (held && !leave) return 0;
	if (leave) {
		const BattleOutcome outcome = finished ? ReadOutcome(battle) : BattleOutcome{};
		{
			std::lock_guard<std::mutex> again(f.lock);
			f.outcome = outcome;
		}
		IntAt(pauseMenu, kPauseDecided) = kPauseMainMenu;
		GameLog("menu: the battle leaves for the main menu (%s%s), Terminal", Describe(*leave), finished ? ", it finished" : "");
	}
	return original(battleEvent, a2);
}

// The Versus pause menu's closed step (BattleAddresses.inc menu.pauseOpen): not run in an Ember battle, so the menu stays
// closed and no player's pause bit is set. Its Start also comes from any listed device and the system UI flag, which the
// menu pads' mask does not cover, and a pause stops this copy's battle while the others go on (EMBER-217, EMBER-219: a
// keyboard's Start held one copy 4 to 21 frames, its pause bit set at the mismatch). Only this step opens the menu, so the
// menu page it would tick stays idle.
int __stdcall PauseOpenDetour(void* pauseMenu) {
	if (EmberBattleOn()) return 0;
	return reinterpret_cast<int(__stdcall*)(void*)>(F().pauseOpen)(pauseMenu);
}

void CallOnMenu(Flow& f, const MenuCall& call) {
	GameLog("menu: SceneMgr::OnMenu(%d, %d, %d)", call.kind, call.value, call.transit);
	reinterpret_cast<void(__thiscall*)(void*, int, unsigned, unsigned)>(f.onMenu)(f.sceneMgr, call.kind, static_cast<unsigned>(call.value),
		static_cast<unsigned>(call.transit));
}

} // namespace

void InstallMenuFlow(HookSet& hooks, const BattleAddresses& a, void (*onMainMenu)(), const void* image) {
	Flow& f = F();
	f.hooks = &hooks;
	f.onMainMenu = onMainMenu;
	f.sceneMgrCtor = Resolve(a.menu.sceneMgrCtor.va, image);
	f.sceneMgrDtor = Resolve(a.menu.sceneMgrDtor.va, image);
	f.flowRow = Resolve(a.menu.flowRow.va, image);
	f.updateTask = Resolve(a.menu.battleUpdateTask.va, image);
	f.pauseOpen = Resolve(a.menu.pauseOpen.va, image);
	f.onMenu = Resolve(a.menu.sceneMgrOnMenu.va, image);
	f.pauseMenuVftable = reinterpret_cast<std::uintptr_t>(Resolve(a.menu.pauseMenu.va, image));
	s_mainMenuReady = reinterpret_cast<std::uintptr_t>(Resolve(a.menu.mainMenuReady.va, image));
	hooks.Attach(&f.sceneMgrCtor, reinterpret_cast<void*>(&SceneMgrCtorDetour), "menu.sceneMgrCtor", a.menu.sceneMgrCtor.prologue);
	hooks.Attach(&f.sceneMgrDtor, reinterpret_cast<void*>(&SceneMgrDtorDetour), "menu.sceneMgrDtor", a.menu.sceneMgrDtor.prologue);
	hooks.Attach(&f.flowRow, reinterpret_cast<void*>(&FlowRowDetour), "menu.flowRow", a.menu.flowRow.prologue);
	hooks.Attach(&f.updateTask, reinterpret_cast<void*>(&UpdateTaskDetour), "menu.battleUpdateTask", a.menu.battleUpdateTask.prologue);
	hooks.Attach(&f.pauseOpen, reinterpret_cast<void*>(&PauseOpenDetour), "menu.pauseOpen", a.menu.pauseOpen.prologue);
	hooks.Attach(reinterpret_cast<void**>(&s_mainMenuReady), reinterpret_cast<void*>(&MainMenuReadyDetour), "menu.mainMenuReady",
		a.menu.mainMenuReady.prologue);
}

bool AddFlowRedirect(FlowRedirect redirect) {
	Flow& f = F();
	if (!redirect.row || Committed(f)) return false;
	f.redirects.push_back(redirect);
	return true;
}

Screen CurrentScreen() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return f.machine.Now();
}

bool MainMenuInFront() {
	return CurrentScreen() == Screen::MainMenu;
}

bool EmberBattleOn() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return f.machine.EmberBattle();
}

namespace {

std::optional<EnterRefusal> Enter(MenuEntry entry) {
	Flow& f = F();
	if (!Committed(f)) return EnterRefusal::NotInstalled;
	std::lock_guard<std::mutex> hold(f.lock);
	const bool listener = f.sceneMgr && Word(f.sceneMgr, kSceneMgrListener);
	const std::optional<EnterRefusal> refusal = f.machine.RequestEnter(entry, listener);
	if (refusal) GameLog("menu: %s refused: %s", Describe(entry), Describe(*refusal));
	else GameLog("menu: entering %s from the main menu", Describe(entry));
	return refusal;
}

} // namespace

std::optional<EnterRefusal> EnterVersus() {
	return Enter(MenuEntry::Versus);
}

std::optional<EnterRefusal> EnterCustomize() {
	return Enter(MenuEntry::Customize);
}

std::optional<EnterRefusal> EnterTraining() {
	return Enter(MenuEntry::Training);
}

void PressMenuButton(std::uint32_t buttons) {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	f.press |= buttons;
}

bool TakeEnterFailed() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return f.machine.TakeEnterFailed();
}

LeaveAnswer RequestLeaveBattle(LeaveReason reason) {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	const LeaveAnswer answer = f.machine.RequestLeave(reason);
	GameLog("menu: leave the battle (%s): %s", Describe(reason), Describe(answer));
	return answer;
}

std::optional<BattleOutcome> LastOutcome() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return f.outcome;
}

std::optional<LeaveReason> LastLeave() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return f.machine.LastLeave();
}

void LaunchedBattleStarting() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	f.machine.LaunchedBattleStarting();
	f.outcome.reset();
	f.startPressed = false;
}

void SetResultHold(ResultHold holding) {
	Flow& f = F();
	std::lock_guard<std::mutex> writing(f.lock);
	f.resultHold = holding;
}

bool TakeStartPress() {
	Flow& f = F();
	std::lock_guard<std::mutex> hold(f.lock);
	return std::exchange(f.startPressed, false);
}

void MenuPadsUpdated(std::uint32_t* entries) {
	Flow& f = F();
	if (!Committed(f)) return;
	std::unique_lock<std::mutex> hold(f.lock);
	const bool entering = MenuFlowMachine::Entering(f.machine.Now());
	const EnterCalls* calls = f.machine.PadFrame();
	const bool listener = f.sceneMgr && Word(f.sceneMgr, kSceneMgrListener);
	const bool ember = f.machine.EmberBattle();
	// Only a new physical press, not the held or repeat words, and not a
	// menu action queued by Ember. Mask Start below even during a fight.
	if (f.machine.Now() == Screen::BattleRunning && FreshStartPressed(entries)) f.startPressed = true;
	const std::uint32_t press = std::exchange(f.press, 0u);
	if (entering && f.machine.Now() == Screen::MainMenu) GameLog("menu: the entry did not start: the main menu is still up");
	// On every pad with a device: the menus read the one the boot's Start made the controller.
	if (press)
		for (int pad = 0; pad < kMenuPads; ++pad)
			if (PadDevice(entries, pad) >= 0) EachButtonWord(entries, pad, [press](std::uint32_t& word) { word |= press; });
	// OnMenu may end the main menu's SceneMgr on the spot (its detour takes the lock): called without it.
	hold.unlock();
	if (calls && listener)
		for (const MenuCall& call : *calls) CallOnMenu(f, call);
	else if (calls) GameLog("menu: the main menu has no mode listener when an entry is made");
	// Start pauses Versus on this machine alone: in a netplay battle the other kept playing and the two never matched
	// again (a frozen checksum in a player's log). Held, pressed and repeat, for every reader of the menu pads; the pause
	// menu also takes Start from the device list, so its closed step does not run at all (PauseOpenDetour).
	if (!ember) return;
	for (int pad = 0; pad < kMenuPads; ++pad)
		EachButtonWord(entries, pad, [](std::uint32_t& word) { word &= ~kMenuPadStartButton; });
}

} // namespace sfxt::game
