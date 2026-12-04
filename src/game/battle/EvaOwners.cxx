#include "game/battle/EvaOwners.hxx"

#include <algorithm>
#include <array>
#include <cstring>

#include "game/battle/VfxContainer.hxx"

namespace sfxt::game {
namespace {

constexpr std::size_t kLiveList = 0x58, kEcbLink = 4;
constexpr std::size_t kActorComponents = 0x38;
constexpr std::size_t kParticleVisualEcb = 0x108, kStageParticleEcb = 0x14;
constexpr std::size_t kNodeNext = 0, kNodeObject = 8; // a Vfx container's list node (VfxContainer.hxx)
constexpr std::size_t kMostEffects = 256;              // the effect pool's capacity
constexpr std::size_t kMostComponents = 64;

template <class T> T At(std::uintptr_t base, std::size_t offset) {
	T value;
	std::memcpy(&value, reinterpret_cast<const void*>(base + offset), sizeof value);
	return value;
}

struct Live {
	std::array<std::uintptr_t, kMostEffects> ecb{};
	std::array<std::uint8_t, kMostEffects> owners{};
	std::size_t count = 0;
};

// The effects on the manager's live list; false when it does not walk as one.
bool WalkLive(std::uintptr_t manager, Live& live) {
	const std::uintptr_t sentinel = manager + kLiveList;
	for (std::uintptr_t link = At<std::uintptr_t>(sentinel, 0); link != sentinel; link = At<std::uintptr_t>(link, 0)) {
		if (!link || live.count == kMostEffects) return false;
		live.ecb[live.count++] = link - kEcbLink;
	}
	std::sort(live.ecb.begin(), live.ecb.begin() + static_cast<std::ptrdiff_t>(live.count));
	return true;
}

// One owner's effect: counted against the live list.
void Own(std::uintptr_t ecb, Live& live, EvaOwnership& audit) {
	if (!ecb) return;
	++audit.owners;
	const auto end = live.ecb.begin() + static_cast<std::ptrdiff_t>(live.count);
	const auto at = std::lower_bound(live.ecb.begin(), end, ecb);
	if (at == end || *at != ecb) {
		++audit.dangling;
		return;
	}
	auto& owners = live.owners[static_cast<std::size_t>(at - live.ecb.begin())];
	if (owners < 0xFF) ++owners;
}

// The effects an actor's components of class `component` hold at `ecbOffset`.
void OwnByComponents(std::uintptr_t actor, std::uintptr_t component, std::size_t ecbOffset, Live& live, EvaOwnership& audit,
                     bool stage) {
	const auto first = At<std::uintptr_t>(actor, kActorComponents), last = At<std::uintptr_t>(actor, kActorComponents + 4);
	if (last < first || (last - first) / 8 > kMostComponents) {
		audit.readable = false;
		return;
	}
	for (std::uintptr_t entry = first; entry < last; entry += 8) {
		const auto c = At<std::uintptr_t>(entry, 0);
		if (!c || At<std::uintptr_t>(c, 0) != component) continue;
		const auto ecb = At<std::uintptr_t>(c, ecbOffset);
		if (ecb && stage) ++audit.stageOwners;
		Own(ecb, live, audit);
	}
}

} // namespace

EvaOwnership AuditEvaOwners(const BattleSystem& s, std::uintptr_t evaManager) {
	EvaOwnership audit;
	Live live;
	audit.readable = WalkLive(evaManager, live);
	audit.live = static_cast<int>(live.count);
	const std::uintptr_t visual = s.Resolved(s.Addresses().objects.vfxParticleVisual);
	const std::uintptr_t stageParticle = s.Resolved(s.Addresses().objects.decorFxParticle);
	s.ForEachObject([&](void* object) {
		const auto at = reinterpret_cast<std::uintptr_t>(object);
		if (s.Is(object, s.Addresses().objects.decorFxActor)) {
			++audit.stageActors;
			OwnByComponents(at, stageParticle, kStageParticleEcb, live, audit, true);
			return;
		}
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		const VfxContainerView container(object);
		for (std::size_t list = 0; list < vfx_container::kLiveLists; ++list) {
			const auto head = reinterpret_cast<std::uintptr_t>(container.ListHead(list));
			std::uint32_t walked = 0;
			for (std::uintptr_t node = head ? At<std::uintptr_t>(head, kNodeNext) : head; node != head; node = At<std::uintptr_t>(node, kNodeNext)) {
				if (!node || ++walked > container.ListSize(list)) {
					audit.readable = false;
					break;
				}
				if (const auto vfx = At<std::uintptr_t>(node, kNodeObject)) OwnByComponents(vfx, visual, kParticleVisualEcb, live, audit, false);
			}
		}
		const int pending = container.PendingCount();
		const auto first = At<std::uintptr_t>(container.Address(), vfx_container::kPending);
		for (int i = 0; i < pending; ++i)
			if (const auto vfx = At<std::uintptr_t>(first + static_cast<std::size_t>(i) * sizeof(VfxShared), 0))
				OwnByComponents(vfx, visual, kParticleVisualEcb, live, audit, false);
	});
	for (std::size_t i = 0; i < live.count; ++i) {
		audit.orphans += live.owners[i] == 0 ? 1 : 0;
		audit.shared += live.owners[i] > 1 ? 1 : 0;
	}
	return audit;
}

} // namespace sfxt::game
