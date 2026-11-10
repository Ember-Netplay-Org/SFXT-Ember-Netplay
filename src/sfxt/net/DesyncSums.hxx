// The live desync check across N members (BUILD_PLAN §2 I8, TEST_PLAN §3.5), the N-way form of the sidecar's 1v1
// exchange: every saved checkpoint's gameplay checksum is kept as last saved (a resimulation saves it again) until no
// rollback can reach it, kFinalLag frames on (GGPO predicts at most 8). Then it is final: sent to every other member
// as `sum <key> <frame> <checksum>` and compared with each peer's sum for that frame, whichever comes first. The key
// (the GGPO host's seat and its battle counter) names the battle the same way on every member.
//
// - The first mismatch of a key is reported once (both sides then dump their state); later ones only count.
// - Sums for a battle this member has already left are ignored; sums for one it has not reached yet are kept until
//   it Begins that key (a peer that runs ahead does not lose its sums).
// - Nothing waits for all members: each peer is compared on its own, so a member that leaves blocks nobody, and
//   ForgetPeer drops what it left behind.
// Header-only, no Windows or game includes.
#pragma once

#include "NetLines.hxx"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace sfxt::net {

// A checkpoint's sum is final this many frames after it (the sidecar's kFinalLag; GGPO's prediction window is 8).
constexpr uint32_t kFinalLag = 12;

struct SumMismatch {
	SumKey key;
	uint32_t frame = 0;
	uint32_t mine = 0;
	uint32_t theirs = 0;
	int seat = -1; // the peer whose sum differs
};

class DesyncSums {
public:
	// Bounds, so a peer that floods or runs far ahead cannot grow memory: peer sums waiting for ours (today's 256), and
	// our own finals kept for peers whose sums come late (a 99 s battle at one sum per 10 frames is about 600).
	static constexpr size_t kMaxWaitingPeerSums = 256;
	static constexpr size_t kMaxKeptFinals = 1024;

	// A new battle. Sums for older keys are dropped and ignored from now on; sums already received for this key stay.
	void Begin(const SumKey& key) {
		if (!ValidSeat(key.hostSeat)) return;
		key_ = key;
		active_ = true;
		Raise(begun_[key.hostSeat], key.battle);
		mine_.clear();
		keptFinals_ = 0;
		reported_ = false;
		finals_ = 0;
		desyncFrame_.reset();
		for (auto it = waiting_.begin(); it != waiting_.end();) it = Old(it->first.key) ? waiting_.erase(it) : std::next(it);
	}

	// The battle is over: its sums no longer matter.
	void End() {
		active_ = false;
		mine_.clear();
		keptFinals_ = 0;
	}

	// A checkpoint saved at this frame (again, after a rollback): kept until it is final. One already final is not
	// touched (no rollback reaches it).
	void Record(uint32_t frame, uint32_t checksum) {
		if (!active_) return;
		Mine& m = mine_[frame];
		if (!m.final) m.sum = checksum;
	}

	// Makes final every checkpoint kFinalLag or more frames before `now` and returns their lines to send to every other
	// member. A mismatch with a peer sum that came first is reported by the next TakeMismatch.
	std::vector<SumLine> Finalize(uint32_t now) {
		std::vector<SumLine> lines;
		if (!active_ || now < kFinalLag) return lines;
		for (auto& [frame, m] : mine_) {
			if (frame > now - kFinalLag) break;
			if (m.final) continue;
			m.final = true;
			++finals_;
			++keptFinals_;
			lines.push_back({key_, frame, m.sum});
			for (auto it = waiting_.lower_bound({key_, frame, -1}); it != waiting_.end() && it->first.key == key_ && it->first.frame == frame;) {
				Compare(frame, m.sum, it->first.seat, it->second);
				it = waiting_.erase(it);
			}
		}
		// Keep the newest finals only; a peer sum older than these is too late to matter.
		while (keptFinals_ > kMaxKeptFinals) EraseOldestFinal();
		return lines;
	}

	// A peer's `sum` line.
	void OnPeerSum(int seat, const SumLine& line) {
		if (!ValidSeat(seat) || !ValidSeat(line.key.hostSeat)) return;
		if (active_ && line.key == key_) {
			if (auto it = mine_.find(line.frame); it != mine_.end() && it->second.final) {
				Compare(line.frame, it->second.sum, seat, line.checksum);
				return;
			}
		} else if (Old(line.key)) {
			return; // a battle this member has left
		}
		// Ours is not final yet, or this member has not reached that battle.
		if (waiting_.size() < kMaxWaitingPeerSums) waiting_[{line.key, line.frame, seat}] = line.checksum;
	}

	// The member at this seat left: what it sent no longer waits for comparison.
	void ForgetPeer(int seat) {
		for (auto it = waiting_.begin(); it != waiting_.end();) it = it->first.seat == seat ? waiting_.erase(it) : std::next(it);
	}

	// The current key's first mismatch, once.
	std::optional<SumMismatch> TakeMismatch() {
		std::optional<SumMismatch> m = std::move(pending_);
		pending_.reset();
		return m;
	}

	// For the battle summary (I10 "finals" and "desync").
	int Finals() const { return finals_; }
	std::optional<uint32_t> DesyncFrame() const { return desyncFrame_; }
	size_t WaitingPeerSums() const { return waiting_.size(); }

private:
	struct Mine {
		uint32_t sum = 0;
		bool final = false;
	};
	struct PeerFrame {
		SumKey key;
		uint32_t frame = 0;
		int seat = -1;
		bool operator<(const PeerFrame& o) const { return std::tie(key, frame, seat) < std::tie(o.key, o.frame, o.seat); }
	};

	static bool ValidSeat(int seat) { return seat >= 0 && seat < kMaxSeats; }
	static void Raise(std::optional<uint32_t>& mark, uint32_t battle) { mark = mark ? (std::max)(*mark, battle) : battle; }

	// A key at or before the newest battle this member has begun for that host is one it has left (or is in).
	bool Old(const SumKey& key) const {
		const auto& begun = begun_[key.hostSeat];
		return begun && key.battle <= *begun && !(active_ && key == key_);
	}

	void Compare(uint32_t frame, uint32_t mine, int seat, uint32_t theirs) {
		if (mine == theirs) return;
		if (!desyncFrame_ || frame < *desyncFrame_) desyncFrame_ = frame;
		if (reported_) return;
		reported_ = true;
		pending_ = SumMismatch{key_, frame, mine, theirs, seat};
	}

	// Finals are the oldest frames (a checkpoint becomes final in frame order), so the oldest final is the first one.
	void EraseOldestFinal() {
		for (auto it = mine_.begin(); it != mine_.end(); ++it)
			if (it->second.final) {
				mine_.erase(it);
				--keptFinals_;
				return;
			}
	}

	SumKey key_;
	bool active_ = false;
	std::array<std::optional<uint32_t>, kMaxSeats> begun_{}; // per GGPO host seat: the newest battle begun
	std::map<uint32_t, Mine> mine_;                            // frame → our checkpoint, current key only
	size_t keptFinals_ = 0;                                    // the final entries in mine_
	std::map<PeerFrame, uint32_t> waiting_;                    // peer sums with no final of ours to compare yet
	bool reported_ = false;
	std::optional<SumMismatch> pending_;
	int finals_ = 0;
	std::optional<uint32_t> desyncFrame_;
};

} // namespace sfxt::net
