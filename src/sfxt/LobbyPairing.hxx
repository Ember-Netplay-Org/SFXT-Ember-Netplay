#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The room decides who fights in the game's Endless lobby (BUILD_PLAN §3 2V2; ADDRESSES.md "2V2"). The lobby's host
// pairs the first two units of its queue (C 0xBAD270: a unit is a member, or a member and its partner, whose record
// follows it) into a matchup of two sides by two slots, sends it to every member, and starts the battle once every
// matched player is Ready (C 0xBAD380). The room's host is the lobby's host (seat 0): it takes the queue fill's result
// and puts the room's next pair in its place (the matchup's order is the room's: side 1 point, side 1 partner, side 2
// point, side 2 partner), with the ids every member gives of its own player in the lobby's session (`lobby player`,
// I8). A 2v2 match is the game's team battle: its two points pair first, each forms its team with the room's partner
// as the lobby's Form Team does (the lobby menu's IListener vf10, C 0xAA8F30), and the partner answers the request box
// Yes as its Yes button does (2V2-FIX: the box's answer set and its close called; the pad's Confirm would take the
// box's default, which is No for a team request); only then are the four Ready, so the lobby never starts the points
// alone. A point whose request is refused says so on each refusal and, from the third, that the 2v2 cannot start.
// The rules here are plain code on a view of the lobby; OnlineLobby.cxx reads the game, LobbyCalls.cxx makes the calls.
namespace sfxt::lobby {

// The lobby's "nobody" (a matchup's empty slot, a record's no partner): -1.
constexpr uint32_t kNoPlayer = 0xFFFFFFFFu;

// I8 addition (2V2): every member, once its player in the lobby's session is known, says its id to every other member
// (again when it changes and to each one that comes up later): `lobby player <id>`, the id in hex (the session's
// player id, Player_XLive +4, as the lobby's matchup and queue carry it). Mixed builds: an older sidecar ignores it, and
// a room host without a member's id leaves the pairing to the game's queue (as before 2V2).
constexpr std::string_view kLobbyPlayerPrefix = "lobby player ";
std::string LobbyPlayerLine(uint32_t id);
// The id of a `lobby player` line, or nothing for any other line (and for kNoPlayer).
std::optional<uint32_t> LobbyPlayerOf(std::string_view line);

// One record of the lobby model's queue (24 bytes at model +0x7F0, its order the queue's; C 0xADD2E0, 0xADDAC0).
struct QueueRecord {
	uint32_t id = kNoPlayer;
	uint32_t partner = kNoPlayer; // its team's other member (-1 none)
	uint32_t pending = kNoPlayer; // a team request it sent or got, not answered yet (-1 none)
	uint32_t phase = 0;           // 0 entering, 1 in the lobby, 2 leaving for the select or the battle
	uint32_t busy = 0;            // not 0: the queue fill passes it by
	uint32_t team = kNoPlayer;    // its team's number (0..2), -1 none
};
// The lobby's matchup (u32[4]): side 1 {point, partner}, side 2 {point, partner}; kNoPlayer empty.
using Matchup = std::array<uint32_t, 4>;
constexpr Matchup kNoMatchup{kNoPlayer, kNoPlayer, kNoPlayer, kNoPlayer};
// The game's own queue fill, C 0xBAD270 as plain code: the first two units in queue order, a busy record passed by, a
// record with a partner taking the next record as that partner's.
Matchup QueueFill(const std::vector<QueueRecord>& queue);
std::string DescribeMatchup(const Matchup& m);

// The room's running match as the lobby pairs it: the members (bridge seats) in the matchup's order. 1v1: P1 and P2
// at 0 and 2, 1 and 3 empty (-1); 2v2: P1, P3, P2, P4.
struct Lineup {
	bool pairs = false;
	std::array<int, 4> seats{-1, -1, -1, -1};
	bool operator==(const Lineup& o) const { return pairs == o.pairs && seats == o.seats; }
	bool operator!=(const Lineup& o) const { return !(*this == o); }
};

// The lobby as one machine sees it in one frame of its main task (OnlineLobby.cxx).
struct PairingView {
	bool running = false;             // the lobby is set up (LobbyEvent +0xA8 == 2, +0x8C0 == 1)
	uint32_t self = kNoPlayer;        // this machine's player (the session's local player's id)
	Matchup matchup = kNoMatchup;     // the matchup the lobby has now (LobbyEvent +0x8E0, the host's as sent)
	uint32_t requestWith = kNoPlayer; // the team request this machine sent or got, until it is answered (LobbyEvent +0xB8)
	uint32_t requestBox = 0;          // that request's dialog handle (LobbyEvent +0xB0)
	bool boxTakesInput = false;       // the dialog manager shows a box that reads the pads (step 2, window state 3)
	uint32_t boxHandle = 0;           // that box's handle
	int boxDefault = -1;              // that box's default button (MessageBoxWindow +0x60: 0 the first, Yes; 1 No), -1 unread
	std::vector<QueueRecord> queue;
};

// What this machine does in the lobby this frame.
struct PairingAction {
	enum class Kind {
		None,
		FormTeam, // a 2v2 point: Form Team with the room's partner (id), as the lobby menu's
		Confirm,  // a point's refusal box (NOB_0208, OK alone) up: Confirm (id the box's handle)
		Requeue,  // the room host: send this player to the back of the queue (C 0xADCB70, as the Ready countdown does)
		Accept,   // a 2v2 partner: the room's point's request box (NOB_0209, id its handle) answered Yes, not by a press
	};
	Kind kind = Kind::None;
	uint32_t id = kNoPlayer;
};

class Pairing {
public:
	// Budgets in milliseconds.
	static constexpr uint32_t kRequestEveryMs = 5000;   // a point's Form Team again, while its team is not there
	static constexpr uint32_t kBoxSettleMs = 500;       // a box idle this long before its Confirm (a first press is lost)
	static constexpr uint32_t kBoxRetryMs = 1500;       // the next Confirm while the same box stays up
	static constexpr int kBoxPresses = 3;               // then the box is the player's
	static constexpr int kRefusalsFailed = 3;           // a point's refusals until it says the 2v2 cannot start
	static constexpr uint32_t kTeamAfterYesMs = 10000;  // a partner's Yes with no team in the lobby this long: failed
	static constexpr uint32_t kNudgeAfterMs = 3000;     // the host's matchup is not the room's for this long:
	static constexpr uint32_t kNudgeEveryMs = 5000;     // one requeue (an event that runs the queue fill), at most this often

	// This machine's bridge seat (-1 not seated). Seat 0 is the room's host and the lobby's.
	void SetSelf(int seat);
	// A member's `lobby player` line; a member whose seat went down.
	void OnPlayer(int seat, uint32_t id);
	void OnMemberGone(int seat);
	// The room's running match (nothing when the room is in its lobby).
	void SetLineup(const std::optional<Lineup>& lineup);
	// This machine's player id changed (OnlineLobby says the line); kNoPlayer before the lobby's session has it.
	bool TakeOwnChanged(uint32_t own);

	// The room host's queue fill (C 0xBAD270's result replaced): the room's matchup when the room runs a match, this
	// machine is its host, every member of the match has said its id and every one of them is in the queue, not busy;
	// else nothing (the game's own fill stands) and why.
	std::optional<Matchup> Wanted(const std::vector<QueueRecord>& queue, std::string* why = nullptr) const;
	// One frame of the lobby's main task.
	PairingAction Frame(const PairingView& view, uint32_t now);
	// Whether this machine may be Ready now. 1v1: always (the queue fill gives the room's pair; a pair that is not the
	// room's gets no Ready from the rest). 2v2: only once the lobby's matchup is the room's two teams, so the lobby
	// never starts the points alone (noted once when it comes).
	bool ReadyAllowed(const PairingView& view);

	// The seat of a player id among the members that said theirs (-1 none).
	int SeatOf(uint32_t id) const;
	uint32_t IdOf(int seat) const;
	const std::optional<Lineup>& lineup() const { return lineup_; }
	// "lobby: pairing: ..." lines since the last call, oldest first.
	std::vector<std::string> TakeNotes();

private:
	void Note(std::string note) { notes_.push_back(std::move(note)); }
	PairingAction HostNudge(const PairingView& view, uint32_t now);
	PairingAction Teams(const PairingView& view, uint32_t now);
	PairingAction Answer(const PairingView& view, uint32_t now, PairingAction::Kind kind, const std::string& what);
	PairingAction PartnerTeams(const PairingView& view, uint32_t now, const QueueRecord& me, int pointSeat);

	static constexpr int kSeatCount = 6;
	int self_ = -1;
	std::array<uint32_t, kSeatCount> ids_{kNoPlayer, kNoPlayer, kNoPlayer, kNoPlayer, kNoPlayer, kNoPlayer};
	uint32_t own_ = kNoPlayer;
	std::optional<Lineup> lineup_;
	// The host's matchup not the room's since (none: it is), the last requeue, and the last matchup noted.
	std::optional<uint32_t> mismatchSince_, nudgedAt_;
	std::optional<Matchup> notedWanted_;
	std::string notedWhy_;
	// A point's last Form Team (none since the lineup), and the box being answered.
	std::optional<uint32_t> requestedAt_;
	bool requested_ = false, teamNoted_ = false, readyNoted_ = false;
	uint32_t box_ = 0, boxSince_ = 0;
	std::optional<uint32_t> pressedAt_;
	int presses_ = 0;
	// A point's refusals since the lineup (the last refusal box counted); a partner's first Yes with no team since.
	int refusals_ = 0;
	uint32_t refusedBox_ = 0;
	std::optional<uint32_t> answeredAt_;
	bool failedNoted_ = false;
	std::vector<std::string> notes_;
};

} // namespace sfxt::lobby
