#include "VfxReclaim.hxx"

namespace sfxt::game {

VfxReclaim::Death* VfxReclaim::Find(VfxIncarnation object) {
	for (std::size_t i = 0; i < count_; ++i)
		if (held_[i].object == object) return &held_[i];
	return nullptr;
}

bool VfxReclaim::KeepAlive(VfxContainer container, VfxIncarnation object, bool alive) {
	Death* death = Find(object);
	if (alive) { // alive again (a restore rewrote its alive word), or never dead
		if (death) Erase(death);
		return true;
	}
	if (!death) {
		if (count_ == kMaxHeld) {
			++overflows_;
			return Reclaimed(container, object);
		}
		held_[count_++] = {object, frame_};
		return true;
	}
	if (frame_ - death->frame < kHoldFrames) return true;
	Erase(death);
	return Reclaimed(container, object);
}

// Remembered while a restore can reach the update (older ones drop out first; a replay's reclaim of an incarnation
// replaces the first play's record of it); always false: the game reclaims it.
bool VfxReclaim::Reclaimed(VfxContainer container, VfxIncarnation object) {
	++reclaimsTotal_;
	std::size_t kept = 0;
	for (std::size_t i = 0; i < reclaimCount_; ++i) {
		if (frame_ - reclaims_[i].frame < kHoldFrames && !(reclaims_[i].object == object)) reclaims_[kept++] = reclaims_[i];
	}
	reclaimCount_ = kept;
	if (reclaimCount_ < kMaxReclaims) reclaims_[reclaimCount_++] = {container, object, frame_, false};
	return false;
}

void VfxReclaim::Restored(std::uint32_t frame) {
	for (std::size_t i = 0; i < count_;) {
		if (held_[i].frame >= frame) Erase(&held_[i]);
		else ++i;
	}
	for (std::size_t i = 0; i < reclaimCount_; ++i) {
		if (reclaims_[i].frame >= frame) reclaims_[i].owed = true;
	}
}

void VfxReclaim::CountOwedKill(OwedKill outcome) {
	switch (outcome) {
	case OwedKill::Killed: ++owedKills_.killed; return;
	case OwedKill::KilledSlotFree: ++owedKills_.killedSlotFree; return;
	case OwedKill::KilledNotGiven: ++owedKills_.killedNotGiven; return;
	case OwedKill::Relisted: ++owedKills_.relisted; return;
	case OwedKill::Replaced: ++owedKills_.replaced; return;
	}
}

} // namespace sfxt::game
