#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "LobbyFlow.hxx"

// Room to lobby by direct game calls (BUILD_PLAN §3 HOOKS, D:\sfxt-re\docs\LOBBY_HOOKS.md "Recommended design"): once
// seated and the main menu takes input, the sidecar enters the room host's Endless lobby without pressing through the
// game's menus. The room host creates the Endless session the way ONLINE BATTLE's Create does (Game_XLive vf2 with the
// menu's 84-byte criteria), waits for the session's lobby state (2), and launches from the game's root the way an
// accepted invite does, with the launch's `Invitation` row taken from the invitation's own `Invitation Transit
// EndlessBattle` (on to NM_EndlessBattle, OB_EndlessBattle, EndlessBattle and EB_Lobby, no menu among them). A guest,
// once the host said `lobby open`, has Ember's xlive accept an invite to the host's session (EmberNet_AcceptRoomInvite):
// the game's own invite handler then closes its dialogs, joins and enters EB_Lobby. Whatever the game does not do as
// expected while the main menu is still up falls back to FLOW's walk (LobbyFlow.hxx); past the launch it gives up.
// The rules here are plain code on a view of the game; OnlineLobby.cxx reads the game and makes the calls.
namespace sfxt::lobby {

// SFXT_LOBBY (I11): `flow` walks the menus (FLOW, the fallback the real runs compare with); unset, `hooks` or anything
// else the direct calls. To go once the runs prove the hooks.
Entry EntryOf(const char* env);
const char* EntryName(Entry entry);

// The root launch's message and the row it takes instead (Flow's Row order: message, state, kind): the invitation's own
// way on to the Endless lobby (flow.emz `Invitation,Transit,EndlessBattle,NM_EndlessBattle`).
constexpr std::string_view kLaunchMessage = "Invitation";
inline constexpr Row kEndlessEntry{"EndlessBattle", "Invitation", "Transit"};

// The game as the direct entry sees it this pad frame.
struct GameView {
	bool mainMenuReady = false; // the main menu takes input: slid in, its notices done, no dialog up, the room overlay shut
	bool rootKnown = false;     // the game's root (ProdGameRoot) is known and checked by its vftable
	bool sessionSystem = false; // SessionSystem_XLive, its Game_XLive and current Session_XLive, each checked by vftable
	bool busy = false;          // Game_XLive vf6: a session (or partner) operation runs
	int sessionState = -1;      // the current Session_XLive's state (+0x18: 0 reset, 2 joined, 3 loading), -1 not read
	bool dialogShown = false;   // the dialog manager has a box (its step not 0): the launch closes it (for the log)
};

// What the game side does this frame for the direct entry.
enum class Call {
	None,
	Create,      // host: Game_XLive vf2 with the Endless criteria (the session in its reset state 0)
	Launch,      // host: a shown box closed, the root's abort and Launch `Invitation`, as App_InviteAccepted does
	Invite,      // guest: EmberNet_AcceptRoomInvite (OnInvite gets its answer)
	Fallback,    // FLOW walks the menus instead (Why() says why)
	GiveUp,      // past the main menu: the rest is the player's (Why())
};
const char* CallName(Call call);

// EmberNet_AcceptRoomInvite's answers (1, 0, -1), and the export missing.
constexpr int kInvitePosted = 1, kInviteNotYet = 0, kInviteNever = -1, kInviteMissing = -2;

// Budgets in milliseconds. BETA3: the game's create, search and join over Iroh's relay (100 to 350 ms a round trip,
// the game's session join many of them) take longer than on a LAN: the waits for the network are relay-sized.
constexpr uint32_t kObjectsMs = 5000;   // the main menu takes input, the game's root or session system still unknown
constexpr uint32_t kCreateMs = 30000;   // Create to the session's state 2; also the longest busy wait before it
constexpr uint32_t kLaunchRowMs = 3000; // the launch to its `Invitation` row
constexpr uint32_t kEnterMs = 60000;    // the row to `EndlessBattle Launch Init`
constexpr uint32_t kInviteRetryMs = 500, kInviteMs = 30000; // asking xlive again while it has no host session
constexpr uint32_t kInviteTakenMs = 20000; // the invite posted to the game's `Invitation` launch
constexpr uint32_t kJoinMs = 90000;       // the invitation's search and join to the lobby

class Direct {
public:
	// Flow entered its Direct stage (seated): the entry starts; Stop ends it (fallback, lobby, room left).
	void Start(Role role, uint32_t now);
	void Stop();
	bool Running() const { return phase_ != Phase::Off; }

	// One pad frame: what to call now. hostLobbyOpen: the room host said `lobby open` (a guest's wait).
	Call Frame(const GameView& view, bool hostLobbyOpen, uint32_t now);
	// The game side could not make the call it was asked for (an object not as expected): why, then a fallback or a
	// give-up on the next frame, whichever the phase allows.
	void CallFailed(Call call, std::string why, uint32_t now);
	// EmberNet_AcceptRoomInvite's answer to Call::Invite.
	void OnInvite(int answer, uint32_t now);
	// Every mode-flow row lookup while running: the row to take instead (the host's launch), or null.
	const Row* OnFlowRow(std::string_view state, std::string_view kind, std::string_view message, uint32_t now);

	// Why the last Fallback or GiveUp came.
	const std::string& Why() const { return why_; }
	// The log lines since the last call ("lobby: hooks: ..."), oldest first.
	std::vector<std::string> TakeNotes();

	enum class Phase {
		Off,
		WaitMenu,  // host: until the main menu takes input and the game's objects are known
		Creating,  // host: Create made, until the session's state 2
		Created,   // host: in state 2: the launch next
		Launching, // host: launched, until its `Invitation` row
		Entering,  // host: the row taken, on to the lobby (Flow sees `EndlessBattle Launch Init`)
		WaitHost,  // guest: until the main menu takes input and the room host's lobby is open
		Inviting,  // guest: asking xlive for the invite (again while it has no host session)
		Invited,   // guest: posted, until the game launches `Invitation`
		Joining,   // guest: the invitation searches and joins, on to the lobby
		Failed,    // a Fallback or GiveUp was handed out
	};
	Phase phase() const { return phase_; }

private:
	void Go(Phase phase, uint32_t now, std::string note);
	Call Fail(Call how, std::string why, uint32_t now);

	Role role_ = Role::None;
	Phase phase_ = Phase::Off;
	uint32_t at_ = 0, startedAt_ = 0, menuAt_ = 0, busyAt_ = 0, askedAt_ = 0, firstAskAt_ = 0;
	bool menuSeen_ = false, busySeen_ = false, asked_ = false, asking_ = false, waitNoted_ = false;
	int lastState_ = -1;
	// A failed call's outcome, handed out on the next Frame.
	Call pending_ = Call::None;
	std::string why_;
	std::vector<std::string> notes_;
};

const char* PhaseName(Direct::Phase phase);

// The host's create criteria (84 bytes: 19 dwords, then the max members and the private slots), as ONLINE BATTLE's
// Create Endless builds them (C 0xA864D0, Hex-Rays and disassembly in fix11.i64, HOOKS 2026-11-10; it hands them on
// through 0xA86150 and 0xA827E0 to Game_XLive vf2). The source is the save's Endless create settings (save data
// +0x7C, 0x32 bytes, the window's own struct), which the menu's Create is handed when nothing is changed (FLOW).
constexpr size_t kCreateSettingsSize = 0x32, kCriteriaDwords = 21, kCriteriaBytes = kCriteriaDwords * 4;
static_assert(kCriteriaBytes == 0x54, "Game_XLive vf2 takes 0x54 bytes (C 0xA827E0 qmemcpy)");
struct CreateSettings {
	uint16_t w[7] = {};     // +0x00 .. +0x0C, u16 each
	uint8_t e = 0, f = 0;   // +0x0E, +0x0F
	int chara = -1;         // +0x10 (an MSVC std::string): its index among the game's 55 fighter codes, -1 empty or none
	uint16_t range = 0;     // +0x30
};
// The settings' plain fields from the raw bytes (the string's index is the caller's: it needs the game's table).
CreateSettings CreateSettingsOf(const uint8_t (&raw)[kCreateSettingsSize], int chara);
// partnered: Partner_XLive vf10 (C 0x7B8810, a team of more than one), which adds one private slot.
std::array<uint32_t, kCriteriaDwords> EndlessCriteria(const CreateSettings& s, bool partnered);
// SFXT_TRACE_CREATE: the 84 bytes in hex and the fields known by their use in the session create (C 0x7B0F30).
std::string DescribeCriteria(const uint32_t (&c)[kCriteriaDwords]);

// E2E only (I11 SFXT_TEST_ROUNDS, SFXT_TEST_TIMER): the battle's rules come from the session's criteria copy (Session
// vf5 = session+0x24), C 0xA7A2D0 / 0xA9A2D0 (fix11.i64, E2E-QUICK 2026-11-11): [3] (ctx 4) 0/1/2/3 -> rounds 1/3/5/7
// (else 3), [2] (ctx 3) 0/1 -> 1800/3600 frames (else 5940, 99 s). A guest decodes both from the found session's
// contexts 3 and 4 (C 0x7B9880, 0x7B9860), so the host's create sets them for the whole room. Each value is taken up to
// the next one the game has (rounds 1/3/5/7, timer 30/60/99 s); unset, empty or not a positive number leaves the
// save's. Returns the log line, empty when nothing was asked.
std::string ApplyTestRules(std::array<uint32_t, kCriteriaDwords>& c, const char* rounds, const char* timer);

} // namespace sfxt::lobby
