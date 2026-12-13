#include "battle/NativeReplay.hxx"

#include <algorithm>

#include "game/GameLog.hxx"

namespace sfxt::battle {

NativeReplay::~NativeReplay() {
	io_.Stop();
	game::GameLog("replay: native player closed after %u reads at archive frame %d", reads_, frame_);
}

void NativeReplay::BeginFrame(int frame, bool fight, const std::array<std::uint16_t, 4>& pads) {
	frame_ = frame;
	fight_ = fight;
	read_ = false;
	if (!seat_.driver->FollowingFile()) practice_ = pads;
}

bool NativeReplay::Record(int round, unsigned cursor) {
	// The native reader indexes from the start of a round, including after a load.
	// Bound the uncompressed worst case, not the average compression ratio.
	constexpr unsigned capacity = game::ReplayIo::kCapacity;
	if (cursor >= capacity || frame_ < 0 || static_cast<std::size_t>(frame_) >= seat_.frames.size()) return false;
	const auto left = seat_.frames.size() - static_cast<std::size_t>(frame_);
	length_ = cursor + static_cast<unsigned>((std::min<std::size_t>)(capacity - cursor, left));
	if (!io_.Begin(round, length_)) return false;
	origin_ = frame_ - static_cast<int>(cursor);
	for (unsigned i = 0; i < length_; ++i) {
		const int at = origin_ + static_cast<int>(i);
		if (at < 0) io_.Append({});
		else io_.Append(SlotPadsOf(seat_.frames[static_cast<std::size_t>(at)].inputs, slots_));
	}
	if (!io_.Play(round, length_)) return false;
	round_ = round;
	game::GameLog("replay: native round %d, %u samples, cursor %u at archive frame %d", round + 1, length_, cursor, frame_);
	return true;
}

void NativeReplay::BeforeRead(unsigned cursor) {
	const int round = io_.PlayingRound();
	playing_ = round >= 0;
	if (!playing_) {
		if (fight_) good_ = false;
		return;
	}
	// Normal playback, pauses and seeks that restored both clocks reuse the
	// existing track. A different mapping can arise on a slow-motion substep.
	if (round != round_ || cursor >= length_ || origin_ + static_cast<int>(cursor) != frame_)
		good_ = good_ && Record(round, cursor);
}

void NativeReplay::AfterRead(std::uint32_t* words) {
	if (good_ && playing_) {
		read_ = true;
		++reads_;
		// The game has already decoded every slot. Only a live takeover owns
		// the last write before the input director queues these words.
		if (seat_.driver->FollowingFile()) return;
		std::copy(practice_.begin(), practice_.end(), words);
		return;
	}
	// Never give the physical pads to an exhausted track or an intro.
	std::fill_n(words, game::kPadSlots, 0u);
}

} // namespace sfxt::battle
