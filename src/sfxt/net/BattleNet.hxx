// One machine's side of the I8 line protocol for its GGPO online battles (BUILD_PLAN §2 I8, §3 SC2): it says
// `bslots` when a battle starts and `bend` when it is gone, routes the peers' lines to the battle plan (SlotMap) and the
// N-way desync check (DesyncSums) and the battle's end (BattleTeardown: `bdone`), forgets a member that left (or came back with a new generation), and keeps the round
// trips the bridge reports per member for the input delay (DelayChoice).
//
// The round trips (DELAY, 2026-11-09). The bridge probes every member through the room's real path, its impairment
// included (rust/sfxt-bridge/src/probe.rs), and reports each one's round trip twice: its stdout line `RTT <seat> <ms>`
// (I5, once a second, OnMeasuredRtt) and the MEMBER rtt it gives xlive (I2, OnMembers, sampled once a second). A
// member with a measured line takes only those; MEMBER is the rest's (the hub, whose stdout is not ours, and older
// bridges, whose MEMBER rtt is the QUIC hops). GGPO's own ping cannot stand in: its peers are the bridge's loopback
// ports. A battle re-measures (Begin): the delay is taken over the samples since the battle began, from the first
// one of each fighter that has any, and the session waits up to kFreshRttWaitMs for them (FighterRttsFresh), so a
// link that changed in the lobby (an impairment set late, a route that moved) counts as it is now.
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
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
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

// The bridge's I5 line `RTT <seat> <ms>`: {seat, ms}, or nullopt for any other line.
inline std::optional<std::pair<int, int>> ParseRttLine(std::string_view line) {
	constexpr std::string_view kPrefix = "RTT ";
	if (line.substr(0, kPrefix.size()) != kPrefix) return std::nullopt;
	line.remove_prefix(kPrefix.size());
	const auto number = [&line](int& out) {
		const char* end = line.data() + line.size();
		const auto [at, error] = std::from_chars(line.data(), end, out);
		if (error != std::errc{} || at == line.data()) return false;
		line.remove_prefix(static_cast<size_t>(at - line.data()));
		return true;
	};
	int seat = 0, ms = 0;
	if (!number(seat) || line.substr(0, 1) != " ") return std::nullopt;
	line.remove_prefix(1);
	if (!number(ms) || !line.empty() || seat < 0 || seat >= kMaxSeats || ms < 0 || ms >= kUnknownRtt) return std::nullopt;
	return std::pair<int, int>{seat, ms};
}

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
				if (!m.up || !Valid(m.seat) || m.seat == selfSeat_ || m.rttMs < 0 || m.rttMs >= kUnknownRtt || measured_[m.seat]) continue;
				Sample(nowMs, m.seat, m.rttMs);
			}
		}
		return forgotten;
	}

	// The bridge's `RTT <seat> <ms>` (ParseRttLine): that member's round trip through the real path. From then on this
	// member's round trips are these lines only. False when it is not taken (no such member up now, self, out of range).
	bool OnMeasuredRtt(uint32_t nowMs, int seat, int ms) {
		if (!Valid(seat) || seat == selfSeat_ || !gens_[seat] || ms < 0 || ms >= kUnknownRtt) return false;
		measured_[seat] = true;
		Sample(nowMs, seat, ms);
		return true;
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
			slotMap_.OnLine(seat, *end);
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

	void Sample(uint32_t nowMs, int seat, int ms) {
		std::vector<PingSample>& ring = pings_[seat];
		ring.push_back({nowMs, ms});
		if (ring.size() > kMedianPings) ring.erase(ring.begin());
	}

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
		pings_[seat].clear();
		measured_[seat] = false;
	}

	SlotMap slotMap_;
	DesyncSums sums_;
	BattleTeardown teardown_;
	std::vector<PlanMember> members_;
	std::array<int, kMaxSeats> gens_{}; // 0: not a member
	std::array<std::optional<BattleSlotsLine>, kMaxSeats> lastSlots_{};
	std::array<std::vector<PingSample>, kMaxSeats> pings_{};
	std::array<bool, kMaxSeats> measured_{}; // the bridge's RTT lines measure this member (MEMBER samples are skipped)
	bool pingedOnce_ = false;
	uint32_t pingedAt_ = 0;
	int selfSeat_ = -1;
	uint32_t battle_ = 0;
	uint32_t begunMs_ = 0; // Begin's clock: the battle's round trips are the samples from here
	bool active_ = false;
	bool decidedSeen_ = false;
	std::optional<SumKey> key_;
};

} // namespace sfxt::net
