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

// The vectors of one memento entry, read by value from the buffers the entry owns (a record copies each vector of the object
// into the entry's own), each hashed with its offset; their fold. Only [first, last) is read, and only of a triple laid
// out as every std::vector is: first <= last <= end (the elements inside the vector's own allocation), whole elements
// where their size is known, a null first only when empty, at most kMaxVectorBytes. Anything else is hashed as such and
// never read through. The table (HashMasks) lists real vectors only, so for each of them the read stays inside the
// buffer the entry owns; the shape rule keeps a word that is not one from being followed. (A determinism run,
// 2026-12-03, MSR/0, frame about 5263: BlackOut::Director's +0x10, then listed as a vector, is a std::deque {proxy, map,
// map size, offset, size}; read as {first, last, end} with map above proxy it passed the old rule, which did not look
// at the third word, and the read ran from the proxy through the heap into an unmapped page.)
constexpr std::uint32_t kMaxVectorBytes = 1u << 20;

bool LaidOutAsVector(std::uint32_t first, std::uint32_t last, std::uint32_t end, std::uint32_t elementSize) {
	if (first == 0) return last == 0 && end == 0; // empty, never allocated
	return first <= last && last <= end && last - first <= kMaxVectorBytes && (elementSize == 0 || (last - first) % elementSize == 0);
}
// What the scope reads of each element of `vector` (ElementParts): its element groups applied to one element.
ElementParts PartsOf(const HashedVector& vector, HashScope scope) {
	ElementParts e;
	if (vector.elementSize == 0 || vector.elementGroups.empty()) return e; // read whole
	std::array<ByteRange, kMaxHashedParts> parts;
	const std::size_t n = HashedParts(vector.elementGroups, scope, false, {0, vector.elementSize}, parts);
	assert(n <= e.parts.size() && "an element with more hashed parts than ElementParts holds");
	e.size = vector.elementSize;
	e.count = std::min(n, e.parts.size());
	std::copy_n(parts.begin(), e.count, e.parts.begin());
	return e;
}
// One vector's elements: every byte, or element by element (LaidOutAsVector admits whole elements only) the parts read.
void HashElements(WordHash& h, std::span<const std::uint8_t> elements, const ElementParts& read) {
	if (read.size == 0) return h.Bytes(elements.data(), elements.size());
	for (std::size_t at = 0; at + read.size <= elements.size(); at += read.size) {
		for (const ByteRange& part : read.Parts()) h.Bytes(elements.data() + at + part.begin, part.end - part.begin);
	}
}

std::uint64_t DigestVectors(std::span<const std::uint8_t> memento, std::span<const HashedVector> vectors, HashScope scope,
                            std::span<VectorDigest, kMaxHashedVectors> digests,
                            std::span<std::span<const std::uint8_t>, kMaxHashedVectors> elements,
                            std::span<ElementParts, kMaxHashedVectors> read) {
	assert(vectors.size() <= kMaxHashedVectors);
	WordHash all;
	for (std::size_t i = 0; i < vectors.size() && i < kMaxHashedVectors; ++i) {
		VectorDigest& d = digests[i];
		const std::uint32_t offset = vectors[i].offset;
		d = {offset, 0, 0};
		elements[i] = {};
		read[i] = PartsOf(vectors[i], scope);
		std::uint32_t triple[3] = {};
		if (offset + sizeof triple <= memento.size()) std::memcpy(triple, memento.data() + offset, sizeof triple);
		const std::uint32_t first = triple[0], last = triple[1];
		// Empty is empty, with a buffer or without (the desktop synctest, 2026-12-03, frame 976: a team's vector null in
		// the first save, an empty buffer after the restore).
		const bool plausible = LaidOutAsVector(first, last, triple[2], vectors[i].elementSize);
		WordHash h;
		h.Word(std::uint64_t{offset} << 32 | (plausible ? last - first : 0xFFFFFFFFu));
		if (plausible) {
			d.bytes = last - first;
			elements[i] = {reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(first)), d.bytes};
			HashElements(h, elements[i], read[i]);
		}
		d.hash = h.Finish();
		all.Word(d.hash);
	}
	return all.Finish();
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

// What one part (HashPart) contributed: the sum of its finished entry or region hashes, so the order objects are met in
// does not matter, and its counts.
struct Contribution {
	std::uint64_t sum = 0;
	std::uint32_t entries = 0, stale = 0;
};

// A part's own sum (HashedSave::Parts): its counts and its sum, mixed as the value's words are, cut to 32 bits.
std::uint32_t PartSum(const Contribution& c) {
	WordHash h;
	h.Word(std::uint64_t{c.stale} << 32 | c.entries);
	h.Word(c.sum);
	return static_cast<std::uint32_t>(h.Finish());
}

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

std::size_t GameplayHash::PartCount() const {
	return SimStreamPart() + 1;
}

HashPart GameplayHash::PartAt(std::size_t part) const {
	assert(part < PartCount());
	const std::size_t rings = RingClassCount(*addresses_);
	if (part < rings) return {HashPart::Kind::RingClass, part};
	if (part < UnrecordedPart()) return {HashPart::Kind::Region, part - rings};
	return {part == UnrecordedPart() ? HashPart::Kind::Unrecorded : HashPart::Kind::SimStream, 0};
}

std::string GameplayHash::PartName(std::size_t part) const {
	const HashPart p = PartAt(part);
	switch (p.kind) {
	case HashPart::Kind::RingClass:
		if (const char* name = RingClassName(p.index)) return name;
		return "ring class " + std::to_string(p.index);
	case HashPart::Kind::Region: return Describe(static_cast<ExtraPart>(p.index));
	case HashPart::Kind::Unrecorded: return "objects with no RING row";
	case HashPart::Kind::SimStream: return "sim stream";
	}
	return {};
}

std::size_t GameplayHash::RegionPart(ExtraPart part) const {
	assert(static_cast<std::size_t>(part) < kExtraParts);
	return RingClassCount(*addresses_) + static_cast<std::size_t>(part);
}

HashedSave GameplayHash::Hash(const BattleSystem& s, const SavedState& save, HashScope scope, HashPartSink* sink) {
	HashedSave result;
	std::array<Contribution, kMaxHashParts> contributions{}; // by part (PartAt); a ring class's part is its index
	std::array<ByteRange, kMaxHashedParts> parts;
	std::array<VectorDigest, kMaxHashedVectors> digests;
	std::array<std::span<const std::uint8_t>, kMaxHashedVectors> elements;
	std::array<ElementParts, kMaxHashedVectors> read;

	ForEachRecorded(s, save.key, [&](const RecordedEntry& e) {
		if (e.status == Recorded::Unknown) {
			++result.unknown;
			NoteGap(HashGap::NoRingRow, addresses_->objects.mementos[s.MementoClassOf(e.object)->index].vftable);
			return;
		}
		Contribution& c = contributions[e.ring.ringClass];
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
		std::uint64_t hash = HashParts(e.memento, std::span(parts).first(n), e.ring.ringClass);
		const std::span<const HashedVector> vectors =
			mask ? mask->vectors.first(std::min(mask->vectors.size(), kMaxHashedVectors)) : std::span<const HashedVector>();
		std::uint64_t contents = 0;
		if (!vectors.empty()) {
			contents = DigestVectors(e.memento, vectors, scope, digests, elements, read);
			WordHash both;
			both.Word(hash);
			both.Word(contents);
			hash = both.Finish();
		}
		if (sink) sink->Memento(e.ring.ringClass, hash, e.memento, std::span(parts).first(n));
		if (sink && !vectors.empty())
			sink->Contents(e.ring.ringClass, contents, std::span(digests).first(vectors.size()), std::span(elements).first(vectors.size()),
			               std::span(read).first(vectors.size()));
		c.sum += hash;
		++c.entries;
		++result.entries;
	});

	for (const ExtraRegion& r : save.extras.regions) {
		const std::size_t n = HashedParts(RegionGroups(r.kind), scope, false, {0, r.size}, parts);
		const std::span<const std::uint8_t> bytes = save.extras.bytes.subspan(r.offset, r.size);
		const std::uint64_t hash = HashParts(bytes, std::span(parts).first(n), static_cast<std::uint64_t>(r.kind));
		if (sink) sink->Region(r, hash, bytes, std::span(parts).first(n));
		Contribution& c = contributions[RegionPart(r.part)];
		c.sum += hash;
		++c.entries;
	}
	result.regions = static_cast<int>(save.extras.regions.size());
	contributions[UnrecordedPart()].entries = static_cast<std::uint32_t>(result.unknown);
	contributions[SimStreamPart()].sum = save.simStream;

	// The value: each ring class, then the objects with no RING row, every gap region together and the sim stream.
	WordHash total;
	for (std::size_t ring = 0; ring < RingClassCount(*addresses_); ++ring) {
		total.Word(std::uint64_t{contributions[ring].stale} << 32 | contributions[ring].entries);
		total.Word(contributions[ring].sum);
	}
	Contribution regions;
	for (std::size_t row = 0; row < kExtraParts; ++row) {
		const Contribution& c = contributions[RegionPart(static_cast<ExtraPart>(row))];
		regions.sum += c.sum;
		regions.entries += c.entries;
	}
	total.Word(contributions[UnrecordedPart()].entries);
	total.Word(regions.entries);
	total.Word(regions.sum);
	total.Word(contributions[SimStreamPart()].sum);
	result.value = total.Finish();

	result.partCount = PartCount();
	for (std::size_t part = 0; part < result.partCount; ++part) result.partSums[part] = PartSum(contributions[part]);
	return result;
}

} // namespace sfxt::game
