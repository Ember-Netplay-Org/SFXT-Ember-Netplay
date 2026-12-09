// GameplayHash and ForEachRecorded (src/game/battle/GameplayHash.hxx, MementoStore.hxx) over a synthetic battle whose
// objects record as the engine's record template does (FakeMementos.hxx): the ring lookup finds the entry just recorded
// and refuses a stale one; a masked byte never changes the hash and an unmasked one always does, in both scopes, which
// differ exactly by the PeersOnly masks; neither the map order nor which object holds which state matters; a class with
// no mask row is hashed whole and reported once, one with no ring row reported once; the gap regions and the sim stream
// count; each part's own sum moves with exactly its part, beside the value (the checkpoints' part sums); nothing allocates
// per hash; and the cost on a battle of realistic size.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#include "FakeMementos.hxx"
#include "game/battle/GameplayHash.hxx"
#include "game/battle/MementoStore.hxx"

using namespace sfxt_test;

namespace {

std::size_t g_allocations = 0;

} // namespace

void* operator new(std::size_t size) {
	++g_allocations;
	if (void* p = std::malloc(size ? size : 1)) return p;
	throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using Fighter = MementoObject<0x3800, 0x3704, 0x2910>;
using Projectile = MementoObject<0x200, 0x130, 0x130>;
using Director = MementoObject<0x100, 0x58, 0x58>;
using Newcomer = MementoObject<0x100, 0x80, 0x80>; // records, has a RING row, has no mask row

int __fastcall RecordsNothing(void*, void*, MementoId*) { return 0; }

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	MementoEntry mementoRows[1]{};
	FakeSystem system;
	FakeInput input;
	Fighter fighter[2];
	Projectile projectile[2];
	Director time;
	Newcomer newcomer;
	FakeObject<0x40> stranger; // a memento class with no RING row
	FakeObject<0x40> sound;    // not a memento class: records nothing
	Vtable newcomerVtable, strangerVtable;

	Battle() {
		a.input.director = FakeInput::MakeVtable(image);
		a.input.detailDirector = image.Add({nullptr});
		a.objects.charaActor = Fighter::MakeVtable(image);
		a.objects.projectileActor = Projectile::MakeVtable(image);
		a.objects.timeDirector = Director::MakeVtable(image);
		newcomerVtable = Newcomer::MakeVtable(image);
		a.rings.Add(a.objects.charaActor, 0x3704);
		a.rings.Add(a.objects.projectileActor, 0x130);
		a.rings.Add(a.objects.timeDirector, 0x58);
		a.rings.Add(newcomerVtable, 0x80);
		const void* nothing = reinterpret_cast<const void*>(&RecordsNothing);
		strangerVtable = image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nothing});
		mementoRows[0] = {strangerVtable.va, 0x10};
		a.objects.mementos = mementoRows;
		a.objects.mementoCount = 1;

		input.outer.SetVtable(a.input.director, image);
		for (Fighter& f : fighter) f.SetVtable(a.objects.charaActor, image);
		for (Projectile& p : projectile) p.SetVtable(a.objects.projectileActor, image);
		time.SetVtable(a.objects.timeDirector, image);
		newcomer.SetVtable(newcomerVtable, image);
		stranger.SetVtable(strangerVtable, image);
		sound.SetVtable(image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nothing}), image);
		for (std::size_t o = 4; o < 0x2910; o += 4) {
			fighter[0].Set<std::uint32_t>(o, 0x1000 + static_cast<std::uint32_t>(o));
			fighter[1].Set<std::uint32_t>(o, 0x2000 + static_cast<std::uint32_t>(o));
		}
		// The fighters' std::vectors empty (a null first): their contents are read through the triple (ClassMask::vectors).
		for (const HashedVector& v : ClassMasks(a)[0].vectors) {
			for (Fighter& f : fighter) {
				for (std::uint32_t w = 0; w < 16; w += 4) f.Set<std::uint32_t>(v.offset + w, 0);
			}
		}
		projectile[0].Set<std::uint32_t>(0x40, 0xAAAA);
		projectile[1].Set<std::uint32_t>(0x40, 0xBBBB);
		Seat(false);
	}
	void Seat(bool reversed) {
		std::vector<void*> actors = {fighter[0].Ptr(), fighter[1].Ptr(), projectile[0].Ptr(), projectile[1].Ptr(),
		                             newcomer.Ptr(), stranger.Ptr(), sound.Ptr()};
		std::vector<void*> directors = {input.outer.Ptr(), time.Ptr()};
		if (reversed) {
			std::reverse(actors.begin(), actors.end());
			std::reverse(directors.begin(), directors.end());
		}
		system.actors.Set(actors);
		system.directors.Set(directors);
	}
	BattleSystem View() { return system.View(a, image); }
};

std::uint32_t g_frame = 0;

HashedSave Save(Battle& b, GameplayHash& hash, HashScope scope, ExtrasImage extras = {}, std::uint32_t stream = 7) {
	const BattleSystem s = b.View();
	const FrameKey key = RecordMementos(s, ++g_frame);
	return hash.Hash(s, SavedState{key, extras, stream}, scope);
}

void TheRingLookupFindsTheEntryJustRecordedAndRefusesAStaleOne() {
	auto b = std::make_unique<Battle>();
	const BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, 40);
	const std::span<const std::uint8_t> entry = b->fighter[1].Key().JustRecorded(key);
	CHECK_EQ(entry.size(), std::size_t(0x2910));
	CHECK(std::memcmp(entry.data() + 4, b->fighter[1].bytes.data() + 4, 0x2910 - 4) == 0);
	CHECK(b->input.detail.Key().JustRecorded(key).size() == 4); // the input director's ring, through its Detail::Director

	int entries = 0, unknown = 0;
	ForEachRecorded(s, key, [&](const RecordedEntry& e) {
		entries += e.status == Recorded::Entry;
		unknown += e.status == Recorded::Unknown;
		if (e.status == Recorded::Entry) CHECK(e.memento.data() == e.ring.key->JustRecorded(key).data());
	});
	CHECK_EQ(entries, 7); // two fighters, two projectiles, the newcomer, the input director's, the time director's
	CHECK_EQ(unknown, 1); // the stranger; the sound object records nothing

	RecordMementos(s, 41); // a later save: the first key is in the rings, but no longer their last record
	CHECK(b->fighter[1].Key().JustRecorded(key).empty());
	CHECK(b->fighter[1].Key().Newest(key) != nullptr);
	int stale = 0;
	ForEachRecorded(s, key, [&](const RecordedEntry& e) { stale += e.status == Recorded::Stale; });
	CHECK_EQ(stale, 7);

	GameMementoKey unmade{};
	CHECK(unmade.JustRecorded(key).empty());
	GameplayHash hash(b->a);
	const HashedSave late = hash.Hash(s, SavedState{key, {}, 7}, HashScope::Local);
	CHECK(late.stale == 7 && late.entries == 0);
}

// Every byte of a fighter's memento, flipped alone: the hash moves exactly when the scope's masks leave the byte in.
void AMaskedByteNeverCountsAndAnUnmaskedOneAlwaysDoes() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const std::span<const MaskGroup> groups = ClassMasks(b->a)[0].groups; // Chara::Detail::Actor
	for (const HashScope scope : {HashScope::Local, HashScope::Peers}) {
		std::array<ByteRange, kMaxHashedParts> parts;
		const std::size_t n = HashedParts(groups, scope, false, {kMementoVtable.end, 0x2910}, parts);
		std::vector<bool> read(0x2910, false);
		for (std::size_t i = 0; i < n; ++i) std::fill(read.begin() + parts[i].begin, read.begin() + parts[i].end, true);
		CHECK(!read[0x130] && !read[0x1BF8]);                  // pose, component table: never
		CHECK(read[0x12C] == (scope == HashScope::Local));     // a per-machine word: Local only
		const std::uint64_t base = Save(*b, hash, scope).value;
		const auto vectors = ClassMasks(b->a)[0].vectors;
		const auto inTriple = [&](std::size_t o) { // both scopes read the elements through first and last, if end agrees
			return std::any_of(vectors.begin(), vectors.end(), [&](const HashedVector& v) { return o >= v.offset && o < v.offset + 12; });
		};
		for (std::size_t o = kMementoVtable.end; o < 0x2910; ++o) {
			if (inTriple(o)) continue;
			b->fighter[0].bytes[o] ^= 0x5A;
			CHECK((Save(*b, hash, scope).value != base) == read[o]);
			b->fighter[0].bytes[o] ^= 0x5A;
		}
		CHECK_EQ(Save(*b, hash, scope).value, base);
	}
}

void ACameraFacingProjectilesRowsDoNotCount() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const std::uint64_t base = Save(*b, hash, HashScope::Local).value;
	b->projectile[0].Set<std::uint32_t>(0x80, 0x3F800000); // in rows 0..2 (memento +0x70..+0xA0)
	const std::uint64_t moved = Save(*b, hash, HashScope::Local).value;
	CHECK(moved != base);
	b->projectile[0].bytes[0x11C] = 1; // faces the camera
	const std::uint64_t facing = Save(*b, hash, HashScope::Local).value;
	b->projectile[0].Set<std::uint32_t>(0x80, 0x40000000);
	CHECK_EQ(Save(*b, hash, HashScope::Local).value, facing);
	b->projectile[0].Set<std::uint32_t>(0xA0, 1); // past the rows
	CHECK(Save(*b, hash, HashScope::Local).value != facing);
}

void NeitherMapOrderNorAddressesCount() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	for (const HashScope scope : {HashScope::Local, HashScope::Peers}) {
		b->Seat(false);
		const std::uint64_t base = Save(*b, hash, scope).value;
		b->Seat(true);
		CHECK_EQ(Save(*b, hash, scope).value, base);
		std::swap(b->projectile[0].bytes, b->projectile[1].bytes); // each state now at the other's address
		std::swap(b->fighter[0].bytes, b->fighter[1].bytes);
		for (Projectile& p : b->projectile) p.Key() = GameMementoKey{}; // keys travel with the bytes: start afresh
		for (Fighter& f : b->fighter) f.Key() = GameMementoKey{};
		CHECK_EQ(Save(*b, hash, scope).value, base);
		b->Seat(false);
	}
}

void AClassWithoutARowIsHashedWholeAndReportedOnce() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const HashedSave first = Save(*b, hash, HashScope::Peers);
	CHECK_EQ(first.unknown, 1);
	b->newcomer.Set<std::uint32_t>(0x7C, 1); // its memento's last word
	CHECK(Save(*b, hash, HashScope::Peers).value != first.value);
	Save(*b, hash, HashScope::Local);
	CHECK_EQ(hash.Gaps().size(), std::size_t(2));
	CHECK(hash.Gaps()[0].gap == HashGap::NoMaskRow || hash.Gaps()[1].gap == HashGap::NoMaskRow);
	for (const ClassGap& g : hash.Gaps()) {
		CHECK_EQ(g.vtable, g.gap == HashGap::NoMaskRow ? b->newcomerVtable.va : b->strangerVtable.va);
	}
}

void TheRegionsAndTheStreamCount() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	constexpr std::uint32_t kTail = 0x36A4 - 0x1C30, kMotion = kMotionEnd - kMotionBegin;
	std::vector<std::uint8_t> bytes(kTail + kMotion + 16, 0x11);
	std::vector<ExtraRegion> regions = {
		{RegionKind::FighterTail, nullptr, 0, nullptr, kTail, 0},
		{RegionKind::Motion, nullptr, 0, nullptr, kMotion, kTail},
		{RegionKind::Plain, nullptr, 0, nullptr, 16, kTail + kMotion},
	};
	const auto save = [&](HashScope scope) { return Save(*b, hash, scope, ExtrasImage{regions, bytes}).value; };
	for (const HashScope scope : {HashScope::Local, HashScope::Peers}) {
		const std::uint64_t base = save(scope);
		CHECK_EQ(Save(*b, hash, scope, ExtrasImage{regions, bytes}).regions, 3);
		bytes[0x3698 - 0x1C30] ^= 1; // the hit vector: live, never hashed
		CHECK_EQ(save(scope), base);
		bytes[kTail + (kMotionAction - kMotionBegin)] ^= 1; // the Action shared_ptr: live
		CHECK_EQ(save(scope), base);
		bytes[kTail + 20] ^= 1; // a track pointer: per machine
		CHECK((save(scope) != base) == (scope == HashScope::Local));
		bytes[kTail + 20] ^= 1;
		bytes[kTail + kMotion + 3] ^= 1; // a plain region's byte
		const std::uint64_t moved = save(scope);
		CHECK(moved != base);
		std::swap(regions[0], regions[2]); // the regions' order
		CHECK_EQ(save(scope), moved);
		std::swap(regions[0], regions[2]);
		bytes[kTail + kMotion + 3] ^= 1;
		CHECK(Save(*b, hash, scope, ExtrasImage{regions, bytes}, 8).value != base); // the sim stream
	}
}

// A vector's elements count by value in both scopes, wherever the entry's buffer lies; a vector of heap pointers counts
// its pointers in the Local scope (the synctest's) and only how many there are between peers.
void AVectorsContentsCountByValueAndPointersOnlyLocally() {
	const auto probe = std::make_unique<Battle>();
	const auto vectors = ClassMasks(probe->a)[0].vectors;
	const auto values = std::find_if(vectors.begin(), vectors.end(), [](const HashedVector& v) { return v.elementGroups.empty(); });
	const auto pointers = std::find_if(vectors.begin(), vectors.end(), [](const HashedVector& v) { return v.elementSize == 4; });
	CHECK(values != vectors.end() && pointers != vectors.end());
	if (values == vectors.end() || pointers == vectors.end()) return;
	for (const bool heapPointers : {false, true}) {
		auto b = std::make_unique<Battle>();
		GameplayHash hash(b->a);
		const std::uint32_t vector = (heapPointers ? pointers : values)->offset;
		std::array<std::uint32_t, 4> elements = {1, 2, 3, 4}, copy = elements;
		const auto point = [&](std::array<std::uint32_t, 4>& buffer, std::size_t count) {
			const auto at = [&](std::size_t i) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(buffer.data() + i)); };
			b->fighter[0].Set<std::uint32_t>(vector, at(0));
			b->fighter[0].Set<std::uint32_t>(vector + 4, at(count));
			b->fighter[0].Set<std::uint32_t>(vector + 8, at(4));
		};
		point(elements, 4);
		const std::uint64_t local = Save(*b, hash, HashScope::Local).value, peers = Save(*b, hash, HashScope::Peers).value;
		point(copy, 4); // the same elements elsewhere: another entry's buffer
		CHECK_EQ(Save(*b, hash, HashScope::Local).value, local);
		CHECK_EQ(Save(*b, hash, HashScope::Peers).value, peers);
		copy[2] = 30;
		CHECK(Save(*b, hash, HashScope::Local).value != local);
		CHECK((Save(*b, hash, HashScope::Peers).value != peers) == !heapPointers);
		point(copy, 3); // one element fewer: counts in both
		CHECK(Save(*b, hash, HashScope::Peers).value != peers);
	}
}

// A vector with element masks: those words of every element never count, the others always do.
void AVectorsMaskedElementWordsNeverCount() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const auto vectors = ClassMasks(b->a)[0].vectors;
	const auto boxes = std::find_if(vectors.begin(), vectors.end(), [](const HashedVector& v) {
		return !v.elementGroups.empty() && v.elementGroups[0].scope == MaskScope::Both;
	});
	CHECK(boxes != vectors.end());
	if (boxes == vectors.end()) return;
	std::vector<std::uint8_t> elements(2 * boxes->elementSize, 0x11);
	b->fighter[0].Set<std::uint32_t>(boxes->offset, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(elements.data())));
	for (const std::uint32_t word : {4u, 8u}) // last, end
		b->fighter[0].Set<std::uint32_t>(boxes->offset + word,
		                                 static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(elements.data() + elements.size())));
	const std::uint64_t base = Save(*b, hash, HashScope::Local).value;
	const ByteRange masked = boxes->elementGroups[0].ranges[0];
	elements[boxes->elementSize + masked.begin] ^= 0x5A; // the second element's masked word
	CHECK_EQ(Save(*b, hash, HashScope::Local).value, base);
	elements[boxes->elementSize + masked.begin - 1] ^= 0x5A; // the byte right before it
	CHECK(Save(*b, hash, HashScope::Local).value != base);
}

// Words that are not laid out as a std::vector are never read through, however near their two pointers lie: a deque's
// {proxy, map, map size} (BlackOut::Director's, read as a vector until 2026-12-03, ran from the proxy through the heap into
// an unmapped page in a determinism run), a reversed range, a range past its capacity, a part of an element.
void ATripleNotLaidOutAsAVectorIsNeverReadThrough() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const std::uint32_t vector = ClassMasks(b->a)[0].vectors[3].offset;
	std::array<std::uint32_t, 8> words = {1, 2, 3, 4, 5, 6, 7, 8};
	const auto at = [&](std::size_t i) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(words.data() + i)); };
	const auto set = [&](std::uint32_t first, std::uint32_t last, std::uint32_t end) {
		b->fighter[0].Set<std::uint32_t>(vector, first);
		b->fighter[0].Set<std::uint32_t>(vector + 4, last);
		b->fighter[0].Set<std::uint32_t>(vector + 8, end);
	};
	const struct {
		std::uint32_t first, last, end;
	} shapes[] = {
		{at(0), at(6), 8},          // a deque: proxy, map above it, a small map size
		{at(6), at(0), at(8)},      // reversed
		{at(0), at(6), at(4)},      // past its own capacity
		{0, at(2), at(4)},          // elements behind a null first
	};
	for (const auto& s : shapes) {
		set(s.first, s.last, s.end);
		const std::uint64_t before = Save(*b, hash, HashScope::Local).value;
		words[1] ^= 0xFF; // inside [first, last) of the misread range: never read
		CHECK_EQ(Save(*b, hash, HashScope::Local).value, before);
	}
	set(at(0), at(6), at(8)); // a vector: read
	const std::uint64_t vectorHash = Save(*b, hash, HashScope::Local).value;
	words[1] ^= 0xFF;
	CHECK(Save(*b, hash, HashScope::Local).value != vectorHash);
}

// The part list: every ring class, every gap-list row, the objects with no RING row, the sim stream, each named. A change
// to one part moves its own sum and the value, and no other part's sum.
void EachPartSumMovesWithItsPartAlone() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	const std::size_t rings = RingClassCount(b->a);
	const std::size_t camera = rings + static_cast<std::size_t>(ExtraPart::Camera);
	const std::size_t voice = rings + static_cast<std::size_t>(ExtraPart::Voice);
	CHECK_EQ(hash.PartCount(), rings + kExtraParts + 2);
	CHECK(hash.PartName(0) == "Chara::Detail::Actor");
	CHECK(hash.PartName(3) == "ring class 3"); // the newcomer: no mask row
	CHECK(hash.PartName(InputRingClass(b->a)) == "Input::Detail::Director");
	CHECK(hash.PartName(camera) == "E12 camera");
	CHECK(hash.PartName(rings + kExtraParts) == "objects with no RING row");
	CHECK(hash.PartName(rings + kExtraParts + 1) == "sim stream");
	CHECK(hash.PartAt(camera).kind == HashPart::Kind::Region && hash.PartAt(camera).index == std::size_t(ExtraPart::Camera));

	std::vector<std::uint8_t> bytes(32, 0x11);
	const std::vector<ExtraRegion> regions = {
		{RegionKind::Plain, nullptr, 0, nullptr, 16, 0, ExtraPart::Voice},
		{RegionKind::Plain, nullptr, 0, nullptr, 16, 16, ExtraPart::Camera},
	};
	std::uint32_t stream = 7;
	const auto save = [&] { return Save(*b, hash, HashScope::Peers, ExtrasImage{regions, bytes}, stream); };
	// The parts whose sums differ between two saves, and whether the value moved too.
	const auto moved = [&](const HashedSave& before, const HashedSave& after) {
		CHECK_EQ(after.partCount, hash.PartCount());
		std::vector<std::size_t> parts;
		for (std::size_t part = 0; part < after.partCount; ++part) {
			if (before.partSums[part] != after.partSums[part]) parts.push_back(part);
		}
		CHECK(after.value != before.value);
		return parts;
	};
	const HashedSave base = save();
	CHECK_EQ(base.unknown, 1);

	std::array<ByteRange, kMaxHashedParts> read;
	HashedParts(ClassMasks(b->a)[0].groups, HashScope::Peers, false, {kMementoVtable.end, 0x2910}, read);
	b->fighter[1].bytes[read[0].begin] ^= 0x5A; // a byte the peers' scope reads
	CHECK(moved(base, save()) == std::vector<std::size_t>({0}));
	b->fighter[1].bytes[read[0].begin] ^= 0x5A;
	bytes[20] ^= 1; // the camera's region
	CHECK(moved(base, save()) == std::vector<std::size_t>({camera}));
	bytes[20] ^= 1;
	bytes[3] ^= 1; // the voice's
	CHECK(moved(base, save()) == std::vector<std::size_t>({voice}));
	bytes[3] ^= 1;
	stream = 8;
	CHECK(moved(base, save()) == std::vector<std::size_t>({rings + kExtraParts + 1}));
	stream = 7;
	b->a.objects.mementoCount = 0; // the stranger is no memento class now: no object without a RING row
	CHECK(moved(base, save()) == std::vector<std::size_t>({rings + kExtraParts}));
	b->a.objects.mementoCount = 1;
	const HashedSave again = save();
	CHECK(again.value == base.value && std::equal(again.Parts().begin(), again.Parts().end(), base.Parts().begin()));
}

void NothingAllocatesPerHash() {
	auto b = std::make_unique<Battle>();
	GameplayHash hash(b->a);
	Save(*b, hash, HashScope::Peers); // the first record makes the rings
	const BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, ++g_frame);
	const std::size_t before = g_allocations;
	hash.Hash(s, SavedState{key, {}, 7}, HashScope::Local);
	hash.Hash(s, SavedState{key, {}, 7}, HashScope::Peers);
	CHECK_EQ(g_allocations, before);
}

// A battle the size of a real one: the input director's 128 KiB memento, two fighters, a Vfx container's arena, forty
// small objects, the gap regions of two fighters. Prints the cost per hash of each scope.
using BigRing = MementoObject<0x20048, 0x20030, 0x20030>;
using Arena = MementoObject<0x10020, 0x10000, 0x10000>;
using Small = MementoObject<0x100, 0xC0, 0xC0>;

void TheCostOfOneHash() {
	auto b = std::make_unique<Battle>();
	auto big = std::make_unique<BigRing>();
	auto arena = std::make_unique<Arena>();
	std::vector<std::unique_ptr<Small>> smalls(40);
	b->a.objects.replayDirector = BigRing::MakeVtable(b->image); // stands for the input rings: hashed in both scopes
	b->a.objects.vfxContainer = Arena::MakeVtable(b->image);
	b->a.objects.matchDirector = Small::MakeVtable(b->image);
	b->a.rings.Add(b->a.objects.replayDirector, 0x20030);
	b->a.rings.Add(b->a.objects.vfxContainer, 0x10000);
	b->a.rings.Add(b->a.objects.matchDirector, 0xC0);
	big->SetVtable(b->a.objects.replayDirector, b->image);
	arena->SetVtable(b->a.objects.vfxContainer, b->image);
	std::vector<void*> actors = {b->fighter[0].Ptr(), b->fighter[1].Ptr(), arena->Ptr()};
	for (auto& small : smalls) {
		small = std::make_unique<Small>();
		small->SetVtable(b->a.objects.matchDirector, b->image);
		actors.push_back(small->Ptr());
	}
	b->system.actors.Set(actors);
	b->system.directors.Set({big->Ptr()});
	const std::uint32_t tail = 0x3720 - 0x1C30, motion = kMotionEnd - kMotionBegin;
	std::vector<std::uint8_t> bytes(2 * (tail + motion) + 0x400, 0x22);
	std::vector<ExtraRegion> regions;
	for (std::uint32_t f = 0, at = 0; f < 2; ++f, at += tail + motion) {
		regions.push_back({RegionKind::FighterTail, nullptr, 0, nullptr, tail, at});
		regions.push_back({RegionKind::Motion, nullptr, 0, nullptr, motion, at + tail});
	}
	regions.push_back({RegionKind::Plain, nullptr, 0, nullptr, 0x400, 2 * (tail + motion)});

	GameplayHash hash(b->a);
	const BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, ++g_frame);
	std::size_t bytesRead = bytes.size();
	ForEachRecorded(s, key, [&](const RecordedEntry& e) { bytesRead += e.memento.size(); });
	for (const HashScope scope : {HashScope::Local, HashScope::Peers}) {
		constexpr int kRounds = 200;
		std::uint64_t sink = 0;
		const auto start = std::chrono::steady_clock::now();
		for (int i = 0; i < kRounds; ++i) sink += hash.Hash(s, SavedState{key, ExtrasImage{regions, bytes}, 7}, scope).value;
		const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / kRounds;
		std::printf("hash %s: %.1f us per save over %zu KiB of entries and regions (%llx)\n",
		            scope == HashScope::Local ? "Local" : "Peers", us, bytesRead / 1024, static_cast<unsigned long long>(sink));
		CHECK(us < 3000.0); // the budget is 300 us; this bound only catches a pathology on a loaded machine
	}
}

} // namespace

int main() {
	TheRingLookupFindsTheEntryJustRecordedAndRefusesAStaleOne();
	AMaskedByteNeverCountsAndAnUnmaskedOneAlwaysDoes();
	ACameraFacingProjectilesRowsDoNotCount();
	NeitherMapOrderNorAddressesCount();
	AClassWithoutARowIsHashedWholeAndReportedOnce();
	TheRegionsAndTheStreamCount();
	AVectorsContentsCountByValueAndPointersOnlyLocally();
	AVectorsMaskedElementWordsNeverCount();
	ATripleNotLaidOutAsAVectorIsNeverReadThrough();
	EachPartSumMovesWithItsPartAlone();
	NothingAllocatesPerHash();
	TheCostOfOneHash();
	return 0;
}
