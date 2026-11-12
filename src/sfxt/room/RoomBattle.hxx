#pragma once
// A room match as the game's online battle (ROOM-BATTLE, BUILD_PLAN "EMBER-UI" items 2-4, PIVOT_SF4_STYLE): one
// machine's side of the glue between the Ember room (RoomModel.hxx, the match its host started) and the game's online
// battle on GGPO (SC2) that FLOW walks to underneath (LobbyFlow.hxx).
//
// The room's line decides who fights, not the game's lobby. Every member of the room is in the room host's Endless
// lobby (FLOW took it there). The game's lobby pairs the first two of its queue (member order; after a battle the loser
// goes to its back, so it keeps the room's winner-stays line) and starts their battle once both are Ready; every other
// member comes along and watches it as a GGPO spectator (SC2). Only the match's fighters ask for the lobby's Ready,
// once every member of the match is in the lobby (each member says so with an I8 `lobby here` line): a member missing
// from the battle would leave the battle plan invalid (SlotMap: a member without bslots). A head pair that is not the
// room's never gets both Ready: the lobby's countdown sends the not-Ready side to the back, until the room's pair leads.
//
// The battle that plans after the fighters' Ready is the match's. Its plan's fighting machines must be the match's
// fighters (else the game paired others: the match fails with that reason). Its end goes back to the room as the
// fighter saw it: the winning side (mapped through the plan's slot owners onto the room's sides: the game may put the
// room's P1 on its side 2), a draw, or Failed with why the rollback session did not open (ROLLBACK-ONLY's cancel), or
// why no battle came. The room then applies its rotation and its host starts the next match.
//
// Pure: no Windows, game or network. The sidecar (Sidecar.cxx, RoomLink.cxx) feeds it the room's matches and state,
// the lobby's view, the members' lobby lines and the online battle's plan, end and cancel, and acts on TakeReady and
// TakeReport.
#include "RoomModel.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::room {

// What this machine does in the match it runs.
enum class BattleRole { None, Fighter, Watcher };

// A machine of the online battle's plan (SlotMap): its seat (the member id) and its slots (I8 mask).
struct PlannedMachine {
	int seat = kNoMember;
	std::uint32_t mask = 0;
};


// The game's sides (0 or 1, as OnlineBattleLog's Winner) of the director's slots (2V2-FIX, LOBBY_HOOKS §11.1): slot j
// is Battle::Setting record j, and InitSetting (C 0xA9A2D0) gives each side one record per id in the battle's matchup
// (root +0xE8, the lobby's u32[4]: side 0 {point, partner}, side 1 {point, partner}), 1 or 2 per side independently. So
// side 0 is the first `side0Slots` slots and side 1 the rest: 1v1 (1,1), 2v2 (2,2), a team against a solo (2,1) or
// (1,2), which the Endless lobby pairs natively. A solo plays both of its characters on its one slot.
int SideOfSlot(int slot, int side0Slots);
// Side 0's slot count: from the battle's matchup when one is known (kNoLobbyPlayer empty) and its ids count every human
// slot of the battle (the plan's masks together); else from the slot count when it says it (2: 1v1, 4: 2v2); else 0,
// unknown (three slots and no matchup: the solo may be on either side).
constexpr std::uint32_t kNoLobbyPlayer = 0xFFFFFFFFu;
int Side0Slots(std::uint32_t slots, const std::array<std::uint32_t, 4>* matchup);

// 2V2: the match's members in the order of the game lobby's matchup (side 1 point, side 1 partner, side 2 point, side
// 2 partner; LobbyPairing.hxx): 1v1 P1 at 0 and P2 at 2 (each plays both of its team's fighters, 1 and 3 empty), 2v2
// P1, P3, P2, P4 (its slots). The game's stage select gives each listed player its Battle::Setting record in this order
// (C 0xAA5240), which is the director's slot order: so in 2v2 the slots are the room's.
std::array<int, kSlots> LobbySeatsOf(const Match& match);

// What goes back to the room (roomlink::Report).
struct BattleReport {
	std::uint32_t match = 0;
	Outcome outcome = Outcome::Draw;
	std::string why; // Failed only
	bool operator==(const BattleReport& o) const { return match == o.match && outcome == o.outcome && why == o.why; }
};

// Why a match failed before or without its battle (the room keeps the text, CleanWhy).
constexpr const char* kWhyNoBattle = "no battle came within 4 minutes";
constexpr const char* kWhyOtherFighters = "the game paired other fighters";
constexpr const char* kWhyOtherTeams = "the game paired other teams";
constexpr const char* kWhySidesUnknown = "the game's sides are unknown (three slots and no matchup)";

class RoomBattle {
public:
	// From the match until its battle has planned (a slow first walk to the lobby included), else it fails.
	static constexpr std::uint32_t kBattleWaitMs = 240000;

	// This machine's member id (its bridge seat), -1 until seated.
	void SetSelf(int self) { self_ = self; }
	// A match the room started (every machine of the room gets the same one).
	void OnMatch(const Match& match, std::uint32_t nowMs);
	// The room now: the match it runs (null in its lobby; a match the room ended, a fighter left or another fighter's
	// report, is over here too, and a spectator the room left out of it, gone, is not waited for) and its members on the
	// host's game data, every one of whom the battle's plan waits for (one who joined after the match began included).
	void OnRoom(const Match* running, const std::vector<int>& members);
	// This machine is on the game's lobby screen (EB_Lobby) or not.
	void OnLobby(bool open);
	// A member's `lobby here` / `lobby away` line, and a member whose seat went down.
	void OnMemberLobby(int seat, bool here);
	// BETA3: another member said it is on the game's lobby screen (its last `lobby here` / `lobby away`).
	bool MemberInLobby(int seat) const { return seat >= 0 && seat < kMaxMembers && here_[seat]; }
	void OnMemberGone(int seat);
	// The online battle: its plan decided (a ready plan's machines, and side 0's slot count, Side0Slots; 0 unknown), its
	// end (the rounds-won side as OnlineBattleLog's Winner, -1 a draw), or its cancel (why, as the HUD says it).
	void OnBattlePlan(int battle, const std::vector<PlannedMachine>& machines, int side0Slots = 0);
	void OnBattleOver(int battle, int winnerSide);
	void OnBattleCancelled(int battle, const std::string& why);
	// The budgets (any frequent caller).
	void Tick(std::uint32_t nowMs);

	// This machine should be Ready in the game's lobby now: it fights the match, every member is in the lobby and its
	// battle has not planned. The game's Ready is idempotent (Not Ready is its own call), so the caller asks it again
	// every few seconds while this holds: the game takes it only once this machine is one of the lobby's next two in
	// its queue (sfxt-re, 0xAA8380), which a not-Ready head pair's countdown brings about.
	bool WantsReady() const { return stage_ == Stage::Readied && lobbyOpen_; }
	// What goes back to the room, once per match (a fighter's only: a watcher's report is not the room's).
	std::optional<BattleReport> TakeReport();
	// The log lines of what happened since the last call ("room: ..."), oldest first.
	std::vector<std::string> TakeNotes();

	const std::optional<Match>& Current() const { return match_; }
	BattleRole Role() const;
	// The fighter this machine plays in each of its own slots, point then partner (1v1: both; 2v2: the point only).
	std::vector<Fighter> OwnPicks() const;
	// Every member of the match (fighters and spectators) and of the room has said it is in the lobby, this machine
	// included.
	bool AllInLobby() const;
	// The match's battle has planned and not ended yet.
	bool InBattle() const { return stage_ == Stage::Battle; }

private:
	enum class Stage { Idle, Waiting, Readied, Battle, Done };
	void Report(Outcome outcome, std::string why = {});
	void Drop(const char* why);
	std::vector<int> Members() const;
	void Note(std::string note) { notes_.push_back(std::move(note)); }

	int self_ = kNoMember;
	std::optional<Match> match_;
	Stage stage_ = Stage::Idle;
	std::uint32_t takenAt_ = 0;
	bool reported_ = false, lobbyOpen_ = false;
	int battle_ = 0;            // the match's battle (its I10 number), 0 until it planned
	int lastBattle_ = 0;        // the newest battle this machine has seen planned
	std::array<int, 2> sideSeat_{kNoMember, kNoMember}; // a plan owner of a slot of the game's side 0 and of side 1
	std::array<bool, kMaxMembers> here_{};
	std::vector<int> roomMembers_;
	std::optional<BattleReport> report_;
	std::vector<std::string> notes_;
};

} // namespace sfxt::room
