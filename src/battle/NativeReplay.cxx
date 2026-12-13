#include "battle/NativeReplay.hxx"

#include <algorithm>

#include "game/GameLog.hxx"

namespace sfxt::battle {

NativeReplay::~NativeReplay() {
	io_.Stop();
	game::GameLog("replay: native player closed after %u reads at archive frame %d", reads_, frame_);
}

void NativeReplay::BeginFrame(int frame, bool fight, std::optional<game::SlotPads> practice) {
	frame_ = frame;
	fight_ = fight;
	read_ = false;
	if (practice && !practice_) io_.Stop();
	practice_ = practice;
}

// The snapshot restored the director's counters, but not the shared IO mode.
bool NativeReplay::Restored(int round) {
	practice_.reset();
	return io_.PlayingRound() == round || io_.Resume(round);
}

bool NativeReplay::Record(int round, unsigned cursor) {
	// The native reader indexes from the start of a round, including after a load.
	// Bound the uncompressed worst case, not the average compression ratio.
	constexpr unsigned capacity = game::ReplayIo::kCapacity;
	if (cursor >= capacity || static_cast<std::size_t>(frame_) >= frames_.size()) return false;
	const auto left = frames_.size() - static_cast<std::size_t>(frame_);
	const unsigned length = cursor + static_cast<unsigned>((std::min<std::size_t>)(capacity - cursor, left));
	const int origin = frame_ - static_cast<int>(cursor);
	if (!io_.LoadAndPlay(round, length, [&](unsigned i) {
		const int at = origin + static_cast<int>(i);
		return at < 0 ? game::SlotPads{}.pad : SlotPadsOf(frames_[static_cast<std::size_t>(at)].inputs, slots_);
	})) return false;
	origin_ = origin;
	length_ = length;
	round_ = round;
	game::GameLog("replay: native round %d, %u samples, cursor %u at archive frame %d", round + 1, length_, cursor, frame_);
	return true;
}

std::optional<game::SlotPads> NativeReplay::Prepare(unsigned cursor) {
	read_ = true;
	if (practice_) return practice_;
	const int round = io_.PlayingRound();
	if (round < 0) {
		if (fight_) good_ = false;
		return game::SlotPads{};
	}
	if (round != round_ || cursor >= length_ || origin_ + static_cast<int>(cursor) != frame_) {
		if (!Record(round, cursor)) {
			good_ = false;
			return game::SlotPads{};
		}
	}
	++reads_;
	return std::nullopt; // the native decoder owns the queue
}

} // namespace sfxt::battle
