// MenuFlow's state machine (src/game/MenuFlow.hxx) without the game: typed refusals, the entry's steps, a battle's way
// out after its result and on request (twice, and while it loads), and Start's mask on the menu pads.

#include "game/MenuFlow.hxx"
#include "game/GameString.hxx"
#include "game/MenuPadHold.hxx"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

MenuFlowMachine AtMainMenu() {
	MenuFlowMachine m;
	m.MainMenuBuilt();
	CHECK(m.MainMenuTakesInput());
	CHECK(m.Now() == Screen::MainMenu);
	return m;
}

// The pad update that makes the entry's calls.
void SendSteps(MenuFlowMachine& m) {
	CHECK(m.PadFrame());
}

// The steps go out, the main menu goes, and the launched battle starts and ticks.
MenuFlowMachine InBattle() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	SendSteps(m);
	m.MainMenuGone();
	m.LaunchedBattleStarting();
	CHECK(m.Now() == Screen::BattleLoading);
	CHECK(!m.BattleTick(false, false));
	CHECK(m.Now() == Screen::BattleRunning);
	return m;
}

void TheMainMenuIsInFrontOnceItsNoticesAreDone() {
	MenuFlowMachine m;
	CHECK(m.Now() == Screen::Elsewhere);
	CHECK(!m.MainMenuTakesInput()); // a ready step with no main menu built
	m.MainMenuBuilt();
	CHECK(m.Now() == Screen::MainMenuLoading);
	CHECK(m.MainMenuTakesInput());
	CHECK(!m.MainMenuTakesInput()); // once per main menu
	CHECK(m.Now() == Screen::MainMenu);
	m.MainMenuGone();
	CHECK(m.Now() == Screen::Elsewhere);
}

void EnteringIsRefusedWithAReason() {
	MenuFlowMachine m;
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::NotAtMainMenu);
	m.MainMenuBuilt();
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::NotAtMainMenu); // its notices are still up
	m.MainMenuTakesInput();
	CHECK(m.RequestEnter(MenuEntry::Versus, false) == EnterRefusal::NoMenuListener);
	CHECK(m.Now() == Screen::MainMenu);
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	CHECK(m.Now() == Screen::EnteringVersus);
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::AlreadyEntering);
	CHECK(!m.EmberBattle());
}

void TheCallsGoOutOnTheFirstPadUpdate() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.PadFrame()); // nothing asked
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	int frame = 0, steps = 0;
	for (; frame < 200; ++frame)
		if (m.PadFrame()) {
			CHECK_EQ(frame, 0);
			++steps;
		}
	CHECK_EQ(steps, 1);
	// The Versus window's confirm: kind 8 (close), then kind 3, window 14, transit 2 ("Versus").
	CHECK_EQ(MenuFlowMachine::kVersusCalls.front().kind, 8);
	const MenuCall& last = MenuFlowMachine::kVersusCalls.back();
	CHECK_EQ(last.kind, 3);
	CHECK_EQ(last.value, 14);
	CHECK_EQ(last.transit, 2);
}

void AnEntryTheMainMenuNeverLeavesFails() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	for (int frame = 0; frame < MenuFlowMachine::kEnterTimeoutFrames + 2; ++frame) m.PadFrame();
	CHECK(m.Now() == Screen::MainMenu);
	CHECK(m.TakeEnterFailed());
	CHECK(!m.TakeEnterFailed());
	// Once the main menu has gone, the VS screen and the loading take as long as they take.
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	SendSteps(m);
	m.MainMenuGone();
	for (int frame = 0; frame < 3 * MenuFlowMachine::kEnterTimeoutFrames; ++frame) m.PadFrame();
	CHECK(m.Now() == Screen::EnteringVersus);
	CHECK(!m.TakeEnterFailed());
}

void AFinishedBattleLeavesWithItsResult() {
	MenuFlowMachine m = InBattle();
	CHECK(m.EmberBattle());
	CHECK(!m.BattleTick(false, false));
	CHECK(m.BattleTick(true, false) == LeaveReason::ResultFinal);
	CHECK(m.Now() == Screen::BattleFinished);
	CHECK(!m.BattleTick(true, false)); // written once; the game's task takes it from there
	CHECK(m.RequestLeave(LeaveReason::PeerLost) == LeaveAnswer::AlreadyLeaving);
	CHECK(m.EmberBattle());
	m.MainMenuBuilt();
	CHECK(!m.EmberBattle());
	CHECK(m.MainMenuTakesInput());
	CHECK(m.Now() == Screen::MainMenu);
	CHECK(m.LastLeave() == LeaveReason::ResultFinal);
}

void LeaveRequestedTwiceKeepsTheFirstReason() {
	MenuFlowMachine m = InBattle();
	CHECK(m.RequestLeave(LeaveReason::PeerLost) == LeaveAnswer::Pending);
	CHECK(m.RequestLeave(LeaveReason::Developer) == LeaveAnswer::AlreadyRequested);
	CHECK(m.BattleTick(false, false) == LeaveReason::PeerLost);
	CHECK(m.Now() == Screen::LeavingBattle);
	CHECK(m.RequestLeave(LeaveReason::Developer) == LeaveAnswer::AlreadyLeaving);
	CHECK(!m.BattleTick(true, false)); // its end after the leave was written changes nothing
	CHECK(m.LastLeave() == LeaveReason::PeerLost);
}

void LeaveDuringLoadingWaitsForTheFirstTick() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(m.RequestLeave(LeaveReason::Aborted) == LeaveAnswer::NoBattle);
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	CHECK(m.RequestLeave(LeaveReason::Aborted) == LeaveAnswer::Pending); // while the main menu goes to Versus
	SendSteps(m);
	m.MainMenuGone();
	m.LaunchedBattleStarting();
	CHECK(m.Now() == Screen::BattleLoading);
	CHECK(m.RequestLeave(LeaveReason::PeerLost) == LeaveAnswer::AlreadyRequested);
	CHECK(m.BattleTick(false, false) == LeaveReason::Aborted);
	CHECK(m.Now() == Screen::LeavingBattle);
}

void APauseItemChosenIsALeave() {
	MenuFlowMachine m = InBattle();
	CHECK(m.BattleTick(false, true) == LeaveReason::PauseChosen);
	CHECK(m.Now() == Screen::LeavingBattle);
}

void AMainMenuEndsWhateverWasUnderWay() {
	MenuFlowMachine m = InBattle();
	CHECK(m.RequestLeave(LeaveReason::Developer) == LeaveAnswer::Pending);
	m.MainMenuBuilt(); // the battle went another way: its pending leave goes with it
	m.MainMenuTakesInput();
	CHECK(!m.RequestEnter(MenuEntry::Versus, true));
	SendSteps(m);
	m.MainMenuGone();
	m.LaunchedBattleStarting();
	CHECK(!m.BattleTick(false, false));
	CHECK(m.Now() == Screen::BattleRunning);
}

// The redirects hand the game's row lookup names of any length: "VersusStageSelect" (17) is the select skip's.
void GameStringsKeepLongNames() {
	for (const char* name : {"Next", "Transit", "VersusStageSelect", "ExactlySixteen16"}) {
		const GameString s(name);
		CHECK_EQ(std::string(ViewOf(reinterpret_cast<const std::uint8_t*>(&s))), std::string(name));
	}
}

void NothingMovesWithoutTheHooks() {
	CHECK(EnterVersus() == EnterRefusal::NotInstalled);
	CHECK(RequestLeaveBattle(LeaveReason::Developer) == LeaveAnswer::NoBattle);
	CHECK(CurrentScreen() == Screen::Elsewhere);
	CHECK(!MainMenuInFront());
	// The pads pass untouched, Start included, outside an Ember battle.
	std::uint32_t pads[4 * 14];
	for (std::size_t i = 0; i < 4 * 14; ++i) pads[i] = 0x4040;
	MenuPadsUpdated(pads);
	for (const std::uint32_t word : pads) CHECK_EQ(word, 0x4040u);
	CHECK(!TakeStartPress());
}

// Pure fresh Start edge sampling: requires a connected pad (device >= 0) with Start in the pressed-this-frame word
// only; ignores disconnected pads, held, released, key-repeat and other buttons.
void FreshStartEdgeIgnoresDisconnectedHeldReleasedAndRepeat() {
	CHECK(!FreshStartPressed(nullptr));
	auto makePads = [] {
		std::array<std::uint32_t, kMenuPads * kMenuPadEntryWords> buf{};
		for (int pad = 0; pad < kMenuPads; ++pad)
			buf[static_cast<std::size_t>(pad) * kMenuPadEntryWords + kMenuPadDeviceWord] = static_cast<std::uint32_t>(-1);
		return buf;
	};
	auto entry = [](auto& buf, int pad) -> std::uint32_t* {
		return buf.data() + static_cast<std::size_t>(pad) * kMenuPadEntryWords;
	};

	// Disconnected pads never fire, even with every Start word set.
	{
		auto pads = makePads();
		for (int pad = 0; pad < kMenuPads; ++pad) {
			entry(pads, pad)[kMenuPadHeldWord] = kMenuPadStartButton;
			entry(pads, pad)[kMenuPadPressedWord] = kMenuPadStartButton;
			entry(pads, pad)[kMenuPadReleasedWord] = kMenuPadStartButton;
			entry(pads, pad)[kMenuPadRepeatWord] = kMenuPadStartButton;
		}
		CHECK(!FreshStartPressed(pads.data()));
	}
	// Connected pad: held, released, repeat and other pressed buttons do not count as a fresh Start press.
	{
		auto pads = makePads();
		entry(pads, 0)[kMenuPadDeviceWord] = 0u;
		entry(pads, 0)[kMenuPadHeldWord] = kMenuPadStartButton;
		CHECK(!FreshStartPressed(pads.data()));
		entry(pads, 0)[kMenuPadReleasedWord] = kMenuPadStartButton;
		CHECK(!FreshStartPressed(pads.data()));
		entry(pads, 0)[kMenuPadRepeatWord] = kMenuPadStartButton;
		CHECK(!FreshStartPressed(pads.data()));
		entry(pads, 0)[kMenuPadPressedWord] = ~kMenuPadStartButton;
		CHECK(!FreshStartPressed(pads.data()));
	}
	// Each connected pad slot fires on a fresh Start press in word 2.
	for (int pad = 0; pad < kMenuPads; ++pad) {
		auto pads = makePads();
		entry(pads, pad)[kMenuPadDeviceWord] = static_cast<std::uint32_t>(pad);
		entry(pads, pad)[kMenuPadPressedWord] = kMenuPadStartButton;
		CHECK(FreshStartPressed(pads.data()));
	}
	// Mixed pads: disconnected pressed + connected held/repeat stays false; adding a connected fresh press flips true.
	{
		auto pads = makePads();
		entry(pads, 0)[kMenuPadPressedWord] = kMenuPadStartButton; // device == -1
		entry(pads, 1)[kMenuPadDeviceWord] = 0u;
		entry(pads, 1)[kMenuPadHeldWord] = kMenuPadStartButton;
		entry(pads, 1)[kMenuPadRepeatWord] = kMenuPadStartButton;
		CHECK(!FreshStartPressed(pads.data()));
		entry(pads, 3)[kMenuPadDeviceWord] = 2u;
		entry(pads, 3)[kMenuPadPressedWord] = 0x40u | kMenuPadStartButton;
		CHECK(FreshStartPressed(pads.data()));
	}
}

} // namespace

// The Customize entry: the Customize window's confirm (transit 10), the mode up once the main menu goes, no battle, no
// leave; the next main menu ends it; a Versus entry is refused meanwhile.
void TheCustomizeModeIsEnteredAndLeftByTheMainMenu() {
	MenuFlowMachine m = AtMainMenu();
	CHECK(!m.RequestEnter(MenuEntry::Customize, true));
	CHECK(m.Now() == Screen::EnteringCustomize);
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::AlreadyEntering);
	const EnterCalls* calls = m.PadFrame();
	CHECK(calls == &MenuFlowMachine::kCustomizeCalls);
	CHECK_EQ(calls->front().kind, 8);
	CHECK_EQ(calls->back().kind, 3);
	CHECK_EQ(calls->back().value, 14);
	CHECK_EQ(calls->back().transit, 10);
	CHECK(!m.PadFrame());
	m.MainMenuGone();
	CHECK(m.Now() == Screen::Customizing);
	CHECK(!m.EmberBattle());
	CHECK(m.RequestLeave(LeaveReason::Developer) == LeaveAnswer::NoBattle);
	CHECK(m.RequestEnter(MenuEntry::Versus, true) == EnterRefusal::NotAtMainMenu);
	for (int frame = 0; frame < 2 * MenuFlowMachine::kEnterTimeoutFrames; ++frame) CHECK(!m.PadFrame());
	CHECK(!m.TakeEnterFailed());
	m.MainMenuBuilt();
	CHECK(m.Now() == Screen::MainMenuLoading);
	CHECK(m.MainMenuTakesInput());
	// A Customize entry the main menu never leaves fails as a Versus one does.
	CHECK(!m.RequestEnter(MenuEntry::Customize, true));
	for (int frame = 0; frame < MenuFlowMachine::kEnterTimeoutFrames + 2; ++frame) m.PadFrame();
	CHECK(m.Now() == Screen::MainMenu);
	CHECK(m.TakeEnterFailed());
}

int main() {
	TheCustomizeModeIsEnteredAndLeftByTheMainMenu();
	TheMainMenuIsInFrontOnceItsNoticesAreDone();
	EnteringIsRefusedWithAReason();
	TheCallsGoOutOnTheFirstPadUpdate();
	AnEntryTheMainMenuNeverLeavesFails();
	AFinishedBattleLeavesWithItsResult();
	LeaveRequestedTwiceKeepsTheFirstReason();
	LeaveDuringLoadingWaitsForTheFirstTick();
	APauseItemChosenIsALeave();
	AMainMenuEndsWhateverWasUnderWay();
	GameStringsKeepLongNames();
	NothingMovesWithoutTheHooks();
	FreshStartEdgeIgnoresDisconnectedHeldReleasedAndRepeat();
	std::puts("menu_flow_test: ok");
	return 0;
}
