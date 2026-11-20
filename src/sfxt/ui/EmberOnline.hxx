#pragma once
// SF4 Ember's own Online Play UI for SFxT (PIVOT_SF4_STYLE, clarified 2026-11-09): Ember's shell (ApplicationShell:
// Online play, Create, Join, Public rooms, the room board with its full-width tables, Settings, the controller and
// keyboard menus) in SFxT's red, over SFxT's room (src/sfxt/room, BUILD_PLAN I12) and the bridge. This is the glue
// only: it fills Ember's ShellView from the room and the bridge's facts (native::Inputs) and carries the shell's
// presses back as room asks and as the sidecar's effects (native::Effect: host, join, leave, list, public).
// Pure but for ImGui inside the shell: the lab and the unit tests run it on made-up bridges, the overlay
// (RoomOverlay.cxx) on the real one through RoomLink.hxx. The battle is not here: a match the room starts comes out
// of TakeEvents for the netcode side (the game's online battle with GGPO, FLOW underneath).
#include "../NativeRoom.hxx"
#include "../room/RoomClient.hxx"

#include <ui/ApplicationShell.hxx>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sfxt::ember {

// The service the shell's Public rooms list under (its "trusted service"): the bridge's own `!public` list, with no
// Ember ID behind it.
constexpr const char* kService = "sfxt";
// A public create's admission (the shell joins it at once): this machine hosts, then lists its room.
constexpr const char* kCreatePublic = "sfxt:create-public";

// Whose delay the fighters of a room this machine creates play at, as Create's defaults say
// (PlayerPreferences::roomDelayPolicy): Own unless the player chose Shared. Both shells' Create take it.
room::DelayPolicy DelayPolicyOf(sf4e::room::DelayPolicy policy);
// SFxT's rules as an Ember table's, and a table's back: what SFxT has no value for keeps `current`'s.
sf4e::room::Rules TableRules(const room::Rules& rules);
room::Rules RoomRules(const sf4e::room::Rules& table, const room::Rules& current);
// One machine's room as Ember's room board reads it. Member ids are bridge seats + 1 (Ember's 0 is nobody); the
// room's one table holds the seats, P3 and P4 as the sides' partners in 2v2 (Table::partners), and the line as its
// queue; whoever only watches watches it.
sf4e::room::Snapshot SnapshotOf(const room::State& state, int self);
// A room whose host has sent no state (not yet, or an Ember without the room lines): its members, nobody seated.
sf4e::room::Snapshot PresenceOf(const native::Inputs& in, int hostSeat);
// The bridge's public list as the shell lists it: a room of another version is locked (it cannot be joined).
std::vector<sf4e::netplay::publicrooms::Room> PublicRoomsOf(const std::vector<ui::ListedRoom>& rooms, const std::string& version);
// The rows of Ember's shell SFxT Ember has no use for (ShellView::hiddenRows): Home keeps Online play and Settings,
// Online play its Create, Join and Public rooms, Create and the tables what SFxT's room plays.
const std::vector<std::string>& HiddenRows();
// The player's settings as SFxT's room uses them, for settings loaded from disk: what the port has no use for stays
// off whatever was saved (chat, SF4 Ember's first-run welcome), and a room holds six (D9).
sf4e::netplay::PlayerPreferences Ported(sf4e::netplay::PlayerPreferences preferences);
// The delay `member` plays `match` at, as the sidecar's DELAY takes it (net::ChooseDelay's room choice: 0 Auto, else
// frames), by the room's delay policy: Auto 0 whatever was chosen; Own its machine's own choice; Shared the highest
// fixed choice among the match's machines (one on Auto adds no floor: the sidecar's Auto covers its own link), 0 when
// every one is Auto. 0 for a member that plays no machine of it.
int MatchDelay(const room::Match& match, int member);

class Online {
public:
	// `boot` and `bootCode` are SFXT_ROOM's (instance::BootRoom), as native::Room takes them.
	explicit Online(native::Origin boot = native::Origin::None, std::string bootCode = {});

	// Once a frame, before View: the bridge's members into the room (`nowMs` any steady millisecond tick). The host
	// starts the match once the table is full and ready, as Ember's tables start on their own.
	void Pump(std::uint32_t nowMs, const native::Inputs& in);
	// A line from the bridge (EmberNet_PollLine): false when it is not the room's, for the channel's other readers.
	bool OnLine(int from, std::string_view line);
	// The room's lines to send (EmberNet_SendLine), and what happened: a match started (every machine forces it), a
	// result, the room closed.
	std::vector<room::Send> TakeSends();
	std::vector<room::Event> TakeEvents();
	// RoomLink: the bridge's `!public <ver> <name>` (to list) or `!public` empty (to unlist) to send this frame, once per
	// transition for the current room; nullopt when nothing changed. Mirrors the old RoomLink static, now per-room.
	std::optional<std::string> TakePublicListing(const native::Inputs& in);
	// This machine's side of the room, null outside one.
	room::Client* Client() { return client_ ? &*client_ : nullptr; }
	const room::Client* Client() const { return client_ ? &*client_ : nullptr; }

	// The shell's view this frame.
	const sf4e::ui::ShellView& View(const native::Inputs& in);
	// One of the shell's presses: room asks go to the room, the rest come back for the sidecar.
	std::vector<native::Effect> Carry(const sf4e::ui::ShellAction& action, const native::Inputs& in);
	// One frame of the shell, between ImGui's NewFrame and Render: View, Draw, Carry. Back past Home closes Ember's
	// UI (an effect Close); the next frame it opens on Online play again.
	std::vector<native::Effect> Frame(sf4e::ui::ApplicationShell& shell, const native::Inputs& in);

	// Unattended runs (SFXT_ROOM_AUTO_READY, the e2e harness): this machine's seat is Ready whenever the room is in its
	// lobby, so the host starts each next match by itself.
	void SetAutoReady(bool on) { autoReady_ = on; }
	// SFXT_ROOM_MODE (2V2, the e2e harness's 2v2 room): a boot room (SFXT_ROOM) this machine hosts plays that mode from
	// its start (a room the player creates takes the Create panel's rules).
	void SetHostMode(room::Mode mode) { hostMode_ = mode; }
	// SFXT_ROOM_MEMBERS (2V2-FIX, the e2e harness's boot rooms): the room expects seats 0..n-1 (0: no expectation). As
	// the host, its first match waits until each of them is up on the bridge and in the room, or kSettleWaitMs after
	// the room opened; then it starts without the missing ones and says which (TakeNotes).
	static constexpr std::uint32_t kSettleWaitMs = 60000;
	void SetExpectedMembers(int members) { expected_ = members; }
	// "room: ..." lines since the last call (the settling of the room's first match), oldest first.
	std::vector<std::string> TakeNotes() { return std::exchange(notes_, {}); }
	// BETA3: the room's start waits for the game's lobby. Once called (the sidecar does, each frame; the lab and the
	// tests' rooms do not), the host starts a match only when each seated member is on the game's Endless lobby screen
	// (inLobby by member id: this machine's own flag and the others' `lobby here`). While a full, Ready table waits
	// for it the room board says for whom; after kLobbyWaitMs it says they could not reach it (a note and one problem,
	// TakeProblems), and goes on waiting: a member that gets there late still starts the match.
	static constexpr std::uint32_t kLobbyWaitMs = 90000;
	void SetLobbySeats(const std::array<bool, room::kMaxMembers>& inLobby) {
		lobbyGate_ = true;
		inLobby_ = inLobby;
	}
	// BETA3: the sidecar's own status for the room board: what this machine waits for (the way to the game's lobby; a
	// neutral line), and a problem (it gave up, a match failed; an error line). Empty clears each.
	void SetStatus(std::string progress, std::string problem) {
		progress_ = std::move(progress);
		problem_ = std::move(problem);
	}
	// B2: this game's fingerprint parts (Room.cxx RoomFingerprint: the game data, the voice language, the sim class),
	// which the note for a member on other game data names (TakeNotes: `room: seat <s> (<name>) refused: ...`).
	void SetFingerprintParts(std::string parts) { fingerprintParts_ = std::move(parts); }
	// Problem reports' texts since the last call (the lobby wait's), for the sidecar's Bugsink report.
	std::vector<std::string> TakeProblems() { return std::exchange(problems_, {}); }

	// The player's settings as the shell last saved them (Settings, the room board's layout, the room's delay row).
	const sf4e::netplay::PlayerPreferences& Preferences() const { return preferences_; }
	void SetPreferences(const sf4e::netplay::PlayerPreferences& preferences) { preferences_ = preferences; PinName(); }
	// SFXT_NAME (xlive signs in with it and keeps it, I1): the name everywhere this session, over Settings' (the shell,
	// the room, the list); room::FixedPlayerName cleans it as xlive does. "" (the default): Settings' name.
	void SetFixedName(std::string name) { fixedName_ = std::move(name); PinName(); }
	const std::string& FixedName() const { return fixedName_; }
	// The last room code joined (Join, a public room), which Join offers again; SetLastRoom is the saved one at start.
	// B165: forgotten once it is dead: its join found nobody (HostUnreachable), no such code (UnknownCode, NotACode),
	// or its room closed for this guest (the host left), so Join never offers a code that cannot work.
	const std::string& LastRoom() const { return lastCode_; }
	void SetLastRoom(std::string code) { lastCode_ = std::move(code); }
	// B165: the codes this PC hosted lately (native::Room::Hosted), saved with the settings; Join warns about them.
	const std::vector<std::string>& HostedRooms() const { return lifecycle_.Hosted(); }
	void SetHostedRooms(std::vector<std::string> codes) { lifecycle_.SetHosted(std::move(codes)); }
	// B165: a room picked from the public list could not be joined (its code is dead): RoomLink fetches the list again.
	// True once per such failure.
	bool TakeListRefresh() { return std::exchange(listRefresh_, false); }
	// A join that failed (its bridge gave a fault before the seat) ended itself in Pump: the room is left here, so Back
	// leaves a clean Join screen; true once, for the sidecar to end the bridge and keep the fault's words.
	bool TakeFailedJoin() { return std::exchange(failedJoin_, false); }
	// One more each time the shell changed the settings or the last room, for the sidecar's save (EmberSettings.hxx).
	std::uint64_t SettingsRevision() const { return settingsRevision_; }
	// Why the last save failed (empty once one is written): the shell's Settings say they were not saved.
	void SetSettingsError(std::string error) { settingsError_ = std::move(error); }

	// SFXT-SHELL: SFxT's own screens (src/sfxt/ui/shell, SFXT_SHELL=sfxt) read what the view above is built from and
	// drive the same native-room lifecycle Carry does. Additive; the mapping layer above stays until parity (BUILD_PLAN
	// "SFXT-SHELL", Migration).
	const std::string& ClosedWhy() const { return closed_; }
	ui::NativeRoomView NativeView(const native::Inputs& in) const { return lifecycle_.View(in); }
	// The native room's action and its bookkeeping (Carry's host, join and leave go through it too): Host and Join open
	// this machine's side of the room (a join keeps its code for Join next time), Leave ends it, Browse marks a list
	// asked for.
	native::Effect Lifecycle(const ui::NativeAction& action, const native::Inputs& in);
	// The shell changed the settings or the last room: one more revision, so the sidecar's save queues a write.
	void NoteSettingsChanged() { Changed(); }

private:
	void Open(native::Origin origin, const native::Inputs& in);
	void AnswerIdentity(const sf4e::netplay::IdentityRequest& request);
	void AnswerPublic(const sf4e::netplay::tournament::Command& command, const native::Inputs& in, std::vector<native::Effect>& out);
	void CarryRoom(const sf4e::room::Action& action);
	void Changed() { ++settingsRevision_; }
	// The room's delay row (ApplyDelay): `selected` is Auto (AutoInputDelayChoice) or frames; a seated member's choice
	// goes to the room at once, its ready flag kept.
	void ApplyDelay(int selected);
	// The lobby gate (SetLobbySeats) for a full, Ready table in s: true when it may start now.
	bool LobbyReady(const room::State& s, std::uint32_t nowMs);

	native::Room lifecycle_;
	std::optional<room::Client> client_;
	sf4e::ui::ShellView view_;
	sf4e::netplay::PlayerPreferences preferences_;
	std::string lastCode_, settingsError_;
	// B165: the code of the join under way until it is seated or fails (Pump), and whether it came from the public list.
	std::string joining_;
	bool joinFromList_ = false, listRefresh_ = false, failedJoin_ = false;
	void JoinEnded(bool dead);
	std::uint64_t settingsRevision_ = 0;
	// Join offers the last room once each time its screen opens (ShellView::pendingJoinLink, not joined by itself).
	bool joinOffered_ = false;
	std::string joinOffer_;
	std::uint64_t joinOffers_ = 0;
	// Each room this machine opens is a new one to the shell (Generation::room, Snapshot::roomEpoch).
	std::uint64_t rooms_ = 0;
	// The public-listing edge (TakePublicListing), keyed on the room epoch: the last epoch a !public/!private was emitted
	// for, and the listed state then. Reset by construction when rooms_ advances (a new create), so a re-created public
	// room re-lists (the old RoomLink function-local static went stale across rooms and never re-sent the host's !public).
	std::uint64_t publicEpoch_ = 0;   // 0 = never emitted
	bool publicListed_ = false;
	// The public list's refreshes so far: one more each time a fetch the shell asked for ends.
	bool listPending_ = false;
	std::uint64_t listed_ = 0;
	// A ticket or create the public rooms panel asked for, answered on the next View.
	std::optional<sf4e::netplay::tournament::Command> admission_;
	// Why the last room ended for this machine (the client closed), shown until another opens.
	std::string closed_;
	std::uint32_t now_ = 0;
	bool opened_ = false;
	// This machine's seat team went to the room (SeatPick).
	bool picked_ = false;
	// The next Frame opens on Online play: the first, and the first after Ember's UI closed.
	bool showOnline_ = true;
	bool autoReady_ = false;
	std::uint32_t readyAskedAt_ = 0;
	room::Mode hostMode_ = room::Mode::Singles;
	// The host: since when each other member is up on the bridge (0 not up), for the start's wait for its hello.
	std::array<std::uint32_t, room::kMaxMembers> upSince_{};
	// SetExpectedMembers: the room's expected members, since when this machine hosts it (0 not yet), and whether its
	// first match is past the wait.
	int expected_ = 0;
	std::uint32_t hostSince_ = 0;
	bool settled_ = false;
	std::vector<std::string> notes_;
	// B2: the members a refusal note was said for (by member id), until they leave or the room ends.
	std::array<bool, room::kMaxMembers> refusalTold_{};
	std::string fingerprintParts_;
	void NoteRefusals(const room::State& s);
	std::string SelfName(const native::Inputs& in) const;
	std::string fixedName_;
	void PinName() { if (!fixedName_.empty()) preferences_.displayName = fixedName_; }
	// SetLobbySeats, SetStatus and the lobby wait (LobbyReady): since when a full, Ready table waits (0 not), its lines.
	bool lobbyGate_ = false, lobbyWaitTold_ = false;
	std::array<bool, room::kMaxMembers> inLobby_{};
	std::uint32_t lobbyWaitSince_ = 0;
	std::string lobbyWaiting_, lobbyProblem_, progress_, problem_;
	std::vector<std::string> problems_;
	sf4e::netplay::RoomState lastRoom_ = sf4e::netplay::RoomState::Idle;
};

} // namespace sfxt::ember
