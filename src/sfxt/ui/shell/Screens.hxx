#pragma once
// SFXT-SHELL: the screens' ids, one frame's facts and the screens' rows (internal to src/sfxt/ui/shell and its unit
// test). The rows are plain MenuEntry values, built without an ImGui frame, so the test reads them as the menu would.
#include "BoardView.hxx"
#include "../EmberOnline.hxx"

#include <ui/MenuNavigation.hxx>
#include <ui/MenuRows.hxx>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace sfxt::shell {

// The screens (MenuNavigation ids). Online play is the root: SFxT has no Home beyond it (ROOM_CONNECT_UX §5.3.1).
inline constexpr const char* kOnline = "online";
inline constexpr const char* kCreate = "create";
inline constexpr const char* kJoin = "join";
inline constexpr const char* kPublic = "public-rooms";
inline constexpr const char* kRoom = "room";
inline constexpr const char* kRoomOptions = "room-options";
inline constexpr const char* kSettings = "settings";

// Settings' tabs: their ids are the SF4 shell's tab screens, so the lab names both shells' alike.
inline constexpr std::pair<const char*, const char*> kSettingsTabs[] = {
    {"tab-player", "Player"}, {"tab-matches", "Matches"}, {"tab-interface", "Interface"}};
inline constexpr int kSettingsTabCount = static_cast<int>(sizeof kSettingsTabs / sizeof kSettingsTabs[0]);

// The longest code Join takes: the sidecar's ticket buffer (NativeRoom.cxx kMaxCode), so a host's long ticket, shared
// while the code service is away, joins too.
inline constexpr std::size_t kMaxCodeBytes = 511;

// Everything one frame knows, built once in Shell::Frame.
struct Model {
	ember::Online& online;
	const native::Inputs& in;
	const StageFacts& facts;
	room::Client* client;    // online.Client(): this machine's side of the room, null outside one
	const room::State* state; // the room as this machine knows it: null until a guest has the host's state
	int self;                // client->Self(), room::kNoMember without a client
	ui::NativeRoomView nv;   // online.NativeView(in)
	// The board shows: the host's state is here, or the room has none to send (the hub, a host that stays silent).
	bool InRoom() const;
	// This machine's member while its delay choice may go to the room (the board's and Settings' delay rows, ready
	// kept): a member of the room's state that does not fight its running match (the room refuses a fighter's change,
	// RoomModel SetReady); null otherwise. Seated or not: a member in the line or watching carries its choice too. (SF4
	// Ember's shell, Online::ApplyDelay, sends it for a seated member only; the others' goes with their Ready once seated.)
	const room::Member* DelayMember() const;
};

// Online play: Create, Join, Public rooms (closed while EntryBlocker says why, or while in a room: then Your room leads
// back to it) and Settings.
std::vector<sf4e::ui::MenuEntry> OnlineRows(const native::Inputs& in, bool inRoom = false);
// Create: exactly what the native mode takes (mode, rotation, the set, rounds, timer) and the visibility, then host.
std::vector<sf4e::ui::MenuEntry> CreateRows(const room::Rules& draft, bool wantPublic);
// Join: the code box (the on-screen keyboard with a pad) and Join.
std::vector<sf4e::ui::MenuEntry> JoinRows(const std::string& code, bool enabled);
// Public rooms: a card per room ("room-<code>"), a locked one disabled with the update-both words, then Refresh.
std::vector<sf4e::ui::MenuEntry> PublicRoomRows(const std::vector<RoomCard>& cards, bool listing, bool canJoin = true);
// The room board's members, one InfoRow each ("member-<id>"): what speech reads for a row ("Akira, in lobby, ready").
std::vector<sf4e::ui::MenuEntry> MemberRows(const Board& board);
// The room board's actions: Ready first (the one primary action), this player's delay and role, the host's table
// options and listing, then leave (or close) the room.
std::vector<sf4e::ui::MenuEntry> BoardRows(const Board& board);
// The table's rules again (Create's ids), editable by the host in the lobby, then the host's listing and close.
std::vector<sf4e::ui::MenuEntry> TableOptionRows(const Board& board, const room::Rules& rules);
// Left (-1) or Right (1) on a rule row: the game's own choices, held at their ends as the kit's value rows are.
// Rounds kRoundCounts, timer kTimers (0 "No limit"), mode, rotation, first-to 1..kMaxFirstTo. False for any other row.
bool AdjustRules(room::Rules& draft, const std::string& id, int delta);

// Settings' rows on tab `tab` (kSettingsTabs): the kit-level panels only (name, button prompts, speech; the input
// delay and Create's default visibility; the interface size). `inRoom` keeps the name as the room knows it.
std::vector<sf4e::ui::MenuEntry> SettingsRows(int tab, const sf4e::netplay::PlayerPreferences& p, bool inRoom);
// Speech and how it reads, as SF4 Ember's Accessibility rows are (rewritten here, the shell's being ApplicationShell's).
std::vector<sf4e::ui::MenuEntry> SpeechSettingsRows(const sf4e::netplay::SpeechPreferences& speech, bool canEdit);
// Left or Right on a settings row; false for any other row.
bool AdjustSettings(sf4e::netplay::PlayerPreferences& p, const std::string& id, int delta);

} // namespace sfxt::shell
