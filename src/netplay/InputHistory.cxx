#include "InputHistory.hxx"

#include <algorithm>

namespace sfxt::netplay {

void InputHistory::Played(int frame, const FrameRecord& record)
{
	if (frame < final_ || frame > played_ || frame < played_ - kFrames) {
		++refused_;
		return;
	}
	ring_[static_cast<std::size_t>(frame % kFrames)] = record;
	if (frame == played_) ++played_;
}

void InputHistory::Confirm(int frames)
{
	final_ = (std::max)(final_, (std::min)(frames, played_));
}

void InputHistory::RestoreReplay(std::span<const FrameRecord> before)
{
	const int frame = static_cast<int>(before.size());
	for (int i = (std::max)(0, frame - kFrames); i < frame; ++i)
		ring_[static_cast<std::size_t>(i % kFrames)] = before[static_cast<std::size_t>(i)];
	played_ = final_ = frame;
}

const FrameRecord* InputHistory::At(int frame) const
{
	if (frame < 0 || frame >= final_ || frame < played_ - kFrames) return nullptr;
	return &ring_[static_cast<std::size_t>(frame % kFrames)];
}

} // namespace sfxt::netplay
