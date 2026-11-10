// Room to lobby, wired to the game (BUILD_PLAN §3 FLOW). LobbyFlow.cxx decides; this reads the game and acts:
// - OnlineBattle::MenuEvent's poll task (OnlineBuild::menuEventPoll) runs every frame ONLINE BATTLE exists. After the
//   game's own poll, the menu's state goes to the flow, and Create, Search or the join go through the menu's own
//   IListener (MenuEvent+0x84), as its windows call it: vf4 Create Endless and vf3 Search Endless with the settings
//   the player last used (the save data's own +0x7C and +0x6C, which those listeners copy back to the same place),
//   vf10 with result 0.
// - The room host, once in its lobby, says lobby::kLobbyOpenLine to the room (I8), and again to each member that
//   comes up; a guest searches only then.
// - HOOKS (SFXT_LOBBY=hooks, the default): once seated, the direct entry (LobbyHooks.hxx) runs from every pad frame
//   instead of the walk, its calls made by LobbyCalls.cxx; the row its host's launch takes goes through SwapRow; its
//   fallback hands the main menu to the walk (Flow::WalkInstead). The room's Ready is the session's own (vf26).
// Community Fix v1.1 only (OnlineBuild's FLOW and HOOKS columns; all of the layout below is fix11.i64, FLOW 2026-11-08).
#include "OnlineLobby.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <optional>

#include "EmberNetClient.hxx"
#include "LobbyCalls.hxx"
#include "LobbyHooks.hxx"
#include "LobbyPairing.hxx"
#include "OnlineBuild.hxx"
#include "Reports.hxx"
#include "RoomLink.hxx"
#include "Sfxt.hxx"

namespace sfxt::lobby {
namespace {

// OnlineBattle::MenuEvent (C 0xA84450 ctor, 0xA86A70 enter): its IListener, the popup state the menu's dialogs run in
// (null when none: 0xA827E0 Create, 0xA82650 Search and 0xA82500 Join set it, their last state clears it), the
// results-listed flag (0xA83200 sets 1 once the list is filled) and the menu manager (its Endless window at +0x24, which
// Create and Search close through vf19/vf27).
constexpr size_t kMenuListener = 0x84, kMenuPopup = 0xBC, kMenuResultsListed = 0xAC, kMenuManager = 0x17C, kManagerEndless = 0x24;
// IListener slots (vftable C 0xE11574).
constexpr int kSearchEndless = 3, kCreateEndless = 4, kJoinResult = 10;
// The save data (manager+0x10): Endless search settings (16 B, u16[8]) and create settings (0x32 B, 0x42D090 copies).
constexpr size_t kSaveData = 0x10, kEndlessSearch = 0x6C, kEndlessCreate = 0x7C;
// SessionSystem_XLive: its SessionFinder (SessionFinder_XLive, vftable C 0xE417F8 by RTTI, set by its ctor 0x7BD530),
// whose vf7 returns the results vector. Read in fix11.i64 (FLOW review, 2026-11-09): vf7 is C 0x5CDC70, `lea eax,
// [ecx+8]; retn`, a plain thiscall with no hidden return pointer and no stack arguments, returning a pointer into the
// finder (this + 8); the game's own join (IListener vf10, C 0xA83E00) calls it with nothing pushed (`lea ecx,
// [eax+16D0h]; mov eax,[ecx]; call [eax+1Ch]`), compares [eax] with [eax+4] (begin at +0, end at +4 of what it
// returns) and takes result i as the dword [begin + 4*i]: 4-byte elements, the session pointers.
constexpr size_t kSessionFinder = 0x16D0;
constexpr int kFinderResults = 7;
// Enough for the room's members (D9: six, native::kMaxMembers) and a margin. Only the size of the EmberNetMember
// buffer SayLobbyOpen hands net.Members, which fills at most that many: a larger room cap would need this raised too.
constexpr int kMaxMembers = 8;

std::mutex g_lock;
Flow g_flow;
Direct g_direct; // HOOKS: while g_flow is in its Direct stage
const OnlineBuild* g_online;
Entry g_entry = Entry::Walk; // SFXT_LOBBY on a build with the HOOKS columns (Active)

using MenuPollFn = int(__fastcall*)(BYTE* menu, void* edx, int arg);
MenuPollFn g_menuPoll;

// Logs what the flow and the direct entry noted; with g_lock held.
void LogNotes() {
	for (const std::string& note : g_direct.TakeNotes()) Log("%s", note.c_str());
	for (const std::string& note : g_flow.TakeNotes()) Log("%s", note.c_str());
}

bool Ported(const OnlineBuild* b) {
	return b && b->menuEventPoll && b->menuListenerVftable && b->saveDataManager && b->sessionSystem;
}

// SFXT_AUTO_LOBBY and this build's FLOW addresses, decided once (with its log line) on whichever thread asks first:
// DllMain's hooks or the boot room's thread.
bool Active() {
	static const bool active = [] {
		g_online = FindOnlineBuild(g_build ? g_build->name : nullptr);
		if (!Enabled(getenv("SFXT_AUTO_LOBBY"))) {
			Log("lobby: SFXT_AUTO_LOBBY=0: the player walks to the lobby");
			reports::SetTag("lobby", "player");
			return false;
		}
		if (!Ported(g_online)) {
			Log("lobby: no FLOW addresses for %s: the player walks to the lobby", g_build ? g_build->name : "this build");
			reports::SetTag("lobby", "player");
			return false;
		}
		// SFXT_LOBBY (I11): the direct calls unless `flow`, and only with this build's HOOKS columns.
		const char* asked = getenv("SFXT_LOBBY");
		g_entry = EntryOf(asked);
		if (g_entry == Entry::Hooks && !calls::Ported(g_online)) {
			Log("lobby: no HOOKS addresses for %s: FLOW walks the menus", g_online->name);
			g_entry = Entry::Walk;
		}
		Log("lobby: entry %s (SFXT_LOBBY=%s)", EntryName(g_entry), asked ? asked : "unset");
		reports::SetTag("lobby", EntryName(g_entry)); // CR: the path every later report names
		return true;
	}();
	return active;
}

int FinderResults() {
	using GetterFn = BYTE*(__cdecl*)();
	BYTE* system = reinterpret_cast<GetterFn>(Rebase(g_online->sessionSystem))();
	if (!system) return 0;
	BYTE* finder = system + kSessionFinder;
	auto* vtable = *reinterpret_cast<uintptr_t* const*>(finder);
	using ResultsFn = void* const*(__thiscall*)(void* finder);
	void* const* results = reinterpret_cast<ResultsFn>(vtable[kFinderResults])(finder); // {begin, end}
	if (!results || !results[0] || results[1] < results[0]) return 0;
	return static_cast<int>(static_cast<void* const*>(results[1]) - static_cast<void* const*>(results[0]));
}

BYTE* SaveData() {
	using GetterFn = BYTE*(__cdecl*)();
	BYTE* manager = reinterpret_cast<GetterFn>(Rebase(g_online->saveDataManager))();
	return manager ? *reinterpret_cast<BYTE**>(manager + kSaveData) : nullptr;
}

void CallListener(BYTE* menu, int slot, uintptr_t arg) {
	void* listener = menu + kMenuListener;
	auto* vtable = *reinterpret_cast<uintptr_t* const*>(listener);
	using ListenerFn = void(__thiscall*)(void* listener, uintptr_t arg);
	reinterpret_cast<ListenerFn>(vtable[slot])(listener, arg);
}

bool MenuIsExpected(BYTE* menu) {
	return *reinterpret_cast<uintptr_t*>(menu + kMenuListener) == Rebase(g_online->menuListenerVftable);
}

MenuView ReadMenu(BYTE* menu) {
	MenuView view;
	view.popupIdle = *reinterpret_cast<uintptr_t*>(menu + kMenuPopup) == 0;
	BYTE* manager = *reinterpret_cast<BYTE**>(menu + kMenuManager);
	view.windowReady = manager && *reinterpret_cast<void**>(manager + kManagerEndless);
	view.resultsListed = *reinterpret_cast<int*>(menu + kMenuResultsListed) == 1;
	view.results = view.resultsListed ? FinderResults() : 0;
	return view;
}

// After the game's own poll (which may have left the menu for the lobby already: then the flow has seen its row).
int __fastcall MenuPollHook(BYTE* menu, void* edx, int arg) {
	const int result = g_menuPoll(menu, edx, arg);
	MenuAction action = MenuAction::None;
	{
		std::lock_guard<std::mutex> hold(g_lock);
		if (!g_flow.Underway()) return result;
		if (!MenuIsExpected(menu)) {
			g_flow.GiveUp(GetTickCount(), "the Online Battle menu's listener is not the expected one (vftable)");
			LogNotes();
			return result;
		}
		action = g_flow.OnMenuPoll(ReadMenu(menu), GetTickCount());
		if (action == MenuAction::Create || action == MenuAction::Search) {
			BYTE* save = SaveData();
			if (!save) {
				g_flow.GiveUp(GetTickCount(), "no save data for the menu's settings");
				action = MenuAction::None;
			}
		}
		LogNotes();
	}
	// Outside the lock: the listener runs the menu's own code, which may look up flow rows (SwapRow).
	switch (action) {
	case MenuAction::None: break;
	case MenuAction::Create: CallListener(menu, kCreateEndless, reinterpret_cast<uintptr_t>(SaveData() + kEndlessCreate)); break;
	case MenuAction::Search: CallListener(menu, kSearchEndless, reinterpret_cast<uintptr_t>(SaveData() + kEndlessSearch)); break;
	case MenuAction::JoinFirst: CallListener(menu, kJoinResult, 0); break;
	}
	return result;
}

// 2V2 (LobbyPairing.hxx): the room decides the lobby's pairing. Its own lock: the queue fill's detour runs inside the
// game's session messages, the lobby task on the game's thread, the lines on either pump. Never held across a game call.
std::mutex g_pairLock;
Pairing g_pairing;
bool g_pairingOn; // the build has the 2V2 columns and SFXT_LOBBY_PAIRING is not 0 (decided in AttachHooks)
// This machine's player in the lobby's session (the lobby task reads it), and the members told it since it changed.
std::atomic<uint32_t> g_ownPlayer{kNoPlayer};
uint32_t g_playerSaid = kNoPlayer;
unsigned g_playerTold;
// The newest matchup of the running lobby (LobbyEvent +0x8E0, the host's as sent; with g_pairLock held): the battle's,
// once it starts from this lobby (BattleMatchup).
std::optional<Matchup> g_lobbyMatchup;

void LogPairingNotes() {
	for (const std::string& note : g_pairing.TakeNotes()) Log("%s", note.c_str());
}

// The room's match into the pairing, and this machine's seat; with g_pairLock held.
void UpdateLineupLocked() {
	bool pairs = false;
	std::array<int, 4> seats{};
	std::optional<Lineup> lineup;
	if (roomlink::MatchLineup(pairs, seats)) lineup = Lineup{pairs, seats};
	EmberNetMember self{};
	g_pairing.SetSelf(EmberNetClient::Get().Self(self) ? self.seat : -1);
	g_pairing.SetLineup(lineup);
}

// The host's queue fill (LobbyCalls' detour of C 0xBAD270): the room's matchup in place of the game's when it has one.
bool QueueFillOverrideHook(const std::vector<QueueRecord>& queue, Matchup& matchup) {
	std::lock_guard<std::mutex> hold(g_pairLock);
	UpdateLineupLocked();
	static std::string lastWhy;
	std::string why;
	const std::optional<Matchup> wanted = g_pairing.Wanted(queue, &why);
	if (!wanted) {
		if (why != lastWhy && g_pairing.lineup()) Log("lobby: pairing: queue fill %s stands (%s)", DescribeMatchup(matchup).c_str(), why.c_str());
		lastWhy = why;
		LogPairingNotes();
		return false;
	}
	lastWhy.clear();
	if (*wanted != matchup)
		Log("lobby: pairing: queue fill %s -> the room's %s", DescribeMatchup(matchup).c_str(), DescribeMatchup(*wanted).c_str());
	matchup = *wanted;
	LogPairingNotes();
	return true;
}

// The members the host has told about its lobby, and who was up at the last look (seat bits). ROOM-BATTLE: whether
// this machine said it is on the lobby screen (-1 nothing said yet), and the members told so since.
unsigned g_told, g_up, g_hereTold;
int g_saidHere = -1;

void SayLobbyOpen(EmberNetClient& net, int selfSeat) {
	EmberNetMember members[kMaxMembers]{};
	const int n = (std::min)(net.Members(members, static_cast<int>(std::size(members))), static_cast<int>(std::size(members)));
	unsigned up = 0;
	for (int i = 0; i < n; ++i)
		if (members[i].up && members[i].seat >= 0 && members[i].seat < 32 && members[i].seat != selfSeat) up |= 1u << members[i].seat;
	for (unsigned gone = g_up & ~up, seat = 0; gone; gone >>= 1, ++seat)
		if (gone & 1) {
			g_flow.OnMemberGone(static_cast<int>(seat));
			g_told &= ~(1u << seat);
			g_hereTold &= ~(1u << seat);
			g_playerTold &= ~(1u << seat);
			roomlink::MemberLobby(static_cast<int>(seat), false);
			std::lock_guard<std::mutex> pair(g_pairLock);
			g_pairing.OnMemberGone(static_cast<int>(seat));
		}
	g_up = up;
	// 2V2: this machine's player id in the lobby's session, to every member when it changes and to each newcomer.
	if (const uint32_t own = g_ownPlayer.load(); g_pairingOn) {
		if (own != g_playerSaid) {
			g_playerSaid = own;
			g_playerTold = 0;
			if (own != kNoPlayer) Log("lobby: pairing: this machine is player %08x in the lobby's session (told the room)", own);
		}
		if (own != kNoPlayer)
			for (unsigned fresh = up & ~g_playerTold, seat = 0; fresh; fresh >>= 1, ++seat)
				if (fresh & 1) net.SendLine(static_cast<int>(seat), LobbyPlayerLine(own).c_str());
		if (own != kNoPlayer) g_playerTold |= up;
	}
	// ROOM-BATTLE: on the lobby screen or not, to every member when it changes and to each one that comes up later.
	const bool here = g_flow.OnLobbyScreen();
	if (static_cast<int>(here) != g_saidHere) {
		g_saidHere = here;
		g_hereTold = 0;
		if (!here) net.SendLine(-1, std::string(kLobbyAwayLine).c_str());
		Log("lobby: %s the lobby screen (told the room)", here ? "on" : "off");
	}
	if (here)
		for (unsigned fresh = up & ~g_hereTold, seat = 0; fresh; fresh >>= 1, ++seat)
			if (fresh & 1) net.SendLine(static_cast<int>(seat), std::string(kLobbyHereLine).c_str());
	if (here) g_hereTold |= up;
	if (!g_flow.Announcing()) return;
	for (unsigned fresh = up & ~g_told, seat = 0; fresh; fresh >>= 1, ++seat)
		if (fresh & 1) {
			net.SendLine(static_cast<int>(seat), std::string(kLobbyOpenLine).c_str());
			Log("lobby: told seat %u the lobby is open", seat);
		}
	g_told |= up;
}

// ROOM-BATTLE: the Endless lobby's main task, every frame of the lobby (OnlineBuild::lobbyMainTask). After the game's
// own frame, while the Ember room wants this machine Ready (RoomLink LobbyFrame: it fights the room's match and every
// member is in the lobby), the lobby's own Ready (its IListener vf0, as the menu calls it) every kLobbyReadyEveryMs.
using LobbyTaskFn = int(__fastcall*)(BYTE* lobby, void* edx, int* task);
LobbyTaskFn g_lobbyTask;
constexpr size_t kLobbyListener = 0x84;
constexpr int kLobbyReady = 0;

const char* ReadyText(calls::Ready ready, const std::string& why) {
	switch (ready) {
	case calls::Ready::Sent: return "sent";
	case calls::Ready::Already: return "already ready";
	case calls::Ready::NotRunning: return "the lobby is not running yet";
	case calls::Ready::Failed: break;
	}
	return why.c_str();
}

// 2V2: the room's pairing in this lobby frame (LobbyPairing.hxx): the host's requeue when its matchup is not the room's,
// a 2v2 point's Form Team, a partner's Yes on the request box, a point's OK on a refusal. False while this machine may not be Ready yet (2v2: until the
// lobby's matchup is the room's two teams).
bool PairingFrame(BYTE* lobbyEvent) {
	if (!g_pairingOn) return true;
	PairingView view;
	std::string why;
	if (!calls::ReadPairing(lobbyEvent, view, why)) {
		static std::string logged;
		if (why != logged) Log("lobby: pairing: the lobby is not read (%s): the game's queue pairs", why.c_str());
		logged = why;
		return true;
	}
	g_ownPlayer.store(view.self);
	PairingAction action;
	bool ready = true;
	{
		std::lock_guard<std::mutex> hold(g_pairLock);
		if (view.running) g_lobbyMatchup = view.matchup;
		UpdateLineupLocked();
		g_pairing.TakeOwnChanged(view.self);
		action = g_pairing.Frame(view, GetTickCount());
		ready = g_pairing.ReadyAllowed(view);
		LogPairingNotes();
	}
	// Outside the lock: the game's own code runs (the requeue's message runs the queue fill, which asks the pairing).
	bool ok = true;
	switch (action.kind) {
	case PairingAction::Kind::None: break;
	case PairingAction::Kind::FormTeam: ok = calls::FormTeam(lobbyEvent, action.id, why); break;
	case PairingAction::Kind::Confirm: ok = calls::ConfirmBox(action.id, why); break;
	case PairingAction::Kind::Requeue: ok = calls::Requeue(lobbyEvent, action.id, why); break;
	case PairingAction::Kind::Accept: ok = calls::AnswerYes(action.id, why); break;
	}
	// A partner's Yes not made leaves the box to the player: no Confirm in its place (the box's default is No).
	if (!ok) {
		const char* what = "the requeue";
		if (action.kind == PairingAction::Kind::FormTeam) what = "Form Team";
		else if (action.kind == PairingAction::Kind::Confirm) what = "the box's Confirm";
		else if (action.kind == PairingAction::Kind::Accept) what = "the team box's Yes (the box is left to the player)";
		Log("lobby: pairing: %s not made: %s", what, why.c_str());
	}
	return ready;
}

int __fastcall LobbyTaskHook(BYTE* lobbyEvent, void* edx, int* task) {
	const int result = g_lobbyTask(lobbyEvent, edx, task);
	bool open = false;
	{
		std::lock_guard<std::mutex> hold(g_lock);
		open = g_flow.OnLobbyScreen() && GetTickCount() - g_flow.LobbyScreenSince() >= kLobbySettleMs;
	}
	const bool readyAllowed = PairingFrame(lobbyEvent);
	if (!roomlink::LobbyFrame(open) || !readyAllowed) return result;
	static DWORD askedAt;
	const DWORD now = GetTickCount();
	if (askedAt && now - askedAt < kLobbyReadyEveryMs) return result;
	const bool fresh = !askedAt || now - askedAt > 5 * kLobbyReadyEveryMs; // a new wish (a new match)
	askedAt = now | 1;
	static int asks;
	asks = fresh ? 1 : asks + 1;
	// HOOKS: the session's own Ready (Session_XLive vf26) once the lobby runs, as the menu's Ready sends it, but without
	// the menu's check that this machine is one of the lobby's next two (C 0xAA8380): the ready bit then waits for the
	// pairing. Not again while the bit is set. Anything not as expected: the menu's Ready below, as FLOW presses it.
	if (g_entry == Entry::Hooks) {
		std::string why;
		const calls::Ready ready = calls::SessionReady(lobbyEvent, why);
		if (asks == 1 || asks % 15 == 0 || ready == calls::Ready::Sent)
			Log("lobby: Ready for the room's match (Session_XLive vf26, ask %d): %s", asks, ReadyText(ready, why));
		if (ready != calls::Ready::Failed) return result;
		static bool logged;
		if (!logged) Log("lobby: the session's Ready failed (%s): the lobby menu's Ready instead", why.c_str());
		logged = true;
	}
	void* listener = lobbyEvent + kLobbyListener;
	if (*reinterpret_cast<uintptr_t*>(listener) != Rebase(g_online->lobbyListenerVftable)) {
		static bool logged;
		if (!logged) Log("lobby: the Endless lobby's listener is not the expected one (vftable): no Ready for the room");
		logged = true;
		return result;
	}
	if (asks == 1 || asks % 15 == 0) Log("lobby: Ready for the room's match (the lobby's own Ready, ask %d)", asks);
	using ReadyFn = void(__thiscall*)(void* listener);
	reinterpret_cast<ReadyFn>((*reinterpret_cast<uintptr_t* const*>(listener))[kLobbyReady])(listener);
	return result;
}

} // namespace

void AttachHooks() {
	if (!Active()) return;
	g_menuPoll = reinterpret_cast<MenuPollFn>(Rebase(g_online->menuEventPoll));
	DetourAttach(reinterpret_cast<PVOID*>(&g_menuPoll), reinterpret_cast<PVOID>(MenuPollHook));
	if (g_online->lobbyMainTask && g_online->lobbyListenerVftable) {
		g_lobbyTask = reinterpret_cast<LobbyTaskFn>(Rebase(g_online->lobbyMainTask));
		DetourAttach(reinterpret_cast<PVOID*>(&g_lobbyTask), reinterpret_cast<PVOID>(LobbyTaskHook));
	}
	// 2V2: the room's pairing (LobbyPairing.hxx) on a build with its columns, whichever entry runs; SFXT_LOBBY_PAIRING=0
	// leaves the pairing to the game's queue (the room's Ready alone picks the pair, as before 2V2).
	g_pairingOn = calls::PairingPorted(g_online) && g_online->lobbyMainTask && Enabled(getenv("SFXT_LOBBY_PAIRING"));
	if (g_pairingOn) calls::SetQueueFillOverride(QueueFillOverrideHook);
	else Log("lobby: pairing: %s: the game's queue pairs", calls::PairingPorted(g_online) ? "SFXT_LOBBY_PAIRING=0" : "no 2V2 addresses for this build");
	// HOOKS: its calls' build (and SFXT_TRACE_CREATE's detour), whichever entry runs: the trace is for the menu's create.
	if (calls::Ported(g_online)) calls::Attach(*g_online);
}

void RoomStarted(bool host) {
	if (!Active()) return;
	std::lock_guard<std::mutex> hold(g_lock);
	g_flow.Arm(host ? Role::Host : Role::Guest, GetTickCount(), g_entry);
	g_told = g_up = g_hereTold = 0;
	g_saidHere = -1;
	LogNotes();
}

bool InEndless() {
	std::lock_guard<std::mutex> hold(g_lock);
	return g_flow.stage() == Stage::InLobby;
}

bool OnLobbyScreen() {
	std::lock_guard<std::mutex> hold(g_lock);
	return g_flow.OnLobbyScreen();
}

std::string Progress() {
	std::lock_guard<std::mutex> hold(g_lock);
	const bool host = g_flow.role() == Role::Host;
	switch (g_flow.stage()) {
	case Stage::WaitSeat: return "Connecting to the room...";
	case Stage::Direct:
	case Stage::MainMenu:
	case Stage::Network:
	case Stage::Menu: return host ? "Opening the game's online lobby..." : "Waiting for the host's game lobby...";
	case Stage::Issued: return host ? "Creating the game's online lobby..." : "Looking for the host's game lobby...";
	case Stage::Joining: return "Joining the host's game lobby...";
	default: return {};
	}
}

std::string GaveUp() {
	std::lock_guard<std::mutex> hold(g_lock);
	if (g_flow.stage() != Stage::GaveUp) return {};
	return std::string(g_flow.role() == Role::Host ? "Could not open the game's online lobby (" : "Could not join the host's game lobby (") +
	       g_flow.GaveUpWhy() + "). Leave the room and try again.";
}

bool Walking() {
	std::lock_guard<std::mutex> hold(g_lock);
	const Stage stage = g_flow.stage();
	return stage == Stage::Direct || stage == Stage::MainMenu || stage == Stage::Network || stage == Stage::Menu || stage == Stage::Issued ||
	       stage == Stage::Joining;
}

void RoomLeft() {
	std::lock_guard<std::mutex> hold(g_lock);
	g_flow.Leave();
	g_direct.Stop();
	g_told = g_up = 0;
	LogNotes();
}

uint32_t MainMenuPress(bool menuReady, Cursor cursor) {
	std::lock_guard<std::mutex> hold(g_lock);
	if (!g_flow.WantsMainMenuPad()) return 0; // before the seat's read: this runs every main menu pad frame
	EmberNetMember self{};
	const bool seated = EmberNetClient::Get().Self(self);
	const uint32_t press = g_flow.MainMenuFrame(seated, menuReady, RoomOverlayOpen(), cursor);
	LogNotes();
	return press;
}

bool AnswersNotices() {
	std::lock_guard<std::mutex> hold(g_lock);
	return g_flow.AnswersNotices();
}

const Row* SwapRow(const char* state, const char* kind, const char* message) {
	if (!state || !kind || !message) return nullptr;
	std::lock_guard<std::mutex> hold(g_lock);
	if (g_flow.stage() == Stage::Off) return nullptr;
	const DWORD now = GetTickCount();
	// The direct entry's row first (its host's launch), then Flow's view of every row (the lobby, the ways out).
	const Row* direct = g_direct.Running() ? g_direct.OnFlowRow(state, kind, message, now) : nullptr;
	const Row* row = g_flow.OnFlowRow(state, kind, message, now);
	LogNotes();
	return direct ? direct : row;
}

void DirectFrame(bool mainMenuReady) {
	if (!Active() || g_entry != Entry::Hooks) return;
	Call call = Call::None;
	{
		std::lock_guard<std::mutex> hold(g_lock);
		if (g_flow.stage() != Stage::Direct) {
			if (g_direct.Running()) g_direct.Stop(); // the lobby, a fallback, a give-up or the room left
			return;
		}
		const DWORD now = GetTickCount();
		if (!g_direct.Running()) g_direct.Start(g_flow.role(), now);
		// calls::Read only calls the game's getters (no row lookup), as ReadMenu does under the lock.
		call = g_direct.Frame(calls::Read(mainMenuReady), g_flow.HostLobbyOpen(), now);
		if (call == Call::Fallback) g_flow.WalkInstead(now, g_direct.Why());
		else if (call == Call::GiveUp) g_flow.GiveUp(now, "hooks: " + g_direct.Why());
		if (call == Call::Fallback || call == Call::GiveUp) g_direct.Stop();
		LogNotes();
	}
	// Outside the lock: the calls run the game's code, which looks up flow rows (SwapRow) on the way.
	std::string why;
	bool ok = true;
	int invite = kInviteMissing;
	switch (call) {
	case Call::Create: ok = calls::Create(why); break;
	case Call::Launch: ok = calls::Launch(why); break;
	case Call::Invite:
		invite = EmberNetClient::Get().AcceptRoomInvite();
		Log("lobby: hooks: EmberNet_AcceptRoomInvite -> %d", invite);
		break;
	default: return;
	}
	std::lock_guard<std::mutex> hold(g_lock);
	if (call == Call::Invite) g_direct.OnInvite(invite, GetTickCount());
	else if (!ok) g_direct.CallFailed(call, why, GetTickCount());
	LogNotes();
}

void Pump() {
	EmberNetClient& net = EmberNetClient::Get();
	if (!net.Present()) return;
	bool closeOverlay = false;
	{
		std::lock_guard<std::mutex> hold(g_lock);
		g_flow.Tick(GetTickCount());
		closeOverlay = g_flow.ClosesOverlay() && RoomOverlayOpen();
		// BETA3: a give-up on the way to the lobby is a problem report, once per reason and run (the logs say the rest).
		static bool reported;
		if (const bool gaveUp = g_flow.stage() == Stage::GaveUp; gaveUp != reported) {
			reported = gaveUp;
			if (gaveUp) reports::Problem(g_flow.role() == Role::Host ? "lobby open failed" : "lobby join failed", g_flow.GaveUpWhy());
		}
		// Members four times a second: the host's line for newcomers, and a host gone for a guest.
		static DWORD lookedAt;
		if (const DWORD now = GetTickCount(); g_flow.stage() != Stage::Off && (!lookedAt || now - lookedAt >= 250)) {
			lookedAt = now ? now : 1;
			EmberNetMember self{};
			SayLobbyOpen(net, net.Self(self) ? self.seat : -1);
		}
		LogNotes();
	}
	if (closeOverlay) {
		Log("lobby: the room overlay closes for the lobby (F10 opens it again)");
		CloseRoomOverlay();
	}
}

void OnLine(int seat, const std::string& line) {
	// Both of the sidecar's line pumps hand every line here first: the Ember room's are its alone (RoomLink.hxx).
	if (roomlink::OnLine(seat, line)) return;
	if (const int presence = LobbyPresenceOf(line); presence >= 0) return roomlink::MemberLobby(seat, presence == 1);
	if (const std::optional<uint32_t> player = LobbyPlayerOf(line)) {
		std::lock_guard<std::mutex> hold(g_pairLock);
		g_pairing.OnPlayer(seat, *player);
		LogPairingNotes();
		return;
	}
	if (!IsLobbyOpenLine(line)) return;
	std::lock_guard<std::mutex> hold(g_lock);
	g_flow.OnLine(seat, line);
	LogNotes();
}

std::optional<std::array<uint32_t, 4>> BattleMatchup() {
	std::lock_guard<std::mutex> hold(g_pairLock);
	if (!g_lobbyMatchup) return std::nullopt;
	return std::array<uint32_t, 4>(*g_lobbyMatchup);
}

} // namespace sfxt::lobby
