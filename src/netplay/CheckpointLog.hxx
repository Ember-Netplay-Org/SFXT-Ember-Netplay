#pragma once

// The checkpoints two machines compare to find a desync
// (docs/design/EMBER_ROLLBACK_CORE.md section 4.9): every
// CheckpointInterval-th GGPO state frame is hashed in the peers' scope as it is
// saved, and published only once it is confirmed (ConfirmedCheckpoint.hxx:
// every input before the frame is final), so no rollback can save it again
// with other contents. Until then a rollback's new save of the frame replaces
// its hash. Published checkpoints leave in frame order.
//
// Fixed storage, no allocation per frame: between a checkpoint's save and its
// confirmation lie at most the prediction window and the input delay, a frame
// or two of checkpoints at the 30-frame cadence; the outbox holds what the
// verifier has not taken yet, and a full one drops its oldest (counted).

#include "CheckpointParts.hxx"

#include <array>
#include <cstdint>
#include <optional>

namespace sfxt::netplay {

// What two machines compare, and what a replay records and plays back against.
struct Checkpoint {
	int frame = -1; // GGPO state frame (the state before input `frame`)
	std::uint64_t hash = 0;
	bool operator==(const Checkpoint&) const = default;
};

// A checkpoint as the log publishes it: with its part sums (CheckpointParts.hxx), which only a desync report reads.
struct HashedCheckpoint {
	Checkpoint checkpoint;
	PartSums parts;
};

class CheckpointLog {
public:
	// Checkpoints saved but not yet confirmed. GGPO can be at most the
	// prediction window plus the largest delay (InputDelayWireCeiling) ahead of
	// its confirmed frame: under one cadence, so two always suffice.
	static constexpr int kPending = 2;
	// Published checkpoints not yet taken: 64 is half a minute of play.
	static constexpr int kOutbox = 64;

	void Reset();
	// Whether state frame `stateFrame` is a checkpoint (IsCheckpointCadenceFrame).
	bool Wants(int stateFrame) const;
	// A checkpoint frame's save was hashed; it replaces an earlier save's hash
	// and part sums of the same frame (the rollback that saved it again).
	void Saved(int stateFrame, const CheckpointHash& hash);
	// GGPO's last confirmed input: the checkpoints it makes final move to the
	// outbox, in frame order. Call it only between GGPO calls: inside one, a
	// rollback may still be about to save a confirmed frame again.
	void Confirm(int lastConfirmedInput);
	// The oldest published checkpoint not taken yet.
	std::optional<HashedCheckpoint> Take();

	std::uint64_t Published() const { return published_; }
	// Saves with no free pending entry, and published checkpoints the outbox
	// had no room for: never expected; each is a checkpoint nobody compares.
	std::uint64_t Dropped() const { return dropped_; }

private:
	std::array<HashedCheckpoint, kPending> pending_{}; // frame -1: empty
	std::array<HashedCheckpoint, kOutbox> outbox_{};
	int outboxFirst_ = 0, outboxCount_ = 0;
	std::uint64_t published_ = 0, dropped_ = 0;

	void Publish(const HashedCheckpoint& checkpoint);
};

} // namespace sfxt::netplay
