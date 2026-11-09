#pragma once
// A room match as the game's online battle (ROOM-BATTLE, BUILD_PLAN "EMBER-UI" items 2-4, PIVOT_SF4_STYLE): one
// machine's side of the glue between the Ember room (RoomModel.hxx, the match its host started) and the game's online
// battle on GGPO (SC2) that FLOW walks to underneath (LobbyFlow.hxx).
//
// The room's line decides who fights, not the game's lobby. Every member of the room is in the room host's Endless
// lobby (FLOW took it there); the game's lobby goes on to a battle once members are Ready there, and every member
// comes along (the ones not Ready watch it as GGPO spectators, SC2). So the match's fighters, and only they, press the
// lobby's Ready, once every member of the match is in the lobby (each member says so with an I8 `lobby here` line):
// a member missing from the battle would leave the battle plan invalid (SlotMap: a member without bslots).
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

// The game's Endless lobby as this machine sees it this frame.
struct LobbyView {
	bool open = false;  // this machine is in the lobby (EB_Lobby) and it takes the Ready now
	int ready = -1;     // this machine's player is Ready there: 1, 0, or -1 not known
};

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

class RoomBattle {
public:
	// From the match until its battle has planned (a slow first walk to the lobby included), else it fails.
	static constexpr std::uint32_t kBattleWaitMs = 240000;
	// A Ready the lobby did not take (it still says Not Ready) is pressed again after this long.
	static constexpr std::uint32_t kReadyRetryMs = 8000;

	// This machine's member id (its bridge seat), -1 until seated.
	void SetSelf(int self) { self_ = self; }
	// A match the room started (every machine of the room gets the same one).
	void OnMatch(const Match& match, std::uint32_t nowMs);
	// The match the room runs now (null in its lobby): a match the room ended (a fighter left, another fighter's report)
	// is over here too, and a spectator the room left out of it (gone) is not waited for.
	void OnRoomMatch(const Match* running);
	// The game's lobby this frame.
	void OnLobby(const LobbyView& lobby, std::uint32_t nowMs);
	// A member's `lobby here` / `lobby away` line, and a member whose seat went down.
	void OnMemberLobby(int seat, bool here);
	void OnMemberGone(int seat);
	// The online battle: its plan decided (a ready plan's machines), its end (the rounds-won side as
	// OnlineBattleLog's Winner: 0 the slots 0-1, 1 the slots 2-3, -1 a draw), or its cancel (why, as the HUD says it).
	void OnBattlePlan(int battle, const std::vector<PlannedMachine>& machines);
	void OnBattleOver(int battle, int winnerSide);
	void OnBattleCancelled(int battle, const std::string& why);
	// The budgets (any frequent caller).
	void Tick(std::uint32_t nowMs);

	// Press the lobby's Ready now (true once per press).
	bool TakeReady();
	// What goes back to the room, once per match (a fighter's only: a watcher's report is not the room's).
	std::optional<BattleReport> TakeReport();
	// The log lines of what happened since the last call ("room: ..."), oldest first.
	std::vector<std::string> TakeNotes();

	const std::optional<Match>& Current() const { return match_; }
	BattleRole Role() const;
	// The fighter this machine plays in each of its own slots, point then partner (1v1: both; 2v2: the point only).
	std::vector<Fighter> OwnPicks() const;
	// Every member of the match (fighters and spectators) has said it is in the lobby, this machine included.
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
	std::uint32_t takenAt_ = 0, readyAt_ = 0;
	bool readyPending_ = false, reported_ = false, lobbyOpen_ = false;
	int battle_ = 0;            // the match's battle (its I10 number), 0 until it planned
	int lastBattle_ = 0;        // the newest battle this machine has seen planned
	std::array<int, 2> sideSeat_{kNoMember, kNoMember}; // the plan's owner of the game's slots 0-1 and 2-3
	std::array<bool, kMaxMembers> here_{};
	std::optional<BattleReport> report_;
	std::vector<std::string> notes_;
};

} // namespace sfxt::room
