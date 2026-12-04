#include "game/battle/VfxEffectLinks.hxx"

#include <intrin.h>

#include <cstring>

#include "game/battle/ActorComponents.hxx"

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
	for (Frame& f : ring_) {
		f.entries.resize(kMaxLinks);
		f.visuals.resize(kMaxObjects);
	}
	owners_.reserve(kMaxObjects / vfx_container::kMaxCapacity);
}

void VfxEffectLinks::Clear() {
	for (Frame& f : ring_) f.saved = false;
	owners_.clear();
}

VfxEffectLinks::ContainerOwners& VfxEffectLinks::OwnersOf(std::uintptr_t container) {
	for (ContainerOwners& c : owners_)
		if (c.container == container) return c;
	ContainerOwners& c = owners_.emplace_back();
	c.container = container;
	return c;
}

// The object's particle or trace visual (the factory, S 0xB13990, gives a pooled object its components once: the
// ParticleVisualComponent S 0x8701C0 or the TraceVisualComponent S 0x86F1A0, beside the SettingComponent S 0x874DB0 that
// its +0x60 names), searched for the first time the object is met in the slot and kept for the battle.
const VfxEffectLinks::LinkOwner& VfxEffectLinks::LinkOwnerOf(SlotOwner& slot, std::uint32_t actor) {
	if (slot.actor == actor) return slot.owner;
	slot = SlotOwner{actor, {}};
	for (std::size_t kind = 0; kind < kKinds && !slot.owner.component; ++kind)
		if (vtables_[kind])
			if (const std::uintptr_t visual = actor_components::FirstOfClass(actor, vtables_[kind]))
				slot.owner = {static_cast<std::uint32_t>(visual), static_cast<Kind>(kind)};
	return slot.owner;
}

VfxEffectLink VfxEffectLinks::Read(std::uintptr_t visual) {
	return {Get<std::int32_t>(visual, particle_visual::kResource), Get<std::uint32_t>(visual, particle_visual::kEcb),
	        Get<std::uint32_t>(visual, particle_visual::kControl)};
}

void VfxEffectLinks::Save(std::uint32_t frame, const BattleSystem& s) {
	Frame& f = ring_[frame % ring_.size()];
	f.frame = frame;
	f.count = f.visualCount = 0;
	f.overflowed = false;
	f.saved = true;
	vtables_ = {s.Resolved(s.Addresses().objects.vfxParticleVisual), s.Resolved(s.Addresses().objects.vfxTraceVisual)};
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		const VfxContainerView view(object);
		if (!view.StackPlausible()) return;
		ContainerOwners& owners = OwnersOf(reinterpret_cast<std::uintptr_t>(object));
		for (std::size_t i = 0; i < view.Capacity(); ++i) {
			const std::uint32_t actor = view.Owner(i).object;
			if (!actor) continue;
			if (const auto visual = Get<std::uint32_t>(actor, vfx_visual::kVisual)) {
				if (f.visualCount == kMaxObjects) {
					f.overflowed = true;
				} else {
					VisualWords& saved = f.visuals[f.visualCount++];
					saved.visual = visual;
					for (std::size_t w = 0; w < saved.words.size(); ++w) saved.words[w] = Get<std::uint32_t>(visual, vfx_visual::kUnsavedWords[w]);
				}
			}
			const LinkOwner& owner = LinkOwnerOf(owners.slots[i], actor);
			if (!owner.component) continue;
			if (f.count == kMaxLinks) f.overflowed = true;
			else f.entries[f.count++] = {owner.component, owner.kind, Read(owner.component)};
		}
	});
}

VfxEffectLinksRestore VfxEffectLinks::Restore(std::uint32_t frame, Engines restored) {
	VfxEffectLinksRestore result;
	const Frame& f = ring_[frame % ring_.size()];
	if (!f.saved || f.frame != frame) return result;
	result.unkept += f.overflowed ? 1 : 0;
	for (std::size_t i = 0; i < f.visualCount; ++i) {
		const VisualWords& saved = f.visuals[i];
		bool changed = false;
		for (std::size_t w = 0; w < saved.words.size(); ++w) {
			if (Get<std::uint32_t>(saved.visual, vfx_visual::kUnsavedWords[w]) == saved.words[w]) continue;
			Put(saved.visual, vfx_visual::kUnsavedWords[w], saved.words[w]);
			changed = true;
		}
		result.visualWords += changed ? 1 : 0;
	}
	for (std::size_t i = 0; i < f.count; ++i) {
		const Entry& saved = f.entries[i];
		const auto kind = static_cast<std::size_t>(saved.kind);
		if (!restored[kind]) continue;
		if (Get<std::uintptr_t>(saved.visual, 0) != vtables_[kind]) {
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
