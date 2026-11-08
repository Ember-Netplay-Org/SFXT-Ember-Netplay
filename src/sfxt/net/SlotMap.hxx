// The battle plan (BUILD_PLAN §2 I8): which room member plays which fighter slots in a GGPO online battle, in what
// GGPO player_num order, who hosts the GGPO session, and who watches.
//
// Each member sends `bslots <n> <mask>` when it detects the battle (its local human slots, D+0x4C & D+0x50 as the
// original round reset computed them; 0 = spectator) and `bend <n>` when its battle is over. The plan is ready when
// every up member other than self has a current bslots, or kReadyTimeoutMs after local detection; members missing
// then are left out. Fighting machines are the members with a nonzero mask; the masks must be disjoint, at most 2
// slots each (D3), and together exactly the director's human slots (D+0x4C). The machines in player_num order are
// sorted by their lowest slot, so every member derives the same order without negotiating it; the GGPO host is
// player 1. Spectators are the members with mask 0 (the host adds them before synchronising).
//
// The plan is pure: the caller feeds it the lines, the members and a millisecond clock (timeGetTime, which wraps; the
// timeout is wrap-safe), and logs LogLines() once the plan is decided. Header-only, no Windows or game includes.
#pragma once

#include "NetLines.hxx"
#include "PadPack.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::net {

// A room member as EmberNet_Members reports it (self included).
struct PlanMember {
	int seat = -1;
	bool up = false;
};

struct PlanMachine {
	int seat = -1;
	uint32_t mask = 0; // its fighter slots
	int playerNum = 0; // GGPO player_num, 1-based
};

enum class PlanState {
	Idle,    // no local battle (before Begin, after End)
	Pending, // waiting for the other members' bslots
	Ready,   // machines, host and spectators are valid
	Invalid, // decided, but the masks do not make a battle (a test failure)
};

struct BattlePlan {
	PlanState state = PlanState::Idle;
	std::vector<PlanMachine> machines; // player_num order
	int ggpoHostSeat = -1;
	std::vector<int> spectators; // seats, ascending; self included when this machine watches
	std::vector<int> missing;    // up members with no current bslots at the timeout, ascending
	std::string invalidReason;   // set when Invalid
	int localPlayerNum = 0;      // this machine's player_num, 0 when it spectates

	bool Decided() const { return state == PlanState::Ready || state == PlanState::Invalid; }
	bool LocalSpectates() const { return state == PlanState::Ready && localPlayerNum == 0; }

	// Machine masks in player_num order, the form PadPack's UnpackSlotPads takes.
	std::vector<uint32_t> MachineMasks() const {
		std::vector<uint32_t> masks;
		for (const PlanMachine& m : machines) masks.push_back(m.mask);
		return masks;
	}

	// The I10 lines for a decided plan: one per missing member, then the invalid reason if any.
	std::vector<std::string> LogLines() const {
		std::vector<std::string> lines;
		for (int seat : missing) lines.push_back("net: member " + std::to_string(seat) + " missing from battle plan");
		if (state == PlanState::Invalid) lines.push_back("net: battle plan invalid " + invalidReason);
		return lines;
	}
};

class SlotMap {
public:
	// I8: the plan does not wait longer than this for a member's bslots.
	static constexpr uint32_t kReadyTimeoutMs = 5000;

	// A peer's line, in its arrival order (EmberNet keeps send order per sender).
	void OnLine(int seat, const BattleSlotsLine& line) {
		if (!ValidSeat(seat)) return;
		Sender& s = senders_[seat];
		s.slots = line;
		// It arrived during a battle whose plan is already decided, so it belongs to that battle (a member that was
		// late, or left out): it must not count as current for the next one. The one case this misreads is a member
		// that left this battle early and already detected the next one: the next plan leaves it out at the timeout.
		if (plan_.Decided()) Raise(s.consumed, line.battle);
	}
	void OnLine(int seat, const BattleEndLine& line) {
		if (!ValidSeat(seat)) return;
		Raise(senders_[seat].lastEnd, line.battle);
	}

	// The member at this seat left: a new member given the same seat starts with no lines.
	void ForgetSender(int seat) {
		if (ValidSeat(seat)) senders_[seat] = {};
	}

	// Local detection of a GGPO online battle: this machine's seat, its local human slots and the director's human
	// slots (D+0x4C). Starts a new plan; the peers' lines received so far still count.
	void Begin(uint32_t nowMs, int selfSeat, uint32_t localMask, uint32_t humanSlots) {
		plan_ = {};
		plan_.state = PlanState::Pending;
		beganAt_ = nowMs;
		selfSeat_ = selfSeat;
		localMask_ = localMask;
		humanSlots_ = humanSlots;
	}

	// The local battle is over (this machine sends its bend). The next Begin plans afresh.
	void End() { plan_ = {}; }

	// Decides the plan when it can; once decided it stays as it is until End or the next Begin.
	const BattlePlan& Poll(uint32_t nowMs, const std::vector<PlanMember>& members) {
		if (plan_.state != PlanState::Pending) return plan_;
		std::vector<PlanMachine> participants{{selfSeat_, localMask_, 0}};
		std::vector<int> missing;
		for (const PlanMember& m : members) {
			if (!m.up || m.seat == selfSeat_ || !ValidSeat(m.seat)) continue;
			const Sender& s = senders_[m.seat];
			if (Current(s)) participants.push_back({m.seat, s.slots->mask, 0});
			else missing.push_back(m.seat);
		}
		if (!missing.empty() && nowMs - beganAt_ < kReadyTimeoutMs) return plan_;
		std::sort(missing.begin(), missing.end());
		plan_.missing = std::move(missing);
		Decide(participants);
		// The lines this plan used are spent: a peer slow to send its bend must not replay them into the next plan.
		for (const PlanMachine& p : participants)
			if (p.seat != selfSeat_) Raise(senders_[p.seat].consumed, senders_[p.seat].slots->battle);
		return plan_;
	}

	const BattlePlan& Plan() const { return plan_; }

private:
	// The newest of what one peer has said. Battle counters are the sender's own, so they only compare per sender.
	struct Sender {
		std::optional<BattleSlotsLine> slots;
		std::optional<uint32_t> lastEnd;  // its newest bend
		std::optional<uint32_t> consumed; // its newest bslots battle that a decided plan already took
	};

	static bool AtOrBefore(const std::optional<uint32_t>& mark, uint32_t battle) { return mark && battle <= *mark; }
	static void Raise(std::optional<uint32_t>& mark, uint32_t battle) { mark = mark ? (std::max)(*mark, battle) : battle; }

	static bool ValidSeat(int seat) { return seat >= 0 && seat < kMaxSeats; }

	// A bslots counts when it is newer than the sender's last bend and no earlier plan has used it.
	static bool Current(const Sender& s) {
		return s.slots && !AtOrBefore(s.lastEnd, s.slots->battle) && !AtOrBefore(s.consumed, s.slots->battle);
	}

	static std::string Hex(uint32_t value) {
		char text[16];
		std::snprintf(text, sizeof text, "0x%x", value);
		return text;
	}

	void Fail(std::string why) {
		plan_.state = PlanState::Invalid;
		plan_.invalidReason = std::move(why);
	}

	void Decide(std::vector<PlanMachine> participants) {
		std::sort(participants.begin(), participants.end(), [](const PlanMachine& a, const PlanMachine& b) { return a.seat < b.seat; });
		if (humanSlots_ & ~kAllSlotsMask) return Fail("humans " + Hex(humanSlots_) + " outside the 4 slots");
		uint32_t covered = 0;
		std::vector<PlanMachine> machines;
		for (const PlanMachine& p : participants) {
			if (p.mask == 0) {
				plan_.spectators.push_back(p.seat);
				continue;
			}
			const std::string who = "seat " + std::to_string(p.seat) + " mask " + Hex(p.mask);
			if (p.mask & ~kAllSlotsMask) return Fail(who + " outside the 4 slots");
			if (SlotCount(p.mask) > kMaxSlotsPerMachine) return Fail(who + " has more than 2 slots");
			if (covered & p.mask) {
				const auto other = std::find_if(machines.begin(), machines.end(), [&](const PlanMachine& m) { return (m.mask & p.mask) != 0; });
				return Fail("seats " + std::to_string(other->seat) + " and " + std::to_string(p.seat) + " share slots " +
				            Hex(other->mask & p.mask));
			}
			covered |= p.mask;
			machines.push_back(p);
		}
		if (machines.empty()) return Fail("no fighting machine");
		if (covered != humanSlots_) return Fail("slots " + Hex(covered) + " != humans " + Hex(humanSlots_));
		std::sort(machines.begin(), machines.end(), [](const PlanMachine& a, const PlanMachine& b) { return LowestSlot(a.mask) < LowestSlot(b.mask); });
		for (size_t i = 0; i < machines.size(); ++i) {
			machines[i].playerNum = static_cast<int>(i) + 1;
			if (machines[i].seat == selfSeat_) plan_.localPlayerNum = machines[i].playerNum;
		}
		plan_.ggpoHostSeat = machines.front().seat;
		plan_.machines = std::move(machines);
		plan_.state = PlanState::Ready;
	}

	std::array<Sender, kMaxSeats> senders_{};
	BattlePlan plan_;
	uint32_t beganAt_ = 0;
	int selfSeat_ = -1;
	uint32_t localMask_ = 0;
	uint32_t humanSlots_ = 0;
};

} // namespace sfxt::net
