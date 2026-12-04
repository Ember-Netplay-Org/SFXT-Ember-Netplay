#include "game/battle/VfxEffectLinks.hxx"

#include <intrin.h>

#include <cstring>

#include "game/battle/ActorComponents.hxx"
#include "game/battle/VfxContainer.hxx"

namespace sfxt::game {
namespace {

template <class T> T Get(std::uintptr_t base, std::size_t offset) {
	T value;
	std::memcpy(&value, reinterpret_cast<const void*>(base + offset), sizeof value);
	return value;
}

template <class T> void Put(std::uintptr_t base, std::size_t offset, T value) {
	std::memcpy(reinterpret_cast<void*>(base + offset), &value, sizeof value);
}

// MSVC 2010's shared_ptr control block (_Ref_count_base: vftable, uses +4, weaks +8), released as the game's code does
// (S 0x86FA10): the uses down, at zero slot 1 (the deleter: a no-op for these) and the weak count down, at zero slot 0
// with 1 (delete).
void ReleaseControl(std::uint32_t control) {
	auto* counts = reinterpret_cast<volatile long*>(static_cast<std::uintptr_t>(control));
	if (_InterlockedDecrement(counts + 1) != 0) return;
	void** vftable = *reinterpret_cast<void***>(static_cast<std::uintptr_t>(control));
	using Destroy = void(__thiscall*)(void*);
	using Delete = void(__thiscall*)(void*, int);
	reinterpret_cast<Destroy>(vftable[1])(reinterpret_cast<void*>(static_cast<std::uintptr_t>(control)));
	if (_InterlockedDecrement(counts + 2) != 0) return;
	reinterpret_cast<Delete>(vftable[0])(reinterpret_cast<void*>(static_cast<std::uintptr_t>(control)), 1);
}

} // namespace

VfxEffectLinks::VfxEffectLinks() : ring_(kRollbackWindowFrames) {
	for (Frame& f : ring_) f.entries.resize(kMaxLinks);
}

void VfxEffectLinks::Clear() {
	for (Frame& f : ring_) f.saved = false;
}

VfxEffectLink VfxEffectLinks::Read(std::uintptr_t visual) {
	return {Get<std::int32_t>(visual, particle_visual::kResource), Get<std::uint32_t>(visual, particle_visual::kEcb),
	        Get<std::uint32_t>(visual, particle_visual::kControl)};
}

void VfxEffectLinks::Save(std::uint32_t frame, const BattleSystem& s) {
	Frame& f = ring_[frame % ring_.size()];
	f.frame = frame;
	f.count = 0;
	f.saved = true;
	visualVtable_ = s.Resolved(s.Addresses().objects.vfxParticleVisual);
	if (!visualVtable_) return;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		const VfxContainerView view(object);
		if (!view.StackPlausible()) return;
		for (std::size_t i = 0; i < view.Capacity() && f.count < kMaxLinks; ++i) {
			const std::uint32_t actor = view.Owner(i).object;
			if (!actor) continue;
			const std::uintptr_t visual = actor_components::FirstOfClass(actor, visualVtable_);
			if (visual) f.entries[f.count++] = {static_cast<std::uint32_t>(visual), Read(visual)};
		}
	});
}

VfxEffectLinksRestore VfxEffectLinks::Restore(std::uint32_t frame) {
	VfxEffectLinksRestore result;
	const Frame& f = ring_[frame % ring_.size()];
	if (!f.saved || f.frame != frame) return result;
	for (std::size_t i = 0; i < f.count; ++i) {
		const Entry& saved = f.entries[i];
		if (Get<std::uintptr_t>(saved.visual, 0) != visualVtable_) {
			++result.gone;
			continue;
		}
		const VfxEffectLink now = Read(saved.visual);
		if (now.SameEffect(saved.link)) continue;
		if (now.control) {
			ReleaseControl(now.control);
			++result.released;
		}
		Put(saved.visual, particle_visual::kResource, saved.link.resource);
		Put(saved.visual, particle_visual::kEcb, saved.link.ecb);
		Put(saved.visual, particle_visual::kControl, std::uint32_t{0});
		++result.written;
	}
	return result;
}

} // namespace sfxt::game
