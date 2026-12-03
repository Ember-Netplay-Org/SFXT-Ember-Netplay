#include "CheckpointLog.hxx"

#include "ConfirmedCheckpoint.hxx"

#include <algorithm>
#include <limits>

namespace sfxt::netplay {

void CheckpointLog::Reset()
{
	pending_.fill(Checkpoint{});
	outboxFirst_ = outboxCount_ = 0;
	published_ = dropped_ = 0;
}

bool CheckpointLog::Wants(int stateFrame) const
{
	return sf4e::statehash::IsCheckpointCadenceFrame(stateFrame);
}

void CheckpointLog::Saved(int stateFrame, std::uint64_t hash)
{
	Checkpoint* free = nullptr;
	for (Checkpoint& entry : pending_) {
		if (entry.frame == stateFrame) {
			entry.hash = hash;
			return;
		}
		if (entry.frame < 0 && !free) free = &entry;
	}
	if (!free) {
		++dropped_;
		return;
	}
	*free = {stateFrame, hash};
}

void CheckpointLog::Confirm(int lastConfirmedInput)
{
	// Oldest first, so the outbox stays in frame order.
	const auto order = [](const Checkpoint& c) { return c.frame < 0 ? std::numeric_limits<int>::max() : c.frame; };
	std::sort(pending_.begin(), pending_.end(), [&](const Checkpoint& a, const Checkpoint& b) { return order(a) < order(b); });
	for (Checkpoint& entry : pending_) {
		if (entry.frame < 0 || !sf4e::statehash::IsConfirmedCheckpoint(entry.frame, lastConfirmedInput)) continue;
		Publish(entry);
		entry = Checkpoint{};
	}
}

void CheckpointLog::Publish(const Checkpoint& checkpoint)
{
	if (outboxCount_ == kOutbox) {
		outboxFirst_ = (outboxFirst_ + 1) % kOutbox;
		--outboxCount_;
		++dropped_;
	}
	outbox_[(outboxFirst_ + outboxCount_) % kOutbox] = checkpoint;
	++outboxCount_;
	++published_;
}

std::optional<Checkpoint> CheckpointLog::Take()
{
	if (outboxCount_ == 0) return std::nullopt;
	const Checkpoint oldest = outbox_[outboxFirst_];
	outboxFirst_ = (outboxFirst_ + 1) % kOutbox;
	--outboxCount_;
	return oldest;
}

} // namespace sfxt::netplay
