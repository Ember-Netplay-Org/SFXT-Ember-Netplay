#include "CheckpointLog.hxx"

#include "ConfirmedCheckpoint.hxx"

#include <algorithm>
#include <limits>

namespace sfxt::netplay {

void CheckpointLog::Reset()
{
	pending_.fill(HashedCheckpoint{});
	outboxFirst_ = outboxCount_ = 0;
	published_ = dropped_ = 0;
}

bool CheckpointLog::Wants(int stateFrame) const
{
	return sf4e::statehash::IsCheckpointCadenceFrame(stateFrame);
}

void CheckpointLog::Saved(int stateFrame, const CheckpointHash& hash)
{
	HashedCheckpoint* free = nullptr;
	for (HashedCheckpoint& entry : pending_) {
		if (entry.checkpoint.frame == stateFrame) {
			entry = {{stateFrame, hash.value}, hash.parts};
			return;
		}
		if (entry.checkpoint.frame < 0 && !free) free = &entry;
	}
	if (!free) {
		++dropped_;
		return;
	}
	*free = {{stateFrame, hash.value}, hash.parts};
}

void CheckpointLog::Confirm(int lastConfirmedInput)
{
	// Oldest first, so the outbox stays in frame order.
	const auto order = [](const HashedCheckpoint& c) {
		return c.checkpoint.frame < 0 ? std::numeric_limits<int>::max() : c.checkpoint.frame;
	};
	std::sort(pending_.begin(), pending_.end(), [&](const HashedCheckpoint& a, const HashedCheckpoint& b) { return order(a) < order(b); });
	for (HashedCheckpoint& entry : pending_) {
		if (entry.checkpoint.frame < 0 || !sf4e::statehash::IsConfirmedCheckpoint(entry.checkpoint.frame, lastConfirmedInput)) continue;
		Publish(entry);
		entry = HashedCheckpoint{};
	}
}

void CheckpointLog::Publish(const HashedCheckpoint& checkpoint)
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

std::optional<HashedCheckpoint> CheckpointLog::Take()
{
	if (outboxCount_ == 0) return std::nullopt;
	const HashedCheckpoint oldest = outbox_[outboxFirst_];
	outboxFirst_ = (outboxFirst_ + 1) % kOutbox;
	--outboxCount_;
	return oldest;
}

} // namespace sfxt::netplay
