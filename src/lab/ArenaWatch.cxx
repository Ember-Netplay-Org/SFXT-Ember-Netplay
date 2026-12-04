#include "lab/ArenaWatch.hxx"

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

#include "game/battle/ActorComponents.hxx"
#include "game/battle/EffectState.hxx"
#include "game/battle/VfxContainer.hxx"
#include "game/battle/VfxEffectLinks.hxx"

namespace sfxt::lab {
namespace {

constexpr std::size_t kArenaAtMost = 0x10000; // a container's arena is a few KiB; anything larger is not one
constexpr std::size_t kObjectSpawn = 0x58, kObjectAlive = 0x5C; // Vfx::Impl::Actor's pointers into its slot

template <class T> T Read(std::uintptr_t at) {
	T value;
	std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof value);
	return value;
}

} // namespace

bool ArenaWatch::Watching(int frame) const {
	for (const auto& [from, to] : ranges_)
		if (frame >= from && frame <= to) return true;
	return false;
}

void ArenaWatch::Before(const game::BattleSystem& s, int frame, const char* what) {
	frame_ = frame;
	what_ = what;
	armed_ = Watching(frame);
	if (!armed_) return;
	std::size_t count = 0;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		const auto container = reinterpret_cast<std::uintptr_t>(object);
		const auto arena = Read<std::uintptr_t>(container + game::vfx_container::kArena);
		const auto size = Read<std::uint32_t>(container + game::vfx_container::kArenaSize);
		if (count == arenas_.size()) arenas_.emplace_back();
		Arena& a = arenas_[count++];
		a.container = container;
		a.bytes.assign(arena && size <= kArenaAtMost ? size : 0, 0);
		if (!a.bytes.empty()) std::memcpy(a.bytes.data(), reinterpret_cast<const void*>(arena), a.bytes.size());
	});
	arenas_.resize(count);
	if (std::strcmp(what, "play") == 0) SnapshotPools(s, frame);
}

void ArenaWatch::After(const game::BattleSystem& s) {
	if (!armed_) return;
	armed_ = false;
	if (std::strcmp(what_, "restore") == 0) ComparePools(s);
	for (std::size_t index = 0; index < arenas_.size(); ++index) {
		const Arena& a = arenas_[index];
		if (a.bytes.empty()) continue;
		const game::VfxContainerView view(reinterpret_cast<void*>(a.container));
		const auto arena = Read<std::uintptr_t>(a.container + game::vfx_container::kArena);
		const std::size_t capacity = view.Capacity();
		if (!capacity || capacity > game::vfx_container::kMaxCapacity) continue;
		const std::size_t slice = a.bytes.size() / capacity;
		const auto* now = reinterpret_cast<const std::uint8_t*>(arena);
		for (std::size_t slot = 0; slot < capacity; ++slot) {
			const std::size_t at = slot * slice;
			if (std::memcmp(a.bytes.data() + at, now + at, slice) != 0) LogSlot(s, index, a.container, slot, slice, a.bytes.data() + at, now + at);
		}
	}
}

void ArenaWatch::LogSlot(const game::BattleSystem& s, std::size_t index, std::uintptr_t container, std::size_t slot, std::size_t sliceSize,
                         const std::uint8_t* before, const std::uint8_t* after) const {
	const game::VfxContainerView view(reinterpret_cast<void*>(container));
	const std::uintptr_t object = view.Owner(slot).object;
	bool listed = false;
	view.ForEachListed([&](void* o) { listed = listed || reinterpret_cast<std::uintptr_t>(o) == object; });
	const auto arena = Read<std::uintptr_t>(container + game::vfx_container::kArena);
	const std::uintptr_t sliceAt = arena + slot * sliceSize;
	std::uintptr_t spawnAt = 0, aliveAt = 0;
	if (object) {
		spawnAt = Read<std::uintptr_t>(object + kObjectSpawn);
		aliveAt = Read<std::uintptr_t>(object + kObjectAlive);
	}
	const auto offsetIn = [&](std::uintptr_t p) { return p >= sliceAt && p < sliceAt + sliceSize ? static_cast<int>(p - sliceAt) : -1; };
	// The object's link to its effect: a particle visual's Eva effect ("eva") or a trace visual's trail ("trail").
	game::VfxEffectLink link;
	const char* kind = "none";
	const std::uint32_t visualOf = object ? Read<std::uint32_t>(object + game::vfx_visual::kVisual) : 0;
	const unsigned cancel = visualOf ? Read<std::uint32_t>(visualOf + game::vfx_visual::kCancel) : 0;
	char classes[64] = "";
	if (object) { // the first components' vftables (preferred-base VAs), to name an object with neither visual
		const auto first = Read<std::uintptr_t>(object + game::actor_components::kVector), last = Read<std::uintptr_t>(object + game::actor_components::kVector + 4);
		int n = 0;
		for (std::uintptr_t e = first; e < last && e < first + 4 * game::actor_components::kEntry && n < 50; e += game::actor_components::kEntry)
			if (const auto component = Read<std::uintptr_t>(e))
				n += std::snprintf(classes + n, sizeof classes - n, "%X,", static_cast<unsigned>(Read<std::uintptr_t>(component) - reinterpret_cast<std::uintptr_t>(game::MainImage()) + game::kPreferredBase));
	}
	for (const auto& [vtable, name] : {std::pair{s.Addresses().objects.vfxParticleVisual, "eva"}, std::pair{s.Addresses().objects.vfxTraceVisual, "trail"}}) {
		const std::uintptr_t resolved = s.Resolved(vtable);
		const std::uintptr_t visual = object && resolved ? game::actor_components::FirstOfClass(object, resolved) : 0;
		if (!visual) continue;
		link = game::VfxEffectLinks::Read(visual);
		kind = name;
	}
	std::string words;
	for (std::size_t off = 0; off + 4 <= sliceSize; off += 4) {
		std::uint32_t was, is;
		std::memcpy(&was, before + off, 4);
		std::memcpy(&is, after + off, 4);
		if (was == is) continue;
		char word[48];
		std::snprintf(word, sizeof word, " +%02zX %08X->%08X", off, static_cast<unsigned>(was), static_cast<unsigned>(is));
		words += word;
	}
	netplay::Logf(log_, "watch: %d %s #%zu slot %zu (%zu bytes) obj %08X [%s] cancel %u %s %d %08X %s spawn@+%d %d alive@+%d %d:%s", frame_, what_,
	              index, slot, sliceSize, static_cast<unsigned>(object), classes, cancel, kind, link.resource, static_cast<unsigned>(link.ecb), listed ? "listed" : "not listed", offsetIn(spawnAt),
	              spawnAt ? Read<std::int32_t>(spawnAt) : 0, offsetIn(aliveAt), aliveAt ? Read<std::int32_t>(aliveAt) : 0, words.c_str());
}

// The Eva pools as the first play's update of `frame` starts from them (each pool's entries and free flags), kept for the
// restores of that frame.
void ArenaWatch::SnapshotPools(const game::BattleSystem& s, int frame) {
	const auto manager = reinterpret_cast<std::uintptr_t>(game::Resolve(s.Addresses().effects.manager.va, game::MainImage()));
	Pools& p = poolSnapshots_[static_cast<std::size_t>(frame) % poolSnapshots_.size()];
	p.frame = frame;
	for (std::size_t pool = 0; pool < game::eva::kPoolCount; ++pool) {
		game::eva::PoolHeader h;
		std::memcpy(&h, reinterpret_cast<const void*>(manager + game::eva::HeaderAt(0, pool)), sizeof h);
		const std::size_t size = game::eva::kPoolSpecs[pool].entrySize;
		p.bytes[pool].assign(reinterpret_cast<const std::uint8_t*>(h.elements), reinterpret_cast<const std::uint8_t*>(h.elements) + h.capacity * size);
		p.free[pool].assign(h.capacity, 0);
		for (std::uint32_t i = h.used; i < h.capacity; ++i)
			p.free[pool][(Read<std::uint32_t>(h.freeStack + i * 4) - h.elements) / size] = 1;
	}
}

// After a restore of `frame_`: the pools against the state the first play's update of that frame started from.
void ArenaWatch::ComparePools(const game::BattleSystem& s) const {
	const Pools& p = poolSnapshots_[static_cast<std::size_t>(frame_) % poolSnapshots_.size()];
	if (p.frame != frame_) return;
	const auto manager = reinterpret_cast<std::uintptr_t>(game::Resolve(s.Addresses().effects.manager.va, game::MainImage()));
	for (std::size_t pool = 0; pool < game::eva::kPoolCount; ++pool) {
		game::eva::PoolHeader h;
		std::memcpy(&h, reinterpret_cast<const void*>(manager + game::eva::HeaderAt(0, pool)), sizeof h);
		const std::size_t size = game::eva::kPoolSpecs[pool].entrySize;
		std::vector<std::uint8_t> freeNow(h.capacity, 0);
		for (std::uint32_t i = h.used; i < h.capacity; ++i) freeNow[(Read<std::uint32_t>(h.freeStack + i * 4) - h.elements) / size] = 1;
		int differ = 0, freedness = 0;
		std::string first;
		for (std::size_t slot = 0; slot < h.capacity && slot < p.free[pool].size(); ++slot) {
			if (p.free[pool][slot] != freeNow[slot]) {
				++freedness;
				char line[64];
				if (freedness <= 6) std::snprintf(line, sizeof line, " [%zu %s->%s]", slot, p.free[pool][slot] ? "free" : "live", freeNow[slot] ? "free" : "live");
				if (freedness <= 6) first += line;
				continue;
			}
			if (freeNow[slot]) continue;
			const std::uint8_t* then = p.bytes[pool].data() + slot * size;
			const auto* now = reinterpret_cast<const std::uint8_t*>(h.elements + slot * size);
			if (std::memcmp(then, now, size) == 0) continue;
			if (++differ > 6) continue;
			char line[200];
			int n = std::snprintf(line, sizeof line, " {%zu %08X", slot, static_cast<unsigned>(h.elements + slot * size));
			int words = 0;
			for (std::size_t off = 0; off + 4 <= size && words < 4; off += 4) {
				std::uint32_t a, b;
				std::memcpy(&a, then + off, 4);
				std::memcpy(&b, now + off, 4);
				if (a == b) continue;
				++words;
				n += std::snprintf(line + n, sizeof line - n, " +%zX %08X->%08X", off, static_cast<unsigned>(a), static_cast<unsigned>(b));
			}
			std::snprintf(line + n, sizeof line - n, "}");
			first += line;
		}
		netplay::Logf(log_, "watch: %d restore pool %zu against the first play's start: %d live entries differ, %d free/live differ (used %u):%s",
		              frame_, pool, differ, freedness, h.used, first.c_str());
	}
}
} // namespace sfxt::lab
