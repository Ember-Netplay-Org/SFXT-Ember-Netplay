// Room to lobby (LobbyFlow.hxx, BUILD_PLAN FLOW): SFXT_AUTO_LOBBY, the main menu presses per cursor and their retry,
// the NetworkMode row swap, the host's Create and the guest's wait, Search and join, the lobby line, the ways back out,
// the host leaving its lobby, the main menu pad stages and the stage budgets.
#include <cstdint>
#include <string>
#include <vector>

#include "LobbyFlow.hxx"
#include "test_support.hxx"

using namespace sfxt::lobby;

namespace {

constexpr MenuView kIdle{true, true, false, 0};

bool HasNote(const std::vector<std::string>& notes, const std::string& part) {
	for (const std::string& n : notes)
		if (n.find(part) != std::string::npos) return true;
	return false;
}

// Main menu frames until a press comes out (at most limit frames); 0 when none did.
uint32_t NextPress(Flow& f, Cursor cursor, int limit = 200) {
	for (int i = 0; i < limit; ++i)
		if (uint32_t press = f.MainMenuFrame(true, true, false, cursor)) return press;
	return 0;
}

// A flow brought to the ONLINE BATTLE menu the way the game goes there.
Flow AtOnlineBattle(Role role) {
	Flow f;
	f.Arm(role, 1000);
	CHECK_EQ(NextPress(f, Cursor::OnlineItem), kConfirm);
	CHECK(f.OnFlowRow("MainMenu", "Transit", "Network", 2000) == nullptr);
	const Row* row = f.OnFlowRow("NetworkMode", "Launch", "Init", 2100);
	CHECK(row == &kOnlineBattleEntry);
	CHECK(f.stage() == Stage::Menu);
	return f;
}

MenuAction Settle(Flow& f, const MenuView& view, int polls, uint32_t now = 3000) {
	MenuAction last = MenuAction::None;
	for (int i = 0; i < polls; ++i)
		if (MenuAction a = f.OnMenuPoll(view, now); a != MenuAction::None) last = a;
	return last;
}

void Setting() {
	CHECK(Enabled(nullptr));
	CHECK(Enabled(""));
	CHECK(Enabled("1"));
	CHECK(!Enabled("0"));
	CHECK(IsLobbyOpenLine("lobby open"));
	CHECK(!IsLobbyOpenLine("lobby open "));
	CHECK(!IsLobbyOpenLine("bslots 1 1"));
	// The swap is the game's own invitation row (flow.emz NM_OnlineBattle,Launch,Init,OnlineBattle).
	CHECK_EQ(std::string(kOnlineBattleEntry.state), std::string("NM_OnlineBattle"));
	CHECK_EQ(std::string(kOnlineBattleEntry.kind), std::string("Launch"));
	CHECK_EQ(std::string(kOnlineBattleEntry.message), std::string("Init"));
}

void OffUntilArmed() {
	Flow f;
	CHECK(f.stage() == Stage::Off);
	CHECK_EQ(f.MainMenuFrame(true, true, false, Cursor::OnlineItem), 0u);
	CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 0) == nullptr); // nobody armed: the game's own row
	CHECK(f.OnMenuPoll(kIdle, 0) == MenuAction::None);
	f.Arm(Role::None, 0);
	CHECK(f.stage() == Stage::Off);
}

void WaitsForSeatOverlayAndMenu() {
	Flow f;
	f.Arm(Role::Host, 0);
	CHECK(f.stage() == Stage::WaitSeat);
	CHECK(!f.ClosesOverlay());
	for (int i = 0; i < 100; ++i) CHECK_EQ(f.MainMenuFrame(false, true, false, Cursor::OnlineItem), 0u);
	CHECK_EQ(f.MainMenuFrame(true, true, true, Cursor::OnlineItem), 0u); // seated, the overlay still open
	CHECK(f.stage() == Stage::MainMenu);
	CHECK(f.ClosesOverlay());
	for (int i = 0; i < 100; ++i) CHECK_EQ(f.MainMenuFrame(true, false, false, Cursor::OnlineItem), 0u); // sliding in
	CHECK_EQ(NextPress(f, Cursor::OnlineItem), kConfirm);
	CHECK(HasNote(f.TakeNotes(), "LIVE Battle (Confirm)"));
}

void PressesFromArcade() {
	Flow f;
	f.Arm(Role::Guest, 0);
	std::vector<uint32_t> presses;
	int frames = 0;
	for (; frames < 400 && presses.size() < 3; ++frames)
		if (uint32_t p = f.MainMenuFrame(true, true, false, Cursor::Arcade)) presses.push_back(p);
	CHECK_EQ(presses.size(), size_t{3});
	CHECK_EQ(presses[0], kDown);
	CHECK_EQ(presses[1], kDown);
	CHECK_EQ(presses[2], kConfirm);
	CHECK(frames >= 2 * kPressGapFrames); // spaced, not one frame each
}

void UnknownCursorLeavesThePick() {
	Flow f;
	f.Arm(Role::Host, 0);
	CHECK_EQ(NextPress(f, Cursor::Unknown, 500), 0u);
	CHECK(HasNote(f.TakeNotes(), "player's pick"));
	f.Tick(10 * kMainMenuMs); // no deadline on the player's own pick
	CHECK(f.stage() == Stage::MainMenu);
	// The player picks LIVE Battle, then Online Battle: the rest still runs.
	CHECK(f.OnFlowRow("MainMenu", "Transit", "Network", 1) == nullptr);
	CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 2) == &kOnlineBattleEntry);
	CHECK(Settle(f, kIdle, kSettlePolls) == MenuAction::Create);
}

void ConfirmRetriedOnceThenGivesUp() {
	Flow f;
	f.Arm(Role::Host, 0);
	CHECK_EQ(NextPress(f, Cursor::OnlineItem), kConfirm);
	CHECK_EQ(NextPress(f, Cursor::OnlineItem, kConfirmWaitFrames + kPressGapFrames + 5), kConfirm);
	CHECK(HasNote(f.TakeNotes(), "Confirm again"));
	CHECK_EQ(NextPress(f, Cursor::OnlineItem, kConfirmWaitFrames + kPressGapFrames + 5), 0u);
	CHECK(f.stage() == Stage::GaveUp);
	CHECK(!f.ClosesOverlay());
}

void SwapsEveryAskWhileOpening() {
	Flow f = AtOnlineBattle(Role::Host);
	CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 2200) == &kOnlineBattleEntry); // asked again: the same answer
	CHECK(f.OnFlowRow("OnlineBattle", "Launch", "Init", 2300) == nullptr);
	CHECK(f.OnFlowRow("MainMenu", "Transit", "Arcade", 2400) == nullptr);
}

void HostCreatesOnceSettled() {
	Flow f = AtOnlineBattle(Role::Host);
	CHECK(Settle(f, kIdle, kSettlePolls - 1) == MenuAction::None);
	MenuView busy = kIdle;
	busy.popupIdle = false;
	CHECK(Settle(f, busy, 1) == MenuAction::None); // a popup starts the settling over
	CHECK(Settle(f, kIdle, kSettlePolls - 1) == MenuAction::None);
	MenuView noWindow = kIdle;
	noWindow.windowReady = false;
	CHECK(Settle(f, noWindow, 5) == MenuAction::None);
	CHECK(f.OnMenuPoll(kIdle, 3000) == MenuAction::Create);
	CHECK(f.stage() == Stage::Issued);
	CHECK(Settle(f, kIdle, 500) == MenuAction::None); // once
	CHECK(!f.Announcing());
	CHECK(f.OnFlowRow("EndlessBattle", "Launch", "Init", 5000) == nullptr);
	CHECK(f.stage() == Stage::InLobby);
	CHECK(f.Announcing());
	CHECK(HasNote(f.TakeNotes(), "in the Endless lobby as host, 4.0 s"));
}

void GuestWaitsForTheHostThenJoins() {
	Flow f = AtOnlineBattle(Role::Guest);
	CHECK(Settle(f, kIdle, 3 * kSettlePolls) == MenuAction::None);
	CHECK(HasNote(f.TakeNotes(), "waiting for the room host's lobby"));
	f.OnLine(1, "lobby open"); // not the room host
	CHECK(Settle(f, kIdle, 2) == MenuAction::None);
	f.OnLine(kRoomHostSeat, "lobby open");
	CHECK(f.HostLobbyOpen());
	CHECK(f.OnMenuPoll(kIdle, 4000) == MenuAction::Search);
	CHECK(f.stage() == Stage::Issued);
	MenuView searching{false, true, false, 0};
	CHECK(Settle(f, searching, 100) == MenuAction::None);
	MenuView listed{true, true, true, 2};
	CHECK(Settle(f, listed, kResultSettlePolls - 1) == MenuAction::None);
	CHECK(f.OnMenuPoll(listed, 4500) == MenuAction::JoinFirst);
	CHECK(f.stage() == Stage::Joining);
	CHECK(HasNote(f.TakeNotes(), "joining result 1 of 2"));
	CHECK(f.OnFlowRow("EndlessBattle", "Launch", "Init", 6000) == nullptr);
	CHECK(f.stage() == Stage::InLobby);
	CHECK(!f.Announcing()); // only the room host says lobby open
}

void HostGoneForgetsItsLobby() {
	Flow f;
	f.OnLine(kRoomHostSeat, "lobby open");
	CHECK(f.HostLobbyOpen());
	f.OnMemberGone(2);
	CHECK(f.HostLobbyOpen());
	f.OnMemberGone(kRoomHostSeat);
	CHECK(!f.HostLobbyOpen());
	f.OnLine(kRoomHostSeat, "lobby open");
	f.Leave();
	CHECK(!f.HostLobbyOpen());
}

void BackOutGivesUp() {
	for (const char* state : {"OnlineBattle", "NetworkMode", "NM_OnlineBattle"}) {
		Flow f = AtOnlineBattle(Role::Host);
		f.OnFlowRow(state, "Transit", "Prev", 2500); // NET_0303's way out, or the player's Back
		CHECK(f.stage() == Stage::GaveUp);
		CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 2600) == nullptr); // no swap once given up
		CHECK(Settle(f, kIdle, 200) == MenuAction::None);
	}
}

// A flow in the Endless lobby, the way HostCreatesOnceSettled and GuestWaitsForTheHostThenJoins get there.
Flow InLobbyAs(Role role) {
	Flow f = AtOnlineBattle(role);
	if (role == Role::Guest) f.OnLine(kRoomHostSeat, "lobby open");
	CHECK(Settle(f, kIdle, kSettlePolls) == (role == Role::Host ? MenuAction::Create : MenuAction::Search));
	if (role == Role::Guest) CHECK(Settle(f, MenuView{true, true, true, 1}, kResultSettlePolls) == MenuAction::JoinFirst);
	CHECK(f.OnFlowRow("EndlessBattle", "Launch", "Init", 5000) == nullptr);
	CHECK(f.stage() == Stage::InLobby);
	f.TakeNotes();
	return f;
}

void HostLeavingItsLobbyStopsAnnouncing() {
	{
		Flow f = InLobbyAs(Role::Host);
		CHECK(f.Announcing());
		// The lobby's own rows (flow.emz EB_*: the lobby, a match and back) keep it open.
		CHECK(f.OnFlowRow("EB_Lobby", "Next", "EB_CharaSelect", 5100) == nullptr);
		CHECK(f.OnFlowRow("EB_Lobby", "Transit", "Versus", 5200) == nullptr);
		CHECK(f.OnFlowRow("EB_Battle", "Next", "EB_Lobby", 5300) == nullptr);
		CHECK(f.OnFlowRow("EndlessBattle", "Launch", "Init", 5400) == nullptr);
		CHECK(f.OnFlowRow("EndlessBattle", "Transit", "Next", 5500) == nullptr);
		CHECK(f.stage() == Stage::InLobby);
		CHECK(f.Announcing());
		// Back in ONLINE BATTLE: the lobby is gone.
		CHECK(f.OnFlowRow("OnlineBattle", "Launch", "Init", 6000) == nullptr);
		CHECK(f.stage() == Stage::LeftLobby);
		CHECK(!f.Announcing());
		CHECK(!f.Underway());
		CHECK(HasNote(f.TakeNotes(), "the host left the Endless lobby (OnlineBattle Launch Init)"));
		// Nothing more from it: no swap, no Create, no budget, and a new room arms it again.
		CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 6100) == nullptr);
		CHECK(Settle(f, kIdle, 200) == MenuAction::None);
		f.Tick(6000 + 10 * kGuestMenuMs);
		CHECK(f.stage() == Stage::LeftLobby);
		f.Arm(Role::Host, 7000);
		CHECK(f.stage() == Stage::WaitSeat);
	}
	// Every screen outside the lobby's subtree counts, whatever its row.
	for (const char* state : {"OnlineBattle", "OnlineBattleMenu", "NetworkMode", "NM_OnlineBattle", "NetworkMenu", "MainMenu"}) {
		Flow f = InLobbyAs(Role::Host);
		f.OnFlowRow(state, "Transit", "Prev", 6000);
		CHECK(f.stage() == Stage::LeftLobby);
		CHECK(!f.Announcing());
	}
	// The lobby's own Back ("Leave this lobby?" Yes: the test PC run's row).
	{
		Flow f = InLobbyAs(Role::Host);
		f.OnFlowRow("EndlessBattle", "Transit", "Prev", 6000);
		CHECK(f.stage() == Stage::LeftLobby);
		CHECK(!f.Announcing());
	}
	// A guest's flow stays where it is, and keeps what its host said.
	Flow guest = InLobbyAs(Role::Guest);
	CHECK(guest.OnFlowRow("OnlineBattle", "Launch", "Init", 6000) == nullptr);
	CHECK(guest.stage() == Stage::InLobby);
	CHECK(guest.HostLobbyOpen());
	CHECK(!guest.Announcing());
}

// ROOM-BATTLE: the lobby's own screen inside its subtree (the select, the versus and the battle are not it), and the
// lines that say so.
void LobbyScreen() {
	Flow f = InLobbyAs(Role::Guest);
	CHECK(f.OnLobbyScreen());
	CHECK_EQ(f.LobbyScreenSince(), 5000u);
	CHECK(f.OnFlowRow("EB_Lobby", "Transit", "Next", 5100) == nullptr);
	CHECK(!f.OnLobbyScreen());
	f.OnFlowRow("EB_CharaSelect", "Transit", "Next", 5200);
	f.OnFlowRow("EB_Versus", "Transit", "Next", 5300);
	CHECK(!f.OnLobbyScreen());
	f.OnFlowRow("EB_Battle", "Transit", "Next", 9000);
	CHECK(f.OnLobbyScreen());
	CHECK_EQ(f.LobbyScreenSince(), 9000u);
	f.OnFlowRow("EB_Lobby", "Transit", "Versus", 9100); // a watcher's way to the battle
	CHECK(!f.OnLobbyScreen());
	f.OnFlowRow("EB_Battle", "Transit", "Next", 9500);
	f.OnFlowRow("OnlineBattle", "Launch", "Init", 9600); // out of the lobby
	CHECK(!f.OnLobbyScreen());
	// B171: watchers dropped during the select; the game shows ID_DLG_NOB_0219 and opens its lobby again from Init.
	Flow thrown = InLobbyAs(Role::Host);
	thrown.OnFlowRow("EB_Lobby", "Transit", "Next", 5100);
	thrown.OnFlowRow("EB_CharaSelect", "Transit", "Next", 5200);
	CHECK(!thrown.OnLobbyScreen());
	thrown.OnFlowRow("EndlessBattle", "Launch", "Init", 7000);
	CHECK(thrown.OnLobbyScreen());
	CHECK_EQ(thrown.LobbyScreenSince(), 7000u);
	CHECK(thrown.stage() == Stage::InLobby);
	thrown.OnFlowRow("EndlessBattle", "Launch", "Init", 7500); // asked again while on it: the same since
	CHECK_EQ(thrown.LobbyScreenSince(), 7000u);
	thrown.OnFlowRow("EB_Lobby", "Transit", "Next", 8000);     // the next select: off it again
	CHECK(!thrown.OnLobbyScreen());
	Flow host = InLobbyAs(Role::Host);
	CHECK(host.OnLobbyScreen());
	host.OnFlowRow("EndlessBattle", "Transit", "Prev", 6000);
	CHECK(!host.OnLobbyScreen());
	Flow none;
	CHECK(!none.OnLobbyScreen());
	CHECK_EQ(LobbyPresenceOf("lobby here"), 1);
	CHECK_EQ(LobbyPresenceOf("lobby away"), 0);
	CHECK_EQ(LobbyPresenceOf("lobby open"), -1);
	CHECK_EQ(LobbyPresenceOf("lobby here "), -1);
}

void MainMenuPadStages() {
	Flow f;
	CHECK(!f.WantsMainMenuPad());
	CHECK(!f.Underway());
	f.Arm(Role::Host, 0);
	CHECK(f.WantsMainMenuPad()); // waiting for the seat
	CHECK(f.Underway());
	CHECK_EQ(f.MainMenuFrame(true, false, false, Cursor::OnlineItem), 0u);
	CHECK(f.stage() == Stage::MainMenu);
	CHECK(f.WantsMainMenuPad());
	CHECK(f.OnFlowRow("MainMenu", "Transit", "Network", 10) == nullptr);
	CHECK(!f.WantsMainMenuPad()); // on to LIVE Battle: the main menu's pads are the player's again
	CHECK(f.Underway());
	// The pad bits the presses use are the game's (MenuPad.hxx).
	CHECK_EQ(kConfirm, uint32_t{0x40});
	CHECK_EQ(kDown, uint32_t{0x2});
	CHECK_EQ(sfxt::menupad::kDpad & kDown, kDown);
	CHECK_EQ(sfxt::menupad::kDpad & kConfirm, 0u);
	// A message box's buttons for those bits, as its pad poll (C 0x9DFBC0) presses them: Confirm is button 2.
	using sfxt::menupad::BoxButton;
	CHECK_EQ(BoxButton(sfxt::menupad::kUp), 0);
	CHECK_EQ(BoxButton(kDown), 1);
	CHECK_EQ(BoxButton(kConfirm), 2);
	CHECK_EQ(BoxButton(sfxt::menupad::kBack), 3);
	CHECK_EQ(BoxButton(0x4), -1);
	CHECK_EQ(BoxButton(0x4000), -1);
}

void Budgets() {
	Flow seat;
	seat.Arm(Role::Host, 100);
	seat.Tick(100 + 3 * kSeatMs); // still booting: no main menu yet, no deadline
	CHECK(seat.stage() == Stage::WaitSeat);
	seat.Tick(100 + 3 * kSeatMs);
	CHECK_EQ(seat.MainMenuFrame(false, false, false, Cursor::Arcade), 0u); // the first main menu frame starts it
	seat.Tick(100 + 4 * kSeatMs);
	CHECK(seat.stage() == Stage::WaitSeat);
	seat.Tick(101 + 4 * kSeatMs);
	CHECK(seat.stage() == Stage::GaveUp);
	CHECK(HasNote(seat.TakeNotes(), "gave up at waiting for a seat"));
	CHECK(seat.GaveUpWhy().find("waiting for a seat: no progress in") == 0); // BETA3: the board's reason

	// BETA3: the hooks entry calls the game's create (or takes the invite) only from Direct, which comes only once this
	// machine is seated: then Ember's xlive has its XNADDR (Net::TitleXnAddr answers from the same seat), so the game's
	// session never starts on a pending address. Unseated frames keep it waiting, however many.
	Flow hooks;
	hooks.Arm(Role::Host, 100, Entry::Hooks);
	for (uint32_t t = 0; t < 50; ++t) CHECK_EQ(hooks.MainMenuFrame(false, true, false, Cursor::OnlineItem), 0u);
	CHECK(hooks.stage() == Stage::WaitSeat);
	hooks.MainMenuFrame(true, true, false, Cursor::OnlineItem);
	CHECK(hooks.stage() == Stage::Direct);
	Flow host = AtOnlineBattle(Role::Host); // Menu since 2100
	host.Tick(2101 + kHostMenuMs);
	CHECK(host.stage() == Stage::GaveUp);
	Flow guest = AtOnlineBattle(Role::Guest);
	guest.Tick(2101 + kHostMenuMs);
	CHECK(guest.stage() == Stage::Menu); // a guest waits longer for its host
	guest.Tick(2101 + kGuestMenuMs);
	CHECK(guest.stage() == Stage::GaveUp);
}

// UNLOCK: the main menu's budget starts when it first takes input; before that its notices run (one may wait for the
// player), and the flow answers them in the stages it owns the main menu's pads.
void MainMenuBudgetFromReady() {
	Flow f;
	f.Arm(Role::Host, 0);
	CHECK(f.AnswersNotices()); // from the title on (a room asked for at boot)
	CHECK_EQ(f.MainMenuFrame(true, false, false, Cursor::Arcade), 0u); // seated; the notices still run
	CHECK(f.stage() == Stage::MainMenu);
	CHECK(f.AnswersNotices());
	f.TakeNotes();
	f.Tick(kMainMenuMs - 1);
	CHECK(!HasNote(f.TakeNotes(), "takes no input"));
	f.Tick(kMainMenuMs); // one line once the wait is long, no deadline
	CHECK(HasNote(f.TakeNotes(), "lobby: the main menu takes no input after 30.0 s"));
	CHECK(f.stage() == Stage::MainMenu);
	f.Tick(10 * kMainMenuMs);
	CHECK(f.stage() == Stage::MainMenu); // no deadline before the main menu takes input
	CHECK(!HasNote(f.TakeNotes(), "takes no input")); // one note per stage
	CHECK_EQ(f.MainMenuFrame(true, true, false, Cursor::Arcade), kDown); // its first ready frame, at 10 * kMainMenuMs
	f.Tick(11 * kMainMenuMs);
	CHECK(f.stage() == Stage::MainMenu);
	f.Tick(11 * kMainMenuMs + 1);
	CHECK(f.stage() == Stage::GaveUp);
	CHECK(!f.AnswersNotices());
	// Once LIVE Battle is chosen the notices are the player's again.
	Flow g;
	g.Arm(Role::Guest, 0);
	CHECK_EQ(NextPress(g, Cursor::OnlineItem), kConfirm);
	CHECK(g.OnFlowRow("MainMenu", "Transit", "Network", 10) == nullptr);
	CHECK(!g.AnswersNotices());
}

void RearmAfterLeave() {
	Flow f = AtOnlineBattle(Role::Host);
	f.Arm(Role::Guest, 5000); // one at a time
	CHECK(f.role() == Role::Host);
	f.Leave();
	CHECK(f.stage() == Stage::Off);
	f.Arm(Role::Guest, 6000);
	CHECK(f.role() == Role::Guest);
	CHECK(f.stage() == Stage::WaitSeat);
}

} // namespace

int main() {
	Setting();
	OffUntilArmed();
	WaitsForSeatOverlayAndMenu();
	PressesFromArcade();
	UnknownCursorLeavesThePick();
	ConfirmRetriedOnceThenGivesUp();
	SwapsEveryAskWhileOpening();
	HostCreatesOnceSettled();
	GuestWaitsForTheHostThenJoins();
	HostGoneForgetsItsLobby();
	BackOutGivesUp();
	Budgets();
	RearmAfterLeave();
	HostLeavingItsLobbyStopsAnnouncing();
	MainMenuPadStages();
	MainMenuBudgetFromReady();
	LobbyScreen();
	std::puts("SfxtLobbyFlow: ok");
	return 0;
}
