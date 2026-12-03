#include "game/battle/GameplayHash.hxx"

#include <algorithm>
#include <cassert>
#include <cstring>

#include "game/battle/ProjectileFacing.hxx"

namespace sfxt::game {
namespace {

// A 64-bit hash over 8-byte words: FNV-1a's xor-then-multiply, then an xor-shift that brings the high bits down. For a
// fixed state each step is a bijection of the word, and for a fixed word a bijection of the state, so one changed word
// always changes the value; eight bytes per step keep a save of a few hundred KiB well under the budget. It is not the
// library's StateHash: only machines running this code compare it.
class WordHash {
public:
	void Word(std::uint64_t word) {
		h_ = (h_ ^ word) * kMultiplier;
		h_ ^= h_ >> 32;
	}
	void Bytes(const std::uint8_t* at, std::size_t size) {
		for (; size >= sizeof(std::uint64_t); at += sizeof(std::uint64_t), size -= sizeof(std::uint64_t)) {
			std::uint64_t word;
			std::memcpy(&word, at, sizeof word);
			Word(word);
		}
		if (size == 0) return;
		std::uint64_t tail = 0;
		std::memcpy(&tail, at, size);
		Word(tail);
	}
	// splitmix64's finaliser: the sums below add finished values, so each must already be well mixed.
	std::uint64_t Finish() const {
		std::uint64_t x = h_;
		x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
		x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
		return x ^ (x >> 31);
	}

private:
	static constexpr std::uint64_t kMultiplier = 0x9E3779B97F4A7C15ull; // odd
	std::uint64_t h_ = 0xCBF29CE484222325ull;                           // FNV-1a's offset basis
};

// One entry or region: its size, then the parts its masks leave.
std::uint64_t HashParts(std::span<const std::uint8_t> bytes, std::span<const ByteRange> parts, std::uint64_t tag) {
	WordHash h;
	h.Word(tag << 32 | bytes.size());
	for (const ByteRange& part : parts) h.Bytes(bytes.data() + part.begin, part.end - part.begin);
	return h.Finish();
}

bool HasFacesCamera(std::span<const MaskGroup> groups) {
	return std::any_of(groups.begin(), groups.end(), [](const MaskGroup& g) { return g.when == MaskWhen::FacesCamera; });
}

bool FacesCamera(const void* object) {
	return static_cast<const std::uint8_t*>(object)[net::kProjectileFacing] == net::kFacesCamera;
}

std::span<const MaskGroup> RegionGroups(RegionKind kind) {
	for (const RegionMask& row : RegionMasks()) {
		if (row.kind == kind) return row.groups;
	}
	return {};
}

// What one class (or the gap regions) contributed: the sum of its finished entry hashes, so the order objects are met in
// does not matter, and its counts.
struct Contribution {
	std::uint64_t sum = 0;
	std::uint32_t entries = 0, stale = 0;
};

} // namespace

GameplayHash::GameplayHash(const BattleAddresses& a) : addresses_(&a), masks_(ClassMasks(a)) {
	assert(RingClassCount(a) <= kMaxRingClasses);
	for (std::size_t ring = 0; ring < RingClassCount(a); ++ring) {
		const Vtable vtable = RingClassVtable(a, ring);
		const auto row = std::find_if(masks_.begin(), masks_.end(), [&](const ClassMask& m) {
			return vtable.Present() && m.vtable.va == vtable.va;
		});
		maskOf_[ring] = row == masks_.end() ? nullptr : &*row;
	}
}

void GameplayHash::NoteGap(HashGap gap, std::uintptr_t vtable) {
	const auto end = gaps_.begin() + static_cast<std::ptrdiff_t>(gapCount_);
	if (std::any_of(gaps_.begin(), end, [&](const ClassGap& g) { return g.gap == gap && g.vtable == vtable; })) return;
	if (gapCount_ < gaps_.size()) gaps_[gapCount_++] = {gap, vtable};
}

HashedSave GameplayHash::Hash(const BattleSystem& s, const SavedState& save, HashScope scope, HashPartSink* sink) {
	HashedSave result;
	std::array<Contribution, kMaxRingClasses> classes{};
	std::array<ByteRange, kMaxHashedParts> parts;

	ForEachRecorded(s, save.key, [&](const RecordedEntry& e) {
		if (e.status == Recorded::Unknown) {
			++result.unknown;
			NoteGap(HashGap::NoRingRow, addresses_->objects.mementos[s.MementoClassOf(e.object)->index].vftable);
			return;
		}
		Contribution& c = classes[e.ring.ringClass];
		if (e.status == Recorded::Stale) {
			++result.stale;
			++c.stale;
			if (sink) sink->Memento(e.ring.ringClass, 0, {}, {});
			return;
		}
		const ClassMask* mask = maskOf_[e.ring.ringClass];
		if (!mask) NoteGap(HashGap::NoMaskRow, RingClassVtable(*addresses_, e.ring.ringClass).va);
		const std::span<const MaskGroup> groups = mask ? mask->groups : std::span<const MaskGroup>();
		const bool facesCamera = HasFacesCamera(groups) && FacesCamera(e.object);
		const ByteRange entry{kMementoVtable.end, static_cast<std::uint32_t>(e.memento.size())};
		const std::size_t n = HashedParts(groups, scope, facesCamera, entry, parts);
		const std::uint64_t hash = HashParts(e.memento, std::span(parts).first(n), e.ring.ringClass);
		if (sink) sink->Memento(e.ring.ringClass, hash, e.memento, std::span(parts).first(n));
		c.sum += hash;
		++c.entries;
		++result.entries;
	});

	Contribution regions;
	for (const ExtraRegion& r : save.extras.regions) {
		const std::size_t n = HashedParts(RegionGroups(r.kind), scope, false, {0, r.size}, parts);
		const std::span<const std::uint8_t> bytes = save.extras.bytes.subspan(r.offset, r.size);
		const std::uint64_t hash = HashParts(bytes, std::span(parts).first(n), static_cast<std::uint64_t>(r.kind));
		if (sink) sink->Region(r, hash, bytes, std::span(parts).first(n));
		regions.sum += hash;
		++regions.entries;
	}
	result.regions = static_cast<int>(regions.entries);

	WordHash total;
	for (std::size_t ring = 0; ring < RingClassCount(*addresses_); ++ring) {
		total.Word(std::uint64_t{classes[ring].stale} << 32 | classes[ring].entries);
		total.Word(classes[ring].sum);
	}
	total.Word(static_cast<std::uint64_t>(result.unknown));
	total.Word(regions.entries);
	total.Word(regions.sum);
	total.Word(save.simStream);
	result.value = total.Finish();
	return result;
}

} // namespace sfxt::game
