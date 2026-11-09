// One machine's side of the I8 line protocol for its GGPO online battles (BUILD_PLAN §2 I8, §3 SC2): it says
// `bslots` when a battle starts and `bend` when it is gone, routes the peers' lines to the battle plan (SlotMap) and the
// N-way desync check (DesyncSums) and the battle's end (BattleTeardown: `bdone`), forgets a member that left (or came back with a new generation), and keeps the round
// trips the bridge reports per member for the input delay (DelayChoice).
//
// The caller (the sidecar, or a test) moves the lines: it sends what Begin, End and FinalSums return, and Teardown's
// DoneLine at its stop, to every other member (EmberNet_SendLine(-1, ...)), feeds every received line to OnLine, and the member list to OnMembers each update.
// The clock is a wrapping millisecond counter (timeGetTime / GetTickCount). Header-only, no Windows or game includes.
#pragma once

#include "BattleTeardown.hxx"
#include "DelayChoice.hxx"
#include "DesyncSums.hxx"
#include "NetLines.hxx"
#include "SlotMap.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::net {

// A room member as EmberNet_Members reports it (I6), self included.
struct NetMember {
	int seat = -1;
	int gen = 0;
	bool up = false;
	int rttMs = -1; // the bridge's MEMBER rtt; 0xFFFF (or negative) unknown
};

constexpr int kUnknownRtt = 0xFFFF;

class BattleNet {
public:
	// One round-trip sample per member a second, as the legacy session sampled its ping (DelayChoice's median ring).
	static constexpr uint32_t kPingEveryMs = 1000;

	// The members now. A seat that is gone, or that came back with a new generation, is a new member: what it said
	// before no longer counts (its lines, its sums, its pings). Returns those seats.
	std::vector<int> OnMembers(uint32_t nowMs, const std::vector<NetMember>& members) {
		std::array<int, kMaxSeats> gens{};
		for (const NetMember& m : members)
			if (m.up && Valid(m.seat)) gens[m.seat] = m.gen > 0 ? m.gen : -1;
		std::vector<int> forgotten;
		for (int seat = 0; seat < kMaxSeats; ++seat) {
			if (!gens_[seat] || gens_[seat] == gens[seat]) continue;
			Forget(seat);
			forgotten.push_back(seat);
		}
		gens_ = gens;
		members_.clear();
		for (const NetMember& m : members)
			if (Valid(m.seat)) members_.push_back({m.seat, m.up});
		if (!pingedOnce_ || nowMs - pingedAt_ >= kPingEveryMs) {
			pingedOnce_ = true;
			pingedAt_ = nowMs;
			for (const NetMember& m : members) {
				if (!m.up || !Valid(m.seat) || m.seat == selfSeat_ || m.rttMs < 0 || m.rttMs >= kUnknownRtt) continue;
				std::vector<int>& ring = pings_[m.seat];
				ring.push_back(m.rttMs);
				if (ring.size() > kMedianPings) ring.erase(ring.begin());
			}
		}
		return forgotten;
	}

	// This machine's seat, for the pings (a member's own entry has no round trip). Begin sets it too.
	void SetSelf(int seat) { selfSeat_ = seat; }

	// Local detection of GGPO online battle `battle` (the I10 online-battle counter): this machine's human slots and the
	// director's. Returns the bslots line for every other member.
	std::string Begin(uint32_t nowMs, int selfSeat, uint32_t battle, uint32_t localMask, uint32_t humanSlots) {
		selfSeat_ = selfSeat;
		battle_ = battle;
		active_ = true;
		decidedSeen_ = false;
		key_.reset();
		teardown_.End();
		slotMap_.Begin(nowMs, selfSeat, localMask, humanSlots);
		return FormatLine(BattleSlotsLine{battle, localMask});
	}

	// A peer's line. True when it is one of I8's (the room's own lines share the channel and are left alone).
	bool OnLine(int seat, std::string_view text) {
		if (!Valid(seat)) return false;
		const NetLine line = ParseLine(text);
		if (const auto* slots = std::get_if<BattleSlotsLine>(&line)) {
			lastSlots_[seat] = *slots;
			slotMap_.OnLine(seat, *slots);
		} else if (const auto* end = std::get_if<BattleEndLine>(&line)) {
			// Its bend for the battle it said bslots for (bend carries the sender's own counter, the one in its bslots): its
			// System is gone, so it is gone from this battle's teardown too, not waited for until GGPO's disconnect. Read
			// before SlotMap's OnLine. A bend for another battle (an older one) changes nothing here.
			const bool thisBattle = lastSlots_[seat] && end->battle == lastSlots_[seat]->battle;
			slotMap_.OnLine(seat, *end);
			if (thisBattle) teardown_.OnPeerGone(seat);
		} else if (const auto* sum = std::get_if<SumLine>(&line)) {
			sums_.OnPeerSum(seat, *sum);
		} else if (const auto* done = std::get_if<BattleDoneLine>(&line)) {
			teardown_.OnPeerDone(seat, *done);
		} else {
			return false;
		}
		return true;
	}

	// Decides the plan when it can (SlotMap). On the poll that decides a ready plan, the sums and the teardown start on its
	// key (the teardown with the plan's other members: its machines and spectators).
	const BattlePlan& Poll(uint32_t nowMs) {
		const BattlePlan& plan = slotMap_.Poll(nowMs, members_);
		if (plan.state == PlanState::Ready && !key_) {
			const int host = plan.ggpoHostSeat;
			// The host's battle counter names the battle on every member (I8). This machine's own when it hosts; else the
			// host's newest bslots, the one the plan took (lines arrive in order, so nothing newer came since).
			const uint32_t hostBattle = host == selfSeat_ ? battle_ : lastSlots_[host] ? lastSlots_[host]->battle : 0;
			key_ = SumKey{host, hostBattle};
			sums_.Begin(*key_);
			std::vector<int> members = plan.spectators;
			for (const PlanMachine& m : plan.machines) members.push_back(m.seat);
			teardown_.Begin(*key_, selfSeat_, members);
		}
		return plan;
	}

	// True once, on the first call after the plan was decided (ready or invalid): the caller logs it then.
	bool TakeDecided() {
		if (decidedSeen_ || !slotMap_.Plan().Decided()) return false;
		decidedSeen_ = true;
		return true;
	}

	// The battle is over here: returns the bend line for every other member ("" when no battle was on).
	std::string End() {
		if (!active_) return {};
		active_ = false;
		key_.reset();
		slotMap_.End();
		sums_.End();
		teardown_.End();
		return FormatLine(BattleEndLine{battle_});
	}

	// The sums that became final at `frame`, as lines for every other member.
	std::vector<std::string> FinalSums(uint32_t frame) {
		std::vector<std::string> lines;
		for (const SumLine& line : sums_.Finalize(frame)) lines.push_back(FormatLine(line));
		return lines;
	}

	// The round trips to the plan's other fighting machines, oldest first, for DelayChoice (spectators are not waited on).
	std::vector<std::vector<int>> FighterPings() const {
		std::vector<std::vector<int>> pings;
		for (const PlanMachine& m : slotMap_.Plan().machines)
			if (m.seat != selfSeat_ && Valid(m.seat)) pings.push_back(pings_[m.seat]);
		return pings;
	}

	bool Active() const { return active_; }
	uint32_t Battle() const { return battle_; }
	const BattlePlan& Plan() const { return slotMap_.Plan(); }
	std::optional<SumKey> Key() const { return key_; }
	DesyncSums& Sums() { return sums_; }
	BattleTeardown& Teardown() { return teardown_; }
	const BattleTeardown& Teardown() const { return teardown_; }
	const DesyncSums& Sums() const { return sums_; }
	std::vector<int> Pings(int seat) const { return Valid(seat) ? pings_[seat] : std::vector<int>{}; }

private:
	static bool Valid(int seat) { return seat >= 0 && seat < kMaxSeats; }

	void Forget(int seat) {
		slotMap_.ForgetSender(seat);
		sums_.ForgetPeer(seat);
		teardown_.OnPeerGone(seat);
		lastSlots_[seat].reset();
		pings_[seat].clear();
	}

	SlotMap slotMap_;
	DesyncSums sums_;
	BattleTeardown teardown_;
	std::vector<PlanMember> members_;
	std::array<int, kMaxSeats> gens_{}; // 0: not a member
	std::array<std::optional<BattleSlotsLine>, kMaxSeats> lastSlots_{};
	std::array<std::vector<int>, kMaxSeats> pings_{};
	bool pingedOnce_ = false;
	uint32_t pingedAt_ = 0;
	int selfSeat_ = -1;
	uint32_t battle_ = 0;
	bool active_ = false;
	bool decidedSeen_ = false;
	std::optional<SumKey> key_;
};

} // namespace sfxt::net
