#include "VfxReclaim.hxx"

namespace sfxt::game {

VfxReclaim::Death* VfxReclaim::Find(VfxObject object) {
	for (std::size_t i = 0; i < count_; ++i)
		if (held_[i].object == object) return &held_[i];
	return nullptr;
}

bool VfxReclaim::KeepAlive(VfxObject object, bool alive) {
	Death* death = Find(object);
	if (alive) { // alive again (a restore rewrote its alive word), or never dead
		if (death) Erase(death);
		return true;
	}
	if (!death) {
		if (count_ == kMaxHeld) {
			++overflows_;
			return false;
		}
		held_[count_++] = {object, frame_};
		return true;
	}
	if (frame_ - death->frame < kHoldFrames) return true;
	Erase(death);
	return false;
}

void VfxReclaim::Restored(std::uint32_t frame) {
	for (std::size_t i = 0; i < count_;) {
		if (held_[i].frame >= frame) Erase(&held_[i]);
		else ++i;
	}
}

} // namespace sfxt::game
