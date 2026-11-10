// One machine's side of the I8 line protocol for its GGPO online battles (BUILD_PLAN §2 I8, §3 SC2): it says
// `bslots` when a battle starts and `bend` when it is gone, routes the peers' lines to the battle plan (SlotMap) and the
// N-way desync check (DesyncSums) and the battle's end (BattleTeardown: `bdone`), forgets a member that left (or came back with a new generation), and keeps the round
// trips the bridge reports per member for the input delay (DelayChoice).
//
// A battle that cannot run on GGPO (no seat, an invalid plan, a fighting member without rollback, no session) is
// cancelled (Cancel, `bcancel`): an online battle never falls back to the game's own netcode, so every member ends it and
// goes back to the lobby, whichever of them found it could not run (Cancelled).
//
// The round trips (DELAY, 2026-11-09). The bridge probes every member through the room's real path, its impairment
// included (rust/sfxt-bridge/src/probe.rs), and gives that round trip to xlive as the MEMBER rtt (I2), which OnMembers
// samples once a second. Once a member is measured, its bridge holds the last measure while no probe answers, so the
// QUIC hop sum (all an older bridge says) does not come back. GGPO's own ping cannot stand in: its peers are the
// bridge's loopback ports. A battle re-measures (Begin): the delay is taken over the samples since the battle began,
// from the first one of each fighter that has any, and the session waits up to kFreshRttWaitMs for them
// (FighterRttsFresh), so a link that changed in the lobby (an impairment set late, a route that moved) counts as it is
// now. A held measure is sampled like a fresh one, so the wait does not sit out a probe outage (accepted: the outage's
// round trip is unknown anyway, and the last one is the best guess).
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
#include <utility>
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
	// How long a battle's session waits for a round trip measured since the battle began, from each fighter that has
	// had one (a sample comes about once a second). The intro runs meanwhile; FIGHT holds for the rest, if any.
	static constexpr uint32_t kFreshRttWaitMs = 1500;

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
				std::vector<PingSample>& ring = pings_[m.seat];
				ring.push_back({nowMs, m.rttMs});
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
		begunMs_ = nowMs;
		active_ = true;
		decidedSeen_ = false;
		key_.reset();
		selfCancel_.reset();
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
		} else if (const auto* cancel = std::get_if<BattleCancelLine>(&line)) {
			cancels_[seat] = *cancel;
		} else if (const auto* end = std::get_if<BattleEndLine>(&line)) {
			// Its battle is over: a cancel it sent for it is done with too (the next battle's bslots comes after).
			if (cancels_[seat] && cancels_[seat]->battle == end->battle) cancels_[seat].reset();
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

	// True once, on the first call after the plan was decided (ready or invalid): the caller logs it then and opens the
	// session (or fails, invalid). A ready plan is taken only once the fighters' round trips are fresh
	// (FighterRttsFresh), so the delay is the battle's own link; an invalid one at once.
	bool TakeDecided(uint32_t nowMs) {
		const BattlePlan& plan = slotMap_.Plan();
		if (decidedSeen_ || !plan.Decided() || (plan.state == PlanState::Ready && !FighterRttsFresh(nowMs))) return false;
		decidedSeen_ = true;
		return true;
	}

	// Who cancelled the battle, and why (Cancelled).
	struct Cancellation {
		int seat = -1; // this machine's own seat when it cancelled it
		CancelReason why = CancelReason::PlanInvalid;
		bool operator==(const Cancellation& o) const { return seat == o.seat && why == o.why; }
	};

	// This machine cannot run its battle on GGPO: returns the bcancel line for every other member ("" when no battle is
	// on, or it is cancelled already, by this machine or a peer: the first reason stays).
	std::string Cancel(CancelReason why) {
		if (!active_ || Cancelled()) return {};
		selfCancel_ = why;
		return FormatLine(BattleCancelLine{battle_, why});
	}

	// The battle is cancelled: by this machine (Cancel), or by a member whose bcancel names the battle of its newest
	// bslots (the one the plan takes). Nothing while no battle is on.
	std::optional<Cancellation> Cancelled() const {
		if (!active_) return std::nullopt;
		if (selfCancel_) return Cancellation{selfSeat_, *selfCancel_};
		for (int seat = 0; seat < kMaxSeats; ++seat)
			if (seat != selfSeat_ && cancels_[seat] && lastSlots_[seat] && cancels_[seat]->battle == lastSlots_[seat]->battle)
				return Cancellation{seat, cancels_[seat]->why};
		return std::nullopt;
	}

	// The battle is over here: returns the bend line for every other member ("" when no battle was on).
	std::string End() {
		if (!active_) return {};
		active_ = false;
		selfCancel_.reset();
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

	// The round trips to the plan's other fighting machines, oldest first, for DelayChoice (spectators are not waited on):
	// each one's samples since the battle began (Begin), or, with none yet, all it has.
	std::vector<std::vector<int>> FighterPings() const {
		std::vector<std::vector<int>> pings;
		for (int seat : OtherFighters()) {
			std::vector<int> fresh = Fresh(seat);
			pings.push_back(fresh.empty() ? Pings(seat) : std::move(fresh));
		}
		return pings;
	}

	// Whether the delay can be chosen (the session opened): every other fighter that has had a round trip has one since
	// the battle began, or kFreshRttWaitMs have passed since it began.
	bool FighterRttsFresh(uint32_t nowMs) const { return nowMs - begunMs_ >= kFreshRttWaitMs || FighterRttsSinceBegin(); }

	// Every other fighter that has had a round trip has one since the battle began (the log says which the delay took).
	bool FighterRttsSinceBegin() const {
		for (int seat : OtherFighters())
			if (!pings_[seat].empty() && Fresh(seat).empty()) return false;
		return true;
	}

	// The newest round trip to the slowest other fighter (the HUD's PING and the `net: 15 s` line), if any is known.
	std::optional<int> WorstFighterRttMs() const {
		std::optional<int> worst;
		for (int seat : OtherFighters())
			if (!pings_[seat].empty() && (!worst || pings_[seat].back().ms > *worst)) worst = pings_[seat].back().ms;
		return worst;
	}

	bool Active() const { return active_; }
	uint32_t Battle() const { return battle_; }
	const BattlePlan& Plan() const { return slotMap_.Plan(); }
	std::optional<SumKey> Key() const { return key_; }
	DesyncSums& Sums() { return sums_; }
	BattleTeardown& Teardown() { return teardown_; }
	const BattleTeardown& Teardown() const { return teardown_; }
	const DesyncSums& Sums() const { return sums_; }
	// A member's round trips, oldest first (the newest kMedianPings).
	std::vector<int> Pings(int seat) const {
		std::vector<int> ms;
		if (Valid(seat))
			for (const PingSample& s : pings_[seat]) ms.push_back(s.ms);
		return ms;
	}

private:
	struct PingSample {
		uint32_t atMs;
		int ms;
	};

	static bool Valid(int seat) { return seat >= 0 && seat < kMaxSeats; }

	// The plan's fighting machines other than this one.
	std::vector<int> OtherFighters() const {
		std::vector<int> seats;
		for (const PlanMachine& m : slotMap_.Plan().machines)
			if (m.seat != selfSeat_ && Valid(m.seat)) seats.push_back(m.seat);
		return seats;
	}

	// A member's round trips taken since the battle began (the clock wraps: compared as a signed difference).
	std::vector<int> Fresh(int seat) const {
		std::vector<int> ms;
		for (const PingSample& s : pings_[seat])
			if (static_cast<int32_t>(s.atMs - begunMs_) >= 0) ms.push_back(s.ms);
		return ms;
	}

	void Forget(int seat) {
		slotMap_.ForgetSender(seat);
		sums_.ForgetPeer(seat);
		teardown_.OnPeerGone(seat);
		lastSlots_[seat].reset();
		cancels_[seat].reset();
		pings_[seat].clear();
	}

	SlotMap slotMap_;
	DesyncSums sums_;
	BattleTeardown teardown_;
	std::vector<PlanMember> members_;
	std::array<int, kMaxSeats> gens_{}; // 0: not a member
	std::array<std::optional<BattleSlotsLine>, kMaxSeats> lastSlots_{};
	std::array<std::optional<BattleCancelLine>, kMaxSeats> cancels_{}; // each member's newest bcancel, until its bend
	std::optional<CancelReason> selfCancel_;
	std::array<std::vector<PingSample>, kMaxSeats> pings_{};
	bool pingedOnce_ = false;
	uint32_t pingedAt_ = 0;
	int selfSeat_ = -1;
	uint32_t battle_ = 0;
	uint32_t begunMs_ = 0; // Begin's clock: the battle's round trips are the samples from here
	bool active_ = false;
	bool decidedSeen_ = false;
	std::optional<SumKey> key_;
};

// An online battle runs on GGPO or not at all (PIVOT_SF4_STYLE.md): there is no fallback to the game's own
// delay/lockstep netcode. A decided plan (TakeDecided) that cannot open a session cancels the battle; nothing for a
// ready one (its session may still fail to open: NoLayout, SessionFailed).
inline std::optional<CancelReason> PlanCancelReason(const BattlePlan& plan) {
	if (plan.state == PlanState::Ready) return std::nullopt;
	// Invalid: with a member left out at the timeout, a fighter without rollback (an older build) is the likely cause.
	return plan.missing.empty() ? CancelReason::PlanInvalid : CancelReason::MemberMissing;
}

// The player's words for a cancelled battle (the HUD and the room), after "Match cancelled: ".
inline const char* CancelNotice(CancelReason why) {
	switch (why) { // no default: a new reason needs its words (-Wswitch)
	case CancelReason::NoSeat: return "this game has no seat in the room";
	case CancelReason::PlanInvalid: return "the players' battle setup did not match";
	case CancelReason::MemberMissing: return "a player does not run online rollback";
	case CancelReason::NoLayout: return "this game has no place in the rollback session";
	case CancelReason::SessionFailed: return "the online rollback session did not open";
	}
	return "the online rollback session did not open";
}

} // namespace sfxt::net
