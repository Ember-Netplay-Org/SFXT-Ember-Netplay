#pragma once
// The SFxT room (PIVOT_SF4_STYLE.md "ROOM"): SF4 Ember's room model (ember/src/session/RoomModel*, its
// common/RoomRules.hxx) cut to what SFxT plays. One table: P1 against P2 (1v1), or P1 and P3 against P2 and P4 (2v2,
// four humans), fed by a line, with a rotation after each set (winner stays by default; loser stays and both rotate
// as in Ember's RoomRules). Everyone not fighting watches the match as a GGPO spectator. The host's rules: mode,
// rounds, timer, stage, delay policy, rotation and set length.
// The host's Authority is the only writer; guests see its State (RoomProtocol.hxx carries it) and ask for changes.
// Pure: no Windows, network, game or clock. RoomClient.hxx runs it over the bridge's room lines.
#include "../net/DelayChoice.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::room {

// D9: the bridge seats six members (seats 0..5). A member's id is its bridge seat; the room's host is seat 0 (I5).
constexpr int kMaxMembers = 6;
constexpr int kHostId = 0;
constexpr int kNoMember = -1;
// The table's seats P1..P4. A seat's side is its index % 2: P1 and P3 play side 1, P2 and P4 side 2. 1v1 uses P1, P2.
constexpr int kSeats = 4;
// The game's four select slots (Match.cxx ForceMatch): side 1 point, side 1 partner, side 2 point, side 2 partner.
constexpr int kSlots = 4;
// ponytail: every fighter offers the same costumes and colours until the game's table says what each has (the room
// screen had the same limits).
constexpr int kCostumes = 2;
constexpr int kColours = 10;
// A member's own input delay choice: 0 Auto, else frames up to GGPO's prediction window (the SFXT_DELAY bound).
constexpr int kMaxDelay = net::kMaxDelayOverride;
// I1: names are ASCII, at most 15 characters (EmberNetMember::name holds 16 with the NUL).
constexpr std::size_t kMaxNameBytes = 15;
// The game data fingerprint (Room.cxx Fingerprint: "patch=<id>-<version>;gameplay=<hash>;content=<hash>").
constexpr std::size_t kMaxFingerprintBytes = 255;
// The longest set: first to 10 games, as Ember's MaxSetLength.
constexpr int kMaxFirstTo = 10;

// One fighter: the game's character code ("RYU", the strings beside its character table), costume and colour.
struct Fighter {
	std::string chara;
	int costume = 0, colour = 0;
	bool operator==(const Fighter& o) const { return chara == o.chara && costume == o.costume && colour == o.colour; }
	bool operator!=(const Fighter& o) const { return !(*this == o); }
};
// Three upper-case letters or digits, a costume and a colour in range.
bool ValidFighter(const Fighter& fighter);

// A member's picks. 1v1: its team, point then partner. 2v2: it plays one fighter, its point.
struct Pick {
	Fighter point, partner;
	bool operator==(const Pick& o) const { return point == o.point && partner == o.partner; }
	bool operator!=(const Pick& o) const { return !(*this == o); }
};

enum class Mode : std::uint8_t { Singles, Pairs };
// The seats a mode plays: P1 and P2, or all four.
constexpr int SeatsIn(Mode mode) { return mode == Mode::Pairs ? 4 : 2; }
constexpr int SideOfSeat(int seat) { return seat % 2; }

// Ember's RotationMode: after a set, who keeps their seat; the rest go to the back of the line.
enum class Rotation : std::uint8_t { WinnerStays, LoserStays, BothRotate };
constexpr bool RotationKeeps(Rotation rotation, bool won) {
	return rotation == Rotation::WinnerStays ? won : rotation == Rotation::LoserStays && !won;
}

// Whose input delay the fighters play at. Auto: the GGPO session's own from the measured round trip (DELAY), whatever
// the members chose. Shared: every fighter at the highest of the fighters' choices (an Auto choice counts as the auto
// delay). Own: each fighter at its own choice, as SF4 Ember's DelayPolicy::Own. The match carries the choices; the
// session resolves them (it knows the auto delay).
enum class DelayPolicy : std::uint8_t { Auto, Shared, Own };

// ponytail: the round counts and timers of the game's Versus options as the room offers them; the START package maps
// them onto the host's Battle::Setting. A timer of 0 is no time limit.
constexpr int kRoundCounts[] = {1, 3, 5};
constexpr int kTimers[] = {30, 60, 99, 0};
// The stages the host can pick (const.lua "fields", type NORMAL and the bosses), as Room.cxx's RoomStages.
const std::vector<std::string>& Stages();

struct Rules {
	Mode mode = Mode::Singles;
	int rounds = 3, timer = 99;
	// A code of Stages(), or empty for a random one, drawn by the host when the match starts.
	std::string stage;
	DelayPolicy delay = DelayPolicy::Auto;
	Rotation rotation = Rotation::WinnerStays;
	// A set is first to this many games; the rotation comes after the set.
	int firstTo = 1;
	bool Valid() const;
	bool operator==(const Rules& o) const {
		return mode == o.mode && rounds == o.rounds && timer == o.timer && stage == o.stage && delay == o.delay &&
		       rotation == o.rotation && firstTo == o.firstTo;
	}
	bool operator!=(const Rules& o) const { return !(*this == o); }
};

// Whether a member wants to play (it stands in the line when not seated) or only watches.
enum class Role : std::uint8_t { Play, Watch };

struct Member {
	int id = kNoMember;
	std::string name;
	Role role = Role::Play;
	// Its game data is the host's (fingerprints equal). A member that differs can neither play nor watch (a spectator
	// simulates the match too): it stays in the room, apart, and the screen says why.
	bool compatible = true;
	bool ready = false;
	int delay = 0; // its input delay choice, 0 = Auto
	Pick pick;
	int wins = 0, losses = 0, streak = 0; // games won and lost in this room; games won in a row
};

enum class Phase : std::uint8_t { Lobby, Playing };

struct Table {
	std::array<int, kSeats> seats{kNoMember, kNoMember, kNoMember, kNoMember};
	// Members waiting for a seat, in order. Every compatible member who plays and is not seated is in it, once.
	std::vector<int> line;
	// The set's games won by side 1 and side 2.
	std::array<int, 2> score{0, 0};
};

// A select slot's player: the member whose machine owns it and the fighter it plays.
struct SlotPlay {
	int member = kNoMember;
	Fighter fighter;
};
// A playing machine: the slots it owns (I8 mask, bit = slot) and its delay choice.
struct Machine {
	int member = kNoMember;
	std::uint32_t mask = 0;
	int delay = 0;
	bool operator==(const Machine& o) const { return member == o.member && mask == o.mask && delay == o.delay; }
};

// What the START package forces on every machine: the picks per slot, the stage, the rules, which machines play which
// slots (I8 order: by lowest slot, the first is GGPO's player 1) and who watches.
struct Match {
	std::uint32_t id = 0;
	Rules rules;
	std::string stage; // the stage code it plays, never random
	std::array<SlotPlay, kSlots> slots;
	std::vector<Machine> machines;
	std::vector<int> spectators;
	// 0 side 1, 1 side 2, -1 not a fighter.
	int SideOf(int member) const;
	bool Fights(int member) const { return SideOf(member) >= 0; }
	bool Watches(int member) const;
};

// Failed: the match's session could not open (PIVOT_SF4_STYLE: no fallback, the room says why). It was never played,
// so it counts for no one.
enum class Outcome : std::uint8_t { Side1, Side2, Draw, Abandoned, Failed };
// A Failed match's reason, as the room keeps it: printable ASCII, at most this long.
constexpr std::size_t kMaxWhyBytes = 64;
struct Result {
	std::uint32_t match = 0;
	Outcome outcome = Outcome::Draw;
	// The winning side's members, by id (none for a draw, an abandoned or a failed match).
	std::vector<int> winners;
	std::string why; // Failed only
	bool operator==(const Result& o) const { return match == o.match && outcome == o.outcome && winners == o.winners && why == o.why; }
};

struct State {
	// Every applied change counts once; a guest takes a state only when it is newer.
	std::uint32_t revision = 0;
	Rules rules;
	bool listed = false; // on the public room list
	std::vector<Member> members; // by id
	Table table;
	Phase phase = Phase::Lobby;
	std::uint32_t matches = 0;   // the last match's id (0 before the first)
	std::optional<Match> match;  // while Playing
	std::optional<Result> last;  // the last match's result

	const Member* Find(int id) const;
	// Its table seat (0..3), or -1.
	int SeatOf(int member) const;
	// Its place in the line from 0, or -1.
	int PlaceOf(int member) const;
};

// Why the Authority refused a change.
enum class Refusal : std::uint8_t {
	None,
	NotMember,     // no such member (or not joined yet)
	Full,          // six members already
	Taken,         // the id is a member already
	Playing,       // not while its match runs
	BadPick,       // an invalid fighter, or one fighter twice in a team
	BadRules,
	BadDelay,
	NotSeated,     // Ready is for seated members
	Differs,       // its game data differs from the host's
	SeatsOpen,     // Start: the table is not full
	NotReady,      // Start: a seated member is not ready
	SameFighter,   // Start: a 2v2 side has one fighter twice
	NotInMatch,    // Report: from a member that does not fight in it
	OtherMatch,    // Report: not the running match
};
const char* Why(Refusal refusal);

// The host's room: the only writer of the State.
class Authority {
public:
	// The host is member kHostId; `fingerprint` is its game data, every other member's is compared with it.
	Authority(std::string hostName, std::string fingerprint);
	const State& Now() const { return state_; }

	Refusal Join(int id, std::string name, const std::string& fingerprint);
	// A member left (its bridge seat went down, or it closed the room). A fighter leaving abandons the match.
	void Leave(int id);
	Refusal SetPick(int id, const Pick& pick);
	Refusal SetReady(int id, bool ready, int delay);
	// Play: it stands in the line; Watch: it leaves its seat or the line and only watches. A fighter of the running
	// match (the host too) keeps its seat until the match is over; then the line's front takes it.
	Refusal SetRole(int id, Role role);
	Refusal SetRules(const Rules& rules);
	void SetListed(bool listed);
	Refusal StartBlocker() const;
	// The host starts: the match its machines force. `random` draws a random stage (the host's own entropy).
	std::optional<Match> Start(std::uint32_t random);
	// A fighting machine says how the running match ended (Failed: `why` its session did not open). The first report
	// counts; the match is over then.
	Refusal Report(int from, std::uint32_t match, Outcome outcome, const std::string& why = {});

private:
	Member* Find(int id);
	// Keeps the line's invariant and, in the lobby, fills the open seats from its front.
	void Seat();
	void Finish(Outcome outcome, std::string why = {});
	void ClearReady();
	void Changed() { ++state_.revision; }

	State state_;
	std::string fingerprint_;
};

// Why the host may not start now (None when it may): the table's seats are not all taken and ready, or a 2v2 side
// has one fighter twice. Guests read it from their copy of the state, as the host does.
Refusal StartBlocker(const State& state);
// The match's machines from its slots and the members' delay choices (by lowest slot, as I8 orders GGPO's players).
std::vector<Machine> MachinesOf(const std::array<SlotPlay, kSlots>& slots, const std::vector<Member>& members);
// The one name rule (xlive's DisplayName, I1 NAME): printable ASCII without the spaces around it, at most
// kMaxNameBytes; "" when nothing is left.
std::string PlayerName(const std::string& name);
// SFXT_NAME as xlive signs in with it (xlive::CleanUserName, I1: the XUID hash's rule, never changed): printable ASCII,
// at most kMaxNameBytes, not trimmed; "Player" when nothing is left.
std::string FixedPlayerName(const std::string& name);
// A name as the room keeps it: PlayerName, else "Player <id + 1>".
std::string CleanName(const std::string& name, int id);
// A Failed match's reason as the room keeps it: printable ASCII, at most kMaxWhyBytes, never empty.
std::string CleanWhy(const std::string& why);

} // namespace sfxt::room
