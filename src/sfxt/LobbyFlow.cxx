#include "LobbyFlow.hxx"

#include <cstdio>
#include <utility>

namespace sfxt::lobby {
namespace {

bool Row3(std::string_view state, std::string_view kind, std::string_view message, const char* s, const char* k, const char* m) {
	return state == s && kind == k && message == m;
}

// The ways back out of ONLINE BATTLE (flow.emz): its Prev, NetworkMode's (the LIVE BATTLE menu's Back, and where the
// game goes after "Disconnected from Games for Windows - LIVE"), and the invitation entry's.
bool LeavesOnlineBattle(std::string_view state, std::string_view kind, std::string_view message) {
	return kind == "Transit" && message == "Prev" && (state == "OnlineBattle" || state == "NetworkMode" || state == "NM_OnlineBattle");
}

// The lobby was left. `EndlessBattle Transit Prev` is the lobby's own way out ("Leave this lobby?" Yes, ID_DLG_NOB_0100;
// seen in the test PC run of 2026-11-09, `D:\sfxt-re\tmp\e2e-runs\20261109-flowfix\testpc\run2`). Any row of a screen
// on the way to the lobby counts too, none of them inside the lobby's subtree (EndlessBattle, EB_*): back in ONLINE
// BATTLE, or the network went down to LIVE BATTLE or the main menu (`NetworkMode Transit Prev`, `MainMenu ...`).
bool LeavesLobby(std::string_view state, std::string_view kind, std::string_view message) {
	if (Row3(state, kind, message, "EndlessBattle", "Transit", "Prev")) return true;
	return state == "OnlineBattle" || state == "OnlineBattleMenu" || state == "NetworkMode" || state == "NM_OnlineBattle" ||
	       state == "NetworkMenu" || state == "MainMenu";
}

const char* RoleName(Role role) { return role == Role::Host ? "host" : "guest"; }

std::string Seconds(uint32_t ms) {
	char text[24];
	std::snprintf(text, sizeof text, "%.1f s", ms / 1000.0);
	return text;
}

} // namespace

bool Enabled(const char* env) { return !env || std::string_view(env) != "0"; }

bool IsLobbyOpenLine(std::string_view text) { return text == kLobbyOpenLine; }

int LobbyPresenceOf(std::string_view text) { return text == kLobbyHereLine ? 1 : text == kLobbyAwayLine ? 0 : -1; }

const char* StageName(Stage stage) {
	switch (stage) {
	case Stage::Off: return "off";
	case Stage::WaitSeat: return "waiting for a seat";
	case Stage::Direct: return "direct entry";
	case Stage::MainMenu: return "main menu";
	case Stage::Network: return "LIVE Battle";
	case Stage::Menu: return "Online Battle menu";
	case Stage::Issued: return "create/search";
	case Stage::Joining: return "joining";
	case Stage::InLobby: return "lobby";
	case Stage::LeftLobby: return "left the lobby";
	case Stage::GaveUp: return "gave up";
	}
	return "?";
}

void Flow::Arm(Role role, uint32_t now, Entry entry) {
	now_ = now;
	if (role == Role::None || Underway()) return;
	gaveUpWhy_.clear();
	role_ = role;
	entry_ = entry;
	armedAt_ = now;
	ResetWalk();
	waitNoted_ = waitReadyNoted_ = mainMenuSeen_ = false;
	settle_ = 0;
	Go(Stage::WaitSeat, now, std::string("lobby: armed as ") + RoleName(role) + ": on to the Endless lobby once seated (entry " +
	                             (entry == Entry::Hooks ? "hooks" : "flow") + ")");
}

void Flow::WalkInstead(uint32_t now, const std::string& why) {
	if (stage_ != Stage::Direct) return;
	// As MainMenuFrame's first frame after the seat: the main menu's budget starts at its next ready frame.
	ResetWalk();
	entry_ = Entry::Walk;
	Go(Stage::MainMenu, now, "lobby: hooks: " + why + ": FLOW walks the menus instead");
}

void Flow::ResetWalk() {
	presses_.clear();
	planned_ = unknownNoted_ = menuReadySeen_ = false;
	gap_ = kPressGapFrames - 1;
	confirmWait_ = -1;
	confirmsLeft_ = kConfirmTries;
}

void Flow::Leave() {
	if (stage_ != Stage::Off) notes_.push_back(std::string("lobby: the room was left (") + StageName(stage_) + ")");
	role_ = Role::None;
	stage_ = Stage::Off;
	gaveUpWhy_.clear();
	hostLobbyOpen_ = onLobby_ = false;
	presses_.clear();
}

bool Flow::Underway() const {
	return stage_ != Stage::Off && stage_ != Stage::InLobby && stage_ != Stage::LeftLobby && stage_ != Stage::GaveUp;
}

void Flow::Go(Stage stage, uint32_t now, std::string note) {
	stage_ = stage;
	stageAt_ = now;
	settle_ = 0;
	waitReadyNoted_ = false;
	if (!note.empty()) notes_.push_back(std::move(note));
}

void Flow::GiveUp(uint32_t now, std::string why) {
	gaveUpWhy_ = std::string(StageName(stage_)) + ": " + why;
	Go(Stage::GaveUp, now, std::string("lobby: gave up at ") + StageName(stage_) + ": " + why);
	presses_.clear();
}

uint32_t Flow::MainMenuFrame(bool seated, bool menuReady, bool overlayOpen, Cursor cursor) {
	// The seat's budget counts from the first main menu frame: a slow boot (four games on one PC: 61.6 s to the main
	// menu in test PC run 20261109-2340-room-battle r9) is not the seat's wait.
	if (stage_ == Stage::WaitSeat && !mainMenuSeen_) {
		mainMenuSeen_ = true;
		stageAt_ = now_;
	}
	if (stage_ == Stage::WaitSeat && seated) {
		if (entry_ == Entry::Hooks) Go(Stage::Direct, now_, "lobby: seated; closing the room for the lobby (direct calls)");
		else Go(Stage::MainMenu, now_, "lobby: seated; closing the room for the lobby");
	}
	if (stage_ != Stage::MainMenu || overlayOpen || !menuReady) return 0;
	if (!menuReadySeen_) {
		menuReadySeen_ = true;
		stageAt_ = now_; // the main menu's budget starts here (Tick)
	}
	if (!planned_) {
		planned_ = true;
		switch (cursor) {
		case Cursor::OnlineItem:
			presses_ = {kConfirm};
			notes_.push_back("lobby: main menu: LIVE Battle (Confirm)");
			break;
		case Cursor::Arcade:
			presses_ = {kDown, kDown, kConfirm};
			notes_.push_back("lobby: main menu: LIVE Battle (Down, Down, Confirm from Arcade)");
			break;
		case Cursor::Unknown:
			unknownNoted_ = true;
			notes_.push_back("lobby: main menu: the cursor's item is not known, so LIVE Battle is the player's pick; "
			                 "the rest goes on by itself");
			return 0;
		}
	}
	if (confirmWait_ >= 0) {
		if (++confirmWait_ < kConfirmWaitFrames) return 0;
		confirmWait_ = -1;
		if (confirmsLeft_ <= 0) {
			GiveUp(now_, "LIVE Battle did not open");
			return 0;
		}
		presses_ = {kConfirm};
		notes_.push_back("lobby: main menu: LIVE Battle did not open, Confirm again");
	}
	if (presses_.empty() || ++gap_ < kPressGapFrames) return 0;
	gap_ = 0;
	const uint32_t press = presses_.front();
	presses_.erase(presses_.begin());
	if (press == kConfirm) {
		--confirmsLeft_;
		confirmWait_ = 0;
	}
	return press;
}

const Row* Flow::OnFlowRow(std::string_view state, std::string_view kind, std::string_view message, uint32_t now) {
	now_ = now;
	if (stage_ == Stage::MainMenu && Row3(state, kind, message, "MainMenu", "Transit", "Network")) {
		presses_.clear();
		confirmWait_ = -1;
		Go(Stage::Network, now, "lobby: LIVE Battle chosen");
		return nullptr;
	}
	// The player went through the LIVE BATTLE menu themselves (the cursor was not known, or a press raced theirs).
	if ((stage_ == Stage::MainMenu || stage_ == Stage::Network) && Row3(state, kind, message, "NetworkMenu", "Transit", "OnlineBattle")) {
		Go(Stage::Menu, now, "lobby: Online Battle chosen");
		return nullptr;
	}
	// Every lookup of this row while ONLINE BATTLE opens takes the same answer (a screen may ask again).
	if ((stage_ == Stage::Network || stage_ == Stage::Menu) && Row3(state, kind, message, "NetworkMode", "Launch", "Init")) {
		if (stage_ == Stage::Network) Go(Stage::Menu, now, "lobby: NetworkMode Init takes NM_OnlineBattle's row: the LIVE BATTLE menu is skipped");
		return &kOnlineBattleEntry;
	}
	// The lobby's own screen inside its subtree: left for the select or the versus, back after each battle.
	if (stage_ == Stage::InLobby) {
		if (state == "EB_Lobby" && kind == "Transit") onLobby_ = false;
		else if (Row3(state, kind, message, "EB_Battle", "Transit", "Next")) onLobby_ = true, lobbyAt_ = now;
		// B171: the game threw its lobby back to its start (members dropped during the select: ID_DLG_NOB_0219, then
		// the lobby's Launch Init): that is the lobby screen again. It is only ever the lobby's entry, never a step of
		// a select, a versus or a battle.
		else if (Row3(state, kind, message, "EndlessBattle", "Launch", "Init") && !onLobby_) onLobby_ = true, lobbyAt_ = now;
		else if (LeavesLobby(state, kind, message)) onLobby_ = false;
	}
	// The host left its lobby: it stops saying it is open (a guest's view of its own host is kept as it is).
	if (stage_ == Stage::InLobby && role_ == Role::Host && LeavesLobby(state, kind, message)) {
		Go(Stage::LeftLobby, now, std::string("lobby: the host left the Endless lobby (") + std::string(state) + " " + std::string(kind) +
		                              " " + std::string(message) + "): no more lobby open lines");
		return nullptr;
	}
	const bool lobbyBound = stage_ == Stage::Direct || stage_ == Stage::Menu || stage_ == Stage::Issued || stage_ == Stage::Joining;
	if (lobbyBound && Row3(state, kind, message, "EndlessBattle", "Launch", "Init")) {
		Go(Stage::InLobby, now, std::string("lobby: in the Endless lobby as ") + RoleName(role_) + ", " + Seconds(now - armedAt_) + " after the room");
		onLobby_ = true;
		lobbyAt_ = now;
		return nullptr;
	}
	if ((stage_ == Stage::Network || (lobbyBound && stage_ != Stage::Direct)) && LeavesOnlineBattle(state, kind, message))
		GiveUp(now, std::string("the flow went back (") + std::string(state) + " Transit Prev)");
	return nullptr;
}

MenuAction Flow::OnMenuPoll(const MenuView& view, uint32_t now) {
	now_ = now;
	// ONLINE BATTLE reached without our row (the player picked it while the cursor was not known).
	if (stage_ == Stage::MainMenu || stage_ == Stage::Network) Go(Stage::Menu, now, "lobby: in the Online Battle menu");
	switch (stage_) {
	case Stage::Menu: {
		settle_ = view.popupIdle ? settle_ + 1 : 0;
		if (settle_ < kSettlePolls || !view.windowReady) return MenuAction::None;
		if (role_ == Role::Host) {
			Go(Stage::Issued, now, "lobby: Online Battle menu: Create Endless lobby (the saved settings)");
			return MenuAction::Create;
		}
		if (!hostLobbyOpen_) {
			if (!waitNoted_) notes_.push_back("lobby: Online Battle menu: waiting for the room host's lobby");
			waitNoted_ = true;
			return MenuAction::None;
		}
		Go(Stage::Issued, now, "lobby: Online Battle menu: Search Endless (the saved settings)");
		return MenuAction::Search;
	}
	case Stage::Issued:
		if (role_ != Role::Guest) return MenuAction::None;
		settle_ = view.popupIdle && view.resultsListed && view.results > 0 ? settle_ + 1 : 0;
		if (settle_ < kResultSettlePolls) return MenuAction::None;
		Go(Stage::Joining, now, "lobby: Online Battle menu: joining result 1 of " + std::to_string(view.results));
		return MenuAction::JoinFirst;
	default: return MenuAction::None;
	}
}

void Flow::OnLine(int seat, std::string_view text) {
	if (seat != kRoomHostSeat || !IsLobbyOpenLine(text)) return;
	if (!hostLobbyOpen_ && role_ == Role::Guest) notes_.push_back("lobby: the room host's lobby is open");
	hostLobbyOpen_ = true;
}

void Flow::OnMemberGone(int seat) {
	if (seat == kRoomHostSeat) hostLobbyOpen_ = false;
}

void Flow::Tick(uint32_t now) {
	now_ = now;
	uint32_t budget = 0;
	switch (stage_) {
	case Stage::WaitSeat: budget = mainMenuSeen_ ? kSeatMs : 0; break;
	// Not before the main menu takes input (the title, the save, the notices; one may wait for the player), and not on a
	// player's own pick.
	case Stage::MainMenu: budget = unknownNoted_ || !menuReadySeen_ ? 0 : kMainMenuMs; break;
	case Stage::Network: budget = kNetworkMs; break;
	case Stage::Menu: budget = role_ == Role::Host ? kHostMenuMs : kGuestMenuMs; break;
	case Stage::Issued: budget = kIssuedMs; break;
	case Stage::Joining: budget = kJoiningMs; break;
	default: break;
	}
	// No deadline before the main menu takes input (NOTICES.md section 3), only one line saying the flow still waits.
	if (stage_ == Stage::MainMenu && !menuReadySeen_ && !waitReadyNoted_ && now - stageAt_ >= kMainMenuMs) {
		waitReadyNoted_ = true;
		notes_.push_back("lobby: the main menu takes no input after " + Seconds(kMainMenuMs) +
		                 " (a dialog left to the player, or no ready signal); no deadline");
	}
	if (budget && now - stageAt_ > budget) GiveUp(now, "no progress in " + Seconds(budget));
}

std::vector<std::string> Flow::TakeNotes() { return std::exchange(notes_, {}); }

} // namespace sfxt::lobby
