// Room to lobby by direct calls (LobbyHooks.hxx, BUILD_PLAN HOOKS): SFXT_LOBBY, the host's create, its wait for the
// session's state 2 (from its reset state 0 only), the box closed with the launch, the launch and its row swap; the guest's wait for the host's
// lobby, the invite (asked again while xlive has no host session), the game taking it; every fallback to FLOW's walk
// while the main menu is still up and every give-up past it; Flow's Direct stage around it (the seat, the overlay, the
// lobby row, WalkInstead).
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "LobbyHooks.hxx"
#include "test_support.hxx"

using namespace sfxt::lobby;

namespace {

bool HasNote(const std::vector<std::string>& notes, const std::string& part) {
	for (const std::string& n : notes)
		if (n.find(part) != std::string::npos) return true;
	return false;
}

GameView MenuUp() {
	GameView v;
	v.mainMenuReady = v.rootKnown = v.sessionSystem = true;
	v.sessionState = 0; // the session's reset state: a create may go
	return v;
}

void Switch() {
	CHECK(EntryOf(nullptr) == Entry::Hooks);
	CHECK(EntryOf("") == Entry::Hooks);
	CHECK(EntryOf("hooks") == Entry::Hooks);
	CHECK(EntryOf("flow") == Entry::Walk);
	CHECK(EntryOf("FLOW") == Entry::Hooks); // exact, as the other switches
	CHECK_EQ(std::string(EntryName(Entry::Hooks)), std::string("hooks"));
	CHECK_EQ(std::string(EntryName(Entry::Walk)), std::string("flow"));
	// The swap is the invitation's own row on to the Endless lobby (flow.emz Invitation,Transit,EndlessBattle).
	CHECK_EQ(std::string(kEndlessEntry.state), std::string("Invitation"));
	CHECK_EQ(std::string(kEndlessEntry.kind), std::string("Transit"));
	CHECK_EQ(std::string(kEndlessEntry.message), std::string("EndlessBattle"));
}

// A host brought to the launch: create, state 2, launch.
Direct HostAtLaunch(uint32_t& now) {
	Direct d;
	d.Start(Role::Host, now);
	GameView v = MenuUp();
	CHECK(d.Frame(v, false, now) == Call::Create);
	CHECK(d.phase() == Direct::Phase::Creating);
	v.busy = true;
	v.sessionState = 1;
	for (int i = 0; i < 30; ++i) CHECK(d.Frame(v, false, now += 16) == Call::None);
	v.busy = false;
	v.sessionState = 2;
	CHECK(d.Frame(v, false, now += 16) == Call::None);
	CHECK(d.phase() == Direct::Phase::Created);
	CHECK(d.Frame(v, false, now += 16) == Call::Launch);
	CHECK(d.phase() == Direct::Phase::Launching);
	return d;
}

void HostCreatesThenLaunches() {
	uint32_t now = 1000;
	Direct d = HostAtLaunch(now);
	const std::vector<std::string> notes = d.TakeNotes();
	CHECK(HasNote(notes, "Create Endless"));
	CHECK(HasNote(notes, "session state 1 -> 2"));
	CHECK(HasNote(notes, "lobby state (2)"));
	CHECK(HasNote(notes, "root launch Invitation"));
	// The root's launch looks up (Game, Launch, Invitation): it takes the invitation's Transit row on to the lobby.
	CHECK(d.OnFlowRow("Game", "Launch", "Invitation", now += 16) == &kEndlessEntry);
	CHECK(d.phase() == Direct::Phase::Entering);
	CHECK(d.OnFlowRow("Game", "Launch", "Invitation", now += 16) == &kEndlessEntry); // asked again: the same
	CHECK(d.OnFlowRow("NM_EndlessBattle", "Launch", "Init", now += 16) == nullptr);   // the rest is the game's
	CHECK(d.Frame(MenuUp(), false, now += 16) == Call::None);
}

void HostWaitsForMenuAndIdleSession() {
	Direct d;
	uint32_t now = 0;
	d.Start(Role::Host, now);
	GameView v;
	for (int i = 0; i < 1000; ++i) CHECK(d.Frame(v, false, now += 100) == Call::None); // no deadline before the menu
	v = MenuUp();
	v.busy = true; // another session op runs (a partner's): not now
	for (int i = 0; i < 10; ++i) CHECK(d.Frame(v, false, now += 16) == Call::None);
	v.busy = false;
	CHECK(d.Frame(v, false, now += 16) == Call::Create);
	// Busy for good: FLOW walks after kCreateMs (the menu's own create would wait on it too, within its budgets).
	Direct b;
	b.Start(Role::Host, 0);
	v.busy = true;
	CHECK(b.Frame(v, false, 100) == Call::None);
	CHECK(b.Frame(v, false, 100 + kCreateMs) == Call::None);
	CHECK(b.Frame(v, false, 101 + kCreateMs) == Call::Fallback);
	CHECK(b.Why().find("stayed busy") != std::string::npos);
}

void HostFallsBackWithoutTheGamesObjects() {
	Direct d;
	uint32_t now = 0;
	d.Start(Role::Host, now);
	GameView v = MenuUp();
	v.rootKnown = false;
	CHECK(d.Frame(v, false, now) == Call::None);
	CHECK(d.Frame(v, false, now + kObjectsMs) == Call::None);
	CHECK(d.Frame(v, false, now + kObjectsMs + 1) == Call::Fallback);
	CHECK(d.Why().find("ProdGameRoot") != std::string::npos);
	CHECK(d.phase() == Direct::Phase::Failed);
	CHECK(d.Frame(v, false, now + kObjectsMs + 2) == Call::None); // handed out once
	CHECK(HasNote(d.TakeNotes(), "fallback at waiting for the main menu"));

	Direct s;
	s.Start(Role::Host, 0);
	v = MenuUp();
	v.sessionSystem = false;
	CHECK(s.Frame(v, false, kObjectsMs + 1) == Call::None); // the clock starts at the first ready frame
	CHECK(s.Frame(v, false, 2 * kObjectsMs + 2) == Call::Fallback);
	CHECK(s.Why().find("session system") != std::string::npos);
}

void HostCreateTimeouts() {
	// Not busy and never in state 2: FLOW walks to the menu's own Create.
	Direct d;
	d.Start(Role::Host, 0);
	GameView v = MenuUp();
	CHECK(d.Frame(v, false, 10) == Call::Create);
	v.sessionState = 0;
	CHECK(d.Frame(v, false, 10 + kCreateMs) == Call::None);
	CHECK(d.Frame(v, false, 11 + kCreateMs) == Call::Fallback);
	CHECK(d.Why().find("state 0") != std::string::npos);
	// Still busy: a second Create (the menu's) would be refused too: the rest is the player's.
	Direct b;
	b.Start(Role::Host, 0);
	v = MenuUp();
	CHECK(b.Frame(v, false, 10) == Call::Create);
	v.busy = true;
	CHECK(b.Frame(v, false, 11 + kCreateMs) == Call::GiveUp);
	// The game side could not make the call (no criteria, an object not as expected): a fallback on the next frame.
	Direct c;
	c.Start(Role::Host, 0);
	v = MenuUp();
	CHECK(c.Frame(v, false, 10) == Call::Create);
	c.CallFailed(Call::Create, "Game_XLive's vftable is not the expected one", 11);
	CHECK(c.Frame(v, false, 12) == Call::Fallback);
	CHECK(c.Why().find("create: Game_XLive") != std::string::npos);
}

void HostClosesAShownBoxWithTheLaunch() {
	// A box up when the session is ready: the launch goes in the same frame and closes it (App_InviteAccepted's way).
	Direct d;
	uint32_t now = 0;
	d.Start(Role::Host, now);
	GameView v = MenuUp();
	v.sessionState = 0;
	CHECK(d.Frame(v, false, now) == Call::Create);
	v.sessionState = 2;
	v.dialogShown = true;
	CHECK(d.Frame(v, false, now += 16) == Call::None); // Created
	CHECK(d.Frame(v, false, now += 16) == Call::Launch);
	CHECK(HasNote(d.TakeNotes(), "the shown box closed with it"));
}

void HostCreatesOnlyFromTheResetState() {
	// Already in a lobby session (2): no create, the launch goes.
	Direct d;
	d.Start(Role::Host, 0);
	GameView v = MenuUp();
	v.sessionState = 2;
	CHECK(d.Frame(v, false, 0) == Call::None);
	CHECK(d.phase() == Direct::Phase::Created);
	CHECK(d.Frame(v, false, 16) == Call::Launch);
	CHECK(HasNote(d.TakeNotes(), "already: no create"));
	// Another state (a battle loading, 3): waited for, then FLOW (its menu would not create either, but it can go back).
	Direct o;
	o.Start(Role::Host, 0);
	v.sessionState = 3;
	CHECK(o.Frame(v, false, 0) == Call::None);
	CHECK(o.Frame(v, false, kObjectsMs) == Call::None);
	CHECK(o.Frame(v, false, kObjectsMs + 1) == Call::Fallback);
	CHECK(o.Why().find("state 3") != std::string::npos);
}
void HostLaunchTimeouts() {
	uint32_t now = 0;
	Direct d = HostAtLaunch(now);
	// No Invitation row: the launch looks it up inside its own call, so the root has aborted the main menu anyway.
	CHECK(d.Frame(MenuUp(), false, now + kLaunchRowMs) == Call::None);
	CHECK(d.Frame(MenuUp(), false, now + kLaunchRowMs + 1) == Call::GiveUp);
	// Refused before the abort (no root, no row): the main menu is still up, FLOW walks.
	now = 0;
	Direct r = HostAtLaunch(now);
	r.CallFailed(Call::Launch, "the flow table has no Invitation Transit EndlessBattle row", now + 1);
	CHECK(r.Frame(MenuUp(), false, now + 2) == Call::Fallback);
	now = 0;
	Direct e = HostAtLaunch(now);
	CHECK(e.OnFlowRow("Game", "Launch", "Invitation", now) == &kEndlessEntry);
	// Past the row the main menu is gone: no walk from there.
	CHECK(e.Frame(GameView{}, false, now + kEnterMs + 1) == Call::GiveUp);
	now = 0;
	Direct f = HostAtLaunch(now);
	CHECK(f.OnFlowRow("Game", "Launch", "Invitation", now) == &kEndlessEntry);
	f.CallFailed(Call::Launch, "something", now + 1);
	CHECK(f.Frame(GameView{}, false, now + 2) == Call::GiveUp);
}

void GuestWaitsForTheHostsLobby() {
	Direct d;
	uint32_t now = 0;
	d.Start(Role::Guest, now);
	GameView v = MenuUp();
	for (int i = 0; i < 100; ++i) CHECK(d.Frame(v, false, now += 16) == Call::None);
	CHECK(HasNote(d.TakeNotes(), "waiting for the room host's lobby"));
	CHECK(d.Frame(v, true, now += 16) == Call::Invite);
	CHECK(d.phase() == Direct::Phase::Inviting);
	CHECK(d.Frame(v, true, now += 16) == Call::None); // the answer first
	d.OnInvite(kInvitePosted, now);
	CHECK(d.phase() == Direct::Phase::Invited);
	CHECK(HasNote(d.TakeNotes(), "xlive posted the room host's invite"));
	// The game's invite handler launches the invitation; it searches, joins and goes on to the lobby itself.
	CHECK(d.OnFlowRow("Game", "Launch", "Invitation", now += 16) == nullptr);
	CHECK(d.phase() == Direct::Phase::Joining);
	CHECK(d.OnFlowRow("Invitation", "Transit", "EndlessBattle", now += 16) == nullptr);
	CHECK(d.Frame(GameView{}, true, now += 16) == Call::None);
	// The host's lobby never opens: given up after kGuestMenuMs (an older host, I8 mixed builds).
	Direct w;
	w.Start(Role::Guest, 0);
	CHECK(w.Frame(v, false, 1) == Call::None);
	CHECK(w.Frame(v, false, 1 + kGuestMenuMs + 1) == Call::GiveUp);
}

void GuestAsksAgainUntilXliveHasTheSession() {
	Direct d;
	uint32_t now = 0;
	d.Start(Role::Guest, now);
	GameView v = MenuUp();
	CHECK(d.Frame(v, true, now) == Call::Invite);
	d.OnInvite(kInviteNotYet, now);
	CHECK(d.Frame(v, true, now += kInviteRetryMs - 1) == Call::None);
	CHECK(d.Frame(v, true, now += 1) == Call::Invite);
	d.OnInvite(kInviteNotYet, now);
	CHECK(HasNote(d.TakeNotes(), "asking again"));
	CHECK(d.Frame(v, true, now += kInviteRetryMs) == Call::Invite);
	d.OnInvite(kInvitePosted, now);
	CHECK(d.phase() == Direct::Phase::Invited);
	// Never: falls back to FLOW (whose Search waits for the record, XLIVE_API §6.2).
	Direct n;
	n.Start(Role::Guest, 0);
	CHECK(n.Frame(v, true, 0) == Call::Invite);
	n.OnInvite(kInviteNotYet, 0);
	uint32_t t = kInviteRetryMs;
	Call last = Call::None;
	for (; t <= kInviteMs + kInviteRetryMs && last != Call::Fallback; t += kInviteRetryMs) {
		last = n.Frame(v, true, t);
		if (last == Call::Invite) n.OnInvite(kInviteNotYet, t);
	}
	CHECK(last == Call::Fallback);
	CHECK(n.Why().find("no session of the room host") != std::string::npos);
}

void GuestFallbacks() {
	GameView v = MenuUp();
	for (int answer : {kInviteNever, kInviteMissing}) {
		Direct d;
		d.Start(Role::Guest, 0);
		CHECK(d.Frame(v, true, 0) == Call::Invite);
		d.OnInvite(answer, 1);
		CHECK(d.Frame(v, true, 2) == Call::Fallback);
		CHECK(d.Why().find(answer == kInviteMissing ? "EmberNet_AcceptRoomInvite" : "cannot invite") != std::string::npos);
	}
	// Posted, but the game never launches the invitation.
	Direct t;
	t.Start(Role::Guest, 0);
	CHECK(t.Frame(v, true, 0) == Call::Invite);
	t.OnInvite(kInvitePosted, 0);
	CHECK(t.Frame(v, true, kInviteTakenMs) == Call::None);
	CHECK(t.Frame(v, true, kInviteTakenMs + 1) == Call::Fallback);
	// The invitation fails and goes back to the main menu: FLOW walks from there.
	Direct b;
	b.Start(Role::Guest, 0);
	CHECK(b.Frame(v, true, 0) == Call::Invite);
	b.OnInvite(kInvitePosted, 0);
	CHECK(b.OnFlowRow("Game", "Launch", "Invitation", 10) == nullptr);
	CHECK(b.OnFlowRow("Invitation", "Transit", "MainMenuBackToTop", 20) == nullptr);
	CHECK(b.Frame(GameView{}, true, 30) == Call::Fallback);
	CHECK(b.Why().find("back to the main menu") != std::string::npos);
	// Joining too long: past the main menu, given up.
	Direct j;
	j.Start(Role::Guest, 0);
	CHECK(j.Frame(v, true, 0) == Call::Invite);
	j.OnInvite(kInvitePosted, 0);
	CHECK(j.OnFlowRow("Game", "Launch", "Invitation", 10) == nullptr);
	CHECK(j.Frame(GameView{}, true, 10 + kJoinMs + 1) == Call::GiveUp);
	// A guest never swaps a row.
	CHECK(j.OnFlowRow("Game", "Launch", "Invitation", 20) == nullptr);
}

void StopAndRestart() {
	Direct d;
	CHECK(!d.Running());
	CHECK(d.Frame(MenuUp(), true, 0) == Call::None);
	CHECK(d.OnFlowRow("Game", "Launch", "Invitation", 0) == nullptr);
	d.Start(Role::Host, 0);
	CHECK(d.Running());
	d.Stop();
	CHECK(!d.Running());
	CHECK(d.Frame(MenuUp(), true, 1) == Call::None);
	d.Start(Role::Guest, 2);
	CHECK(d.phase() == Direct::Phase::WaitHost);
}

// Flow's side: armed with Entry::Hooks, the seat leads to Direct (not the presses), the overlay closes, the notices are
// answered, the lobby's row ends it; WalkInstead hands the main menu to FLOW's presses.
void FlowDirectStage() {
	Flow f;
	f.Arm(Role::Host, 0, Entry::Hooks);
	CHECK(HasNote(f.TakeNotes(), "(entry hooks)"));
	CHECK_EQ(f.MainMenuFrame(true, true, false, Cursor::OnlineItem), 0u);
	CHECK(f.stage() == Stage::Direct);
	CHECK(f.ClosesOverlay());
	CHECK(f.WantsMainMenuPad());
	CHECK(f.AnswersNotices());
	CHECK(f.Underway());
	for (int i = 0; i < 200; ++i) CHECK_EQ(f.MainMenuFrame(true, true, false, Cursor::OnlineItem), 0u); // no presses
	f.Tick(10 * kSeatMs); // the Direct stage keeps its own budgets
	CHECK(f.stage() == Stage::Direct);
	CHECK(f.OnFlowRow("Game", "Launch", "Invitation", 1) == nullptr);   // the Direct's swap, not Flow's
	CHECK(f.OnFlowRow("NetworkMode", "Launch", "Init", 2) == nullptr);  // not walking: no NetworkMode swap
	CHECK(f.stage() == Stage::Direct);
	CHECK(f.OnFlowRow("EndlessBattle", "Launch", "Init", 3) == nullptr);
	CHECK(f.stage() == Stage::InLobby);
	CHECK(f.OnLobbyScreen());
	CHECK(f.Announcing());
	CHECK(HasNote(f.TakeNotes(), "in the Endless lobby as host"));

	Flow w;
	w.Arm(Role::Guest, 0, Entry::Hooks);
	CHECK_EQ(w.MainMenuFrame(true, true, false, Cursor::Arcade), 0u);
	w.WalkInstead(5, "fallback at inviting: why");
	CHECK(w.stage() == Stage::MainMenu);
	CHECK(w.entry() == Entry::Walk);
	CHECK(HasNote(w.TakeNotes(), "FLOW walks the menus instead"));
	uint32_t press = 0;
	for (int i = 0; i < 200 && !press; ++i) press = w.MainMenuFrame(true, true, false, Cursor::Arcade);
	CHECK_EQ(press, kDown);
	w.WalkInstead(6, "again"); // only from Direct
	CHECK(w.stage() == Stage::MainMenu);

	Flow walk;
	walk.Arm(Role::Host, 0); // the default: FLOW's walk
	CHECK(walk.entry() == Entry::Walk);
	walk.MainMenuFrame(true, false, false, Cursor::OnlineItem);
	CHECK(walk.stage() == Stage::MainMenu);
}


// The create criteria as C 0xA864D0 builds them from the window's settings (the save's +0x7C when nothing changed).
void CriteriaFromSettings() {
	uint8_t raw[kCreateSettingsSize] = {};
	auto put16 = [&](size_t at, uint16_t v) { raw[at] = static_cast<uint8_t>(v), raw[at + 1] = static_cast<uint8_t>(v >> 8); };
	put16(0x00, 6); // w0: members
	put16(0x02, 2); // w1 -> [3] 1
	put16(0x04, 3); // w2 -> [2] 2
	put16(0x06, 1); // w3 == 1 -> [4] 0
	put16(0x08, 1); // w4: private
	put16(0x0A, 7); // w5 -> [15]
	put16(0x0C, 0); // w6 == 0: one member less, [14] 0
	raw[0x0E] = 0x11;
	raw[0x0F] = 0x22;
	put16(0x30, 4); // range 4 -> [7..10] 0,0,0,0
	const CreateSettings s = CreateSettingsOf(raw, 26);
	CHECK_EQ(s.w[0], uint16_t{6});
	CHECK_EQ(s.range, uint16_t{4});
	std::array<uint32_t, kCriteriaDwords> c = EndlessCriteria(s, false);
	const uint32_t want[kCriteriaDwords] = {0, 1, 2, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 7, 0x22, 0x11, 26, 5, 1};
	for (size_t i = 0; i < kCriteriaDwords; ++i) CHECK_EQ(c[i], want[i]);
	// Partnered: one private slot more; w6 set: the full member count and [14] 1; out-of-range choices and range.
	put16(0x0C, 1);
	put16(0x02, 0);
	put16(0x04, 9);
	put16(0x06, 0);
	for (uint16_t range : {0, 1, 2, 3, 5}) {
		put16(0x30, range);
		c = EndlessCriteria(CreateSettingsOf(raw, -1), true);
		CHECK_EQ(c[19], 6u);
		CHECK_EQ(c[20], 2u);
		CHECK_EQ(c[14], 1u);
		CHECK_EQ(c[2], 3u);
		CHECK_EQ(c[3], 4u);
		CHECK_EQ(c[4], 1u);
		CHECK_EQ(c[18], 0xFFFFFFFFu);
		const uint32_t r7 = range <= 3 ? 1 : 2, r8 = range <= 2 ? 1 : range <= 4 ? 0 : 2, r9 = range <= 1 ? 1 : range <= 4 ? 0 : 2,
		               r10 = range == 0 ? 1 : range <= 4 ? 0 : 2;
		CHECK_EQ(c[7], r7);
		CHECK_EQ(c[8], r8);
		CHECK_EQ(c[9], r9);
		CHECK_EQ(c[10], r10);
	}
	uint32_t dwords[kCriteriaDwords];
	for (size_t i = 0; i < kCriteriaDwords; ++i) dwords[i] = c[i];
	const std::string text = DescribeCriteria(dwords);
	CHECK(text.rfind("00000000 00000001 ", 0) == 0);
	CHECK(text.find("| ranked 0 mode 1") != std::string::npos);
	CHECK(text.find("max 6 private 2") != std::string::npos);
}

// SFXT_TEST_ROUNDS / SFXT_TEST_TIMER: [3] rounds 1/3/5/7 -> 0..3, [2] timer 30/60/99 s -> 0..2, up to the next value.
void TestRules() {
	std::array<uint32_t, kCriteriaDwords> c{};
	c[2] = 2, c[3] = 1;
	CHECK(ApplyTestRules(c, nullptr, nullptr).empty());
	CHECK(ApplyTestRules(c, "", "").empty());
	CHECK_EQ(c[2], 2u);
	CHECK_EQ(c[3], 1u);
	std::string line = ApplyTestRules(c, "1", "30");
	CHECK_EQ(c[3], 0u);
	CHECK_EQ(c[2], 0u);
	CHECK(line.find("rounds 1 ([3] ctx4 1 -> 0)") != std::string::npos);
	CHECK(line.find("timer 30 s ([2] ctx3 2 -> 0)") != std::string::npos);
	ApplyTestRules(c, "4", "45");
	CHECK_EQ(c[3], 2u);
	CHECK_EQ(c[2], 1u);
	ApplyTestRules(c, "9", "200");
	CHECK_EQ(c[3], 3u);
	CHECK_EQ(c[2], 2u);
	line = ApplyTestRules(c, "x", "-5");
	CHECK_EQ(c[3], 3u);
	CHECK_EQ(c[2], 2u);
	CHECK(line.find("not a positive number") != std::string::npos);
	ApplyTestRules(c, nullptr, "10"); // the timer alone
	CHECK_EQ(c[3], 3u);
	CHECK_EQ(c[2], 0u);
}
} // namespace

int main() {
	Switch();
	HostCreatesThenLaunches();
	HostWaitsForMenuAndIdleSession();
	HostFallsBackWithoutTheGamesObjects();
	HostCreateTimeouts();
	HostClosesAShownBoxWithTheLaunch();
	HostCreatesOnlyFromTheResetState();
	HostLaunchTimeouts();
	GuestWaitsForTheHostsLobby();
	GuestAsksAgainUntilXliveHasTheSession();
	GuestFallbacks();
	StopAndRestart();
	FlowDirectStage();
	CriteriaFromSettings();
	TestRules();
	std::puts("SfxtLobbyHooks: ok");
	return 0;
}
