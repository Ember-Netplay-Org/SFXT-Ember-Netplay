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

#if defined(_WIN32) && defined(_M_IX86)
namespace {
// What the shims share, set once by BindVfxReclaimHooks: a vftable slot has no other way to reach its owner.
struct Bound {
	VfxReclaim* policy;
	ContainerReclaim reclaim;
	VfxAliveGetter alive;
};
Bound g_bound;
bool g_reclaiming; // inside ReclaimShim (the game thread only)
} // namespace

void BindVfxReclaimHooks(VfxReclaim& policy, ContainerReclaim reclaim, VfxAliveGetter alive) {
	g_bound = {&policy, reclaim, alive};
}

int __fastcall ReclaimShim(void* container, void*) {
	g_reclaiming = true;
	const int result = g_bound.reclaim(container);
	g_reclaiming = false;
	return result;
}

int __fastcall AliveShim(void* actor, void*) {
	const int alive = g_bound.alive(actor);
	if (!g_reclaiming) return alive;
	return g_bound.policy->KeepAlive(reinterpret_cast<VfxObject>(actor), alive != 0) ? 1 : 0;
}
#endif

} // namespace sfxt::game
