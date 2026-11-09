#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What the sidecar logs about a battle from the game's own input director (BUILD_PLAN §3 SC3, I10): the e2e lines,
// the native checksums and the director's per-round transitions. Plain data and strings, no Windows or game includes,
// so the unit tests drive it with made-up director samples; OnlineBattle.cxx reads the samples from the game.
namespace sfxt::online {

// Input::Director's data D (BATTLE_INPUT §3, Detail::Director: Hex-Rays on Steam 662b50cd, same offsets on Community
// fc1d9604 per RX2). D is *(Input::Director + kDirectorData). Only the fields the log reads.
namespace director {
constexpr size_t kDirectorData = 0x54;
constexpr size_t kOnline = 0x10;     // battle param +0x24 == 1
constexpr size_t kSpectator = 0x14;  // online and no player of type 0
constexpr size_t kDelay = 0x18;      // input delay in frames (adaptive, starts at 1)
constexpr size_t kKey = 0x24;        // rounds played; kInitKey from Init until the first RoundStart
constexpr size_t kSlots = 0x28;      // Request player vector size
constexpr size_t kHumans = 0x4C;     // player types 0 (local) and 1 (remote)
constexpr size_t kLocal = 0x50;      // locally fed: types 0, 2, 3
constexpr size_t kRemote = 0x54;     // type 1
constexpr size_t kFrame = 0x58;      // 0 at each reset, ++ per stepped frame
constexpr size_t kConfirmed = 0x60;  // every human slot has a valid entry below this frame (BATTLE_INPUT §3)
constexpr size_t kMode = 0x88;       // 1 lockstep/delay, 2 predict + rollback (set at Fight when online, not spectating)
constexpr size_t kRollbackRequest = 0x20110, kRollbackFrom = 0x20114, kRollbackCount = 0x20118; // native rollback
constexpr size_t kFighting = 0x20128; // between Fight and Finish/RoundStart
constexpr uint32_t kInitKey = 7;
constexpr int kMaxSlots = 4;
} // namespace director

// The director fields at one instant.
struct DirectorSample {
	uint32_t online = 0, spectator = 0, delay = 0, key = 0, slots = 0, humans = 0, local = 0, remote = 0, frame = 0;
	uint32_t confirmed = 0, mode = 0;
	uint32_t rollbackRequest = 0, rollbackFrom = 0, rollbackCount = 0, fighting = 0;

	// This machine's human slots, as the original round reset computed them (I8 bslots).
	uint32_t LocalHumans() const { return humans & local; }
};

// Each slot's player type from the masks: 0 local human, 1 remote human, 2 computer (types 2 and 3 share the mask),
// -1 past the slot count or in no mask.
std::array<int, director::kMaxSlots> SlotTypes(const DirectorSample& d);

// "e2e: director slots <n> types <t0,t1,t2,t3> local 0x<m> online <0|1> spectator <0|1>"
std::string DirectorSlotsLine(const DirectorSample& d);

// A room member as EmberNet reports it (I6), reduced to what the start line needs.
struct Member {
	int seat;
	bool up;
};
// Who plays and who watches, from this machine's view. Native netcode exchanges no roles (that is SC2's bslots), so
// only this machine's own role is known: it spectates when D+0x14 says so, and every other up member counts as a
// machine. selfSeat -1: no seat (no EmberNet), then the lists are empty.
struct Roles {
	int members = 0; // up members, self included
	std::vector<int> machines, spectators;
};
Roles BattleRoles(const std::vector<Member>& members, int selfSeat, bool selfSpectates);

// "0,1,3", or "-" for none (the verdict reads the digits).
std::string SeatList(const std::vector<int>& seats);

// The rounds-won difference: 0 when side 0 won more, 1 when side 1 did, -1 for a draw.
int Winner(int roundsA, int roundsB);

// The counters of the I10 summary line.
struct BattleCounters {
	int frames = 0;    // updates that stepped the director's frame
	int held = 0;      // updates in Fight whose frame did not move (a stall)
	int rollbacks = 0; // updates where the native rollback request rose or the frame went back
	int deepest = 0, replayed = 0;
	int finals = 0;    // native checksum lines logged
	double slowestMs = 0;
};

// "e2e: battle <n> start: members <k> machines <seats> spectators <seats> delay <d> netcode native|ggpo"
std::string BattleStartLine(int battle, const Roles& roles, int delay, const char* netcode);
// "e2e: battle <n> over: frames <F> rounds <a>-<b> winner <0|1|-1>"
std::string BattleOverLine(int battle, int frames, int roundsA, int roundsB);
// "e2e: battle <n> summary {...}". refused is 0 and desync -1 on native netcode (no GGPO, no sums compared here: the
// verdict compares the native checksum lines); ch3_inputs is -1 here because xlive, not the sidecar, sees the VDP
// records.
std::string BattleSummaryLine(int battle, const BattleCounters& c);
// What the sidecar's GGPO netplay counted in one online battle (SC2), for its summary line.
struct GgpoTotals {
	int rollbacks = 0, deepest = 0, replayed = 0, held = 0, refused = 0, finals = 0;
	int desync = -1; // the first frame whose sums differ, -1 for none
};
// The same line for a battle on GGPO: its rollbacks, held and refused frames, the final sums exchanged and the first
// desync frame come from the netplay; slowest_ms from the director's update times; ch3_inputs stays -1 (xlive counts
// the native input records, D21).
std::string GgpoSummaryLine(int battle, const GgpoTotals& g, double slowestMs);
// "net: native round <k> frame <f> checksum <c>"
std::string NativeChecksumLine(uint32_t key, uint32_t frame, uint32_t checksum);

// One component's memento inside a fighter's memento (OnlineBattle.hxx FighterComponentRange): the memento's start
// table holds n absolute addresses (0: the fighter lacks that component), components lie one after the other and the
// last runs to the memento's end. [begin, end) is in memento bytes; false when entry k is 0 or out of order.
bool ComponentSpan(const uint32_t* table, int n, int k, uint32_t base, uint32_t size, uint32_t& begin, uint32_t& end);

// One battle's director, update by update: frames, stalls, native rollbacks, the per-round transition lines (once per
// round each: this settles BATTLE_INPUT Q2, whether retail online really runs mode 2 and raises the rollback request)
// and when a native checksum is due.
class BattleTracker {
public:
	using Lines = std::vector<std::string>;
	static constexpr uint32_t kChecksumEvery = 10;

	// One System::Update: D just before and just after it, and the update's wall time.
	void Step(const DirectorSample& before, const DirectorSample& after, double ms, Lines& out);
	// After Step: a native checksum is due for after's (key, frame): every kChecksumEvery-th frame past 0, once per
	// visit (a frame reached again after a native rollback is due again; the verdict keeps the last value). In mode 2
	// only below D+0x60: a frame at or past it was simulated on predicted inputs.
	bool ChecksumDue(const DirectorSample& after) const;
	std::string Checksum(const DirectorSample& after, uint32_t checksum);
	// The battle ends: the current round's line.
	void Finish(Lines& out);
	const BattleCounters& Counters() const { return counters_; }

private:
	struct Round {
		uint32_t key = 0;
		int frames = 0, held = 0, rollbacks = 0, deepest = 0, jumpsBack = 0;
		std::vector<std::array<uint32_t, 3>> logged; // {field, from, to} transitions already logged this round
	};
	void StartRound(uint32_t key);
	void EndRound(Lines& out);
	void Watch(const char* name, int field, uint32_t from, uint32_t to, uint32_t frame, Lines& out);

	BattleCounters counters_;
	Round round_;
	bool started_ = false;
	DirectorSample last_{};
	bool checksummed_ = false;
	uint32_t checksumKey_ = 0, checksumFrame_ = 0;
};

} // namespace sfxt::online
