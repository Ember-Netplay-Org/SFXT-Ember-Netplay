// The end of one GGPO online battle on one machine (BUILD_PLAN §2 I8 `bdone`, §3 SC2 teardown).
//
// The members do not leave a battle together: the outro after the result runs at each machine's own pace, and the
// first one whose System ends used to close its GGPO session while another was still stepping the outro on it. That
// one then held its frames (GGPO had no input from the closed peer) until GGPO's disconnect timeout, logged the
// peer as lost and reached the lobby seconds after it.
//
// So the session stops with the battle's result, on every member at the same frame:
//   - The result is decided at the first final frame D whose saved state counts the match as played (the time
//     state's matches played, as the sidecar's "match counted"). Final: no rollback reaches it, kFinalLag frames on
//     (GGPO predicts at most 8), as the desync sums. Each member records that count for every frame it saves (and a
//     spectator for every frame it plays) and looks at frame D when its session is at frame E = D + kFinalLag.
//   - There every member stops simulating under GGPO (Step returns the stop): it has simulated frames 0..E-1 under GGPO, its
//     sums up to D are final (the same set on every member), and the rest is the outro, where no input counts: it
//     runs locally. It says `bdone <key> <E>` to every other member.
//   - Past E the session stays open and keeps adding zero input and advancing GGPO frames without simulating anything
//     (a fighter; a spectator adds no input and only idles): a member still before E needs this machine's inputs up
//     to E-1 to arrive, and an older peer, which has no teardown, keeps stepping its outro on GGPO and needs input to
//     go on (else it holds at GGPO's prediction limit a few frames past E). Zero input is what an older build adds
//     outside a running round; no input counts there. A frame GGPO refuses then is skipped, not held. The session
//     closes once every other member of the plan has said bdone or is gone (PollClose: AllDone), or kGraceMs after the
//     stop (Grace: a member that never says it, an older build or one lost after the result). A GGPO disconnect after
//     the stop is not a member lost: the result is in.
// A battle whose match is never counted (left, or no team counters) never stops here: its session lives until its
// System is gone, as before. Header-only, no Windows or game includes.
#pragma once

#include "DesyncSums.hxx"
#include "NetLines.hxx"
#include "SessionLayout.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::net {

class BattleTeardown {
public:
	// After the stop, how long the session waits for the other members' bdone (GGPO's own disconnect timeout).
	static constexpr uint32_t kGraceMs = static_cast<uint32_t>(kDisconnectTimeoutMs);
	// Frames whose count is kept: past the final lag and GGPO's prediction window.
	static constexpr size_t kRing = 128;

	enum class Phase {
		Off,      // no battle, or no plan yet
		Stepping, // the session steps; the result is not decided in a final frame yet
		Finished, // stopped at the result: zero input, no simulation, until the others are done
		Closed,   // the session may close (PollClose said so once)
	};
	enum class CloseWhy { AllDone, Grace };
	struct Stop {
		uint32_t decided = 0; // D: the first final frame that counts the match
		uint32_t frame = 0;   // E: the frame this machine stopped at (D + kFinalLag)
	};
	struct Member {
		int seat = -1;
		bool done = false;      // said bdone for this battle
		bool gone = false;      // left the room, or GGPO lost it after the stop
		uint32_t doneFrame = 0; // the frame it said
	};

	// A ready plan's battle (the sum key) and its other members: fighting machines and spectators, self excluded.
	void Begin(const SumKey& key, int selfSeat, const std::vector<int>& members) {
		*this = BattleTeardown{};
		phase_ = Phase::Stepping;
		key_ = key;
		for (int seat : members)
			if (seat != selfSeat && Valid(seat) && !Find(seat)) members_.push_back({seat});
	}

	void End() { *this = BattleTeardown{}; }

	// The matches played in the state saved (or, on a spectator, played) for this frame. A frame saved again after a
	// rollback overwrites its count; a final one is not touched. The first count recorded is the battle's start.
	void Record(uint32_t frame, uint32_t matchesPlayed) {
		if (phase_ != Phase::Stepping || frame < next_) return;
		if (!base_) base_ = matchesPlayed;
		ring_[frame % kRing] = {frame, matchesPlayed, true};
	}

	// Each GGPO step, before its input, with the frame the session is at (frames stepped so far) and the clock
	// (GetTickCount, for the grace). Returns the stop once, on the step where the result is final: this machine
	// simulates no more.
	std::optional<Stop> Step(uint32_t now, uint32_t nowMs) {
		if (phase_ != Phase::Stepping) return std::nullopt;
		for (; next_ + kFinalLag <= now; ++next_) {
			const Slot& s = ring_[next_ % kRing];
			if (!s.set || s.frame != next_ || !base_ || s.matchesPlayed <= *base_) continue;
			stop_ = Stop{next_, now};
			stoppedAtMs_ = nowMs;
			phase_ = Phase::Finished;
			return stop_;
		}
		return std::nullopt;
	}

	// The line this machine says at its stop.
	BattleDoneLine DoneLine() const { return {key_, stop_ ? stop_->frame : 0}; }

	// A member's bdone. Another battle's (an older key) is ignored.
	void OnPeerDone(int seat, const BattleDoneLine& line) {
		if (phase_ == Phase::Off || line.key != key_) return;
		if (Member* m = Find(seat)) {
			m->done = true;
			m->doneFrame = line.frame;
		}
	}

	// A member that left the room (or, after the stop, one GGPO lost): nothing more is waited for from it.
	void OnPeerGone(int seat) {
		if (Member* m = Find(seat)) m->gone = true;
	}

	// Once Finished: the session may close now (once). AllDone when every other member said bdone or is gone, Grace
	// when kGraceMs passed since the stop without that.
	std::optional<CloseWhy> PollClose(uint32_t nowMs) {
		if (phase_ != Phase::Finished) return std::nullopt;
		if (Waiting().empty()) {
			phase_ = Phase::Closed;
			return CloseWhy::AllDone;
		}
		if (nowMs - stoppedAtMs_ < kGraceMs) return std::nullopt;
		phase_ = Phase::Closed;
		return CloseWhy::Grace;
	}

	Phase State() const { return phase_; }
	// Stopped at the result: the battle is simulated no more (the session on zero input, or closed since).
	bool Finished() const { return phase_ == Phase::Finished || phase_ == Phase::Closed; }
	std::optional<Stop> StopAt() const { return stop_; }
	const SumKey& Key() const { return key_; }
	const std::vector<Member>& Members() const { return members_; }
	// The other members for a log line, in plan order: seat@frame (said bdone at that frame), seat gone, or seat
	// waiting; "none" when there are none.
	std::string MembersText() const {
		std::string text;
		for (const Member& m : members_) {
			if (!text.empty()) text += ", ";
			text += std::to_string(m.seat) + (m.done ? "@" + std::to_string(m.doneFrame) : m.gone ? " gone" : " waiting");
		}
		return text.empty() ? "none" : text;
	}
	// The other members not done and not gone, seats in plan order.
	std::vector<int> Waiting() const {
		std::vector<int> seats;
		for (const Member& m : members_)
			if (!m.done && !m.gone) seats.push_back(m.seat);
		return seats;
	}

private:
	struct Slot {
		uint32_t frame = 0;
		uint32_t matchesPlayed = 0;
		bool set = false;
	};

	static bool Valid(int seat) { return seat >= 0 && seat < kMaxSeats; }
	Member* Find(int seat) {
		for (Member& m : members_)
			if (m.seat == seat) return &m;
		return nullptr;
	}

	Phase phase_ = Phase::Off;
	SumKey key_;
	std::vector<Member> members_;
	std::array<Slot, kRing> ring_{};
	std::optional<uint32_t> base_;
	uint32_t next_ = 0; // the next frame to look at once it is final
	std::optional<Stop> stop_;
	uint32_t stoppedAtMs_ = 0;
};

} // namespace sfxt::net
