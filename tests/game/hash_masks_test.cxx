// HashMasks (src/game/battle/HashMasks.hxx), the table itself: the two scopes differ exactly by the PeersOnly groups,
// every recording class of both exes has exactly one row and nothing else does, every group says why, and HashedParts
// leaves out exactly what the applicable groups cover.

#include <algorithm>
#include <cstring>
#include <set>
#include <utility>
#include <vector>

#include "game/battle/HashMasks.hxx"
#include "game/battle/MementoStore.hxx"
#include "test_support.hxx"

using namespace sfxt::game;

namespace {

constexpr std::uint32_t kFinite = 0x3000; // past every finite range of the table

std::uint32_t Size(std::span<const MaskGroup> groups) {
	std::uint32_t size = 0x40;
	for (const MaskGroup& g : groups) {
		for (const ByteRange& r : g.ranges) {
			if (r.end != kWholeEntry.end) size = std::max(size, r.end + 0x10);
		}
	}
	CHECK(size <= kFinite);
	return size;
}

// Which bytes of [from, size) HashedParts leaves out.
std::vector<bool> Masked(std::span<const MaskGroup> groups, HashScope scope, bool facesCamera, std::uint32_t from,
                         std::uint32_t size) {
	std::array<ByteRange, kMaxHashedParts> parts;
	const std::size_t n = HashedParts(groups, scope, facesCamera, {from, size}, parts);
	std::vector<bool> masked(size, true);
	std::uint32_t last = from;
	for (std::size_t i = 0; i < n; ++i) {
		CHECK(parts[i].begin >= last && parts[i].begin < parts[i].end && parts[i].end <= size); // in order, apart
		last = parts[i].end;
		for (std::uint32_t o = parts[i].begin; o < parts[i].end; ++o) masked[o] = false;
	}
	return masked;
}

// The same, straight from the groups that apply.
std::vector<bool> Expected(std::span<const MaskGroup> groups, bool peersOnly, bool facesCamera, std::uint32_t from,
                           std::uint32_t size, const std::vector<bool>* base) {
	std::vector<bool> masked = base ? *base : std::vector<bool>(size, false);
	for (std::uint32_t o = 0; o < from; ++o) masked[o] = true;
	for (const MaskGroup& g : groups) {
		if ((g.scope == MaskScope::PeersOnly) != peersOnly) continue;
		if (g.when == MaskWhen::FacesCamera && !facesCamera) continue;
		for (const ByteRange& r : g.ranges) {
			for (std::uint32_t o = r.begin; o < std::min(r.end, size); ++o) masked[o] = true;
		}
	}
	return masked;
}

void CheckScopes(std::span<const MaskGroup> groups, std::uint32_t from) {
	const std::uint32_t size = Size(groups);
	for (const bool facesCamera : {false, true}) {
		const std::vector<bool> local = Masked(groups, HashScope::Local, facesCamera, from, size);
		const std::vector<bool> peers = Masked(groups, HashScope::Peers, facesCamera, from, size);
		const std::vector<bool> both = Expected(groups, false, facesCamera, from, size, nullptr);
		CHECK(local == both);                                                    // Local: the Both groups
		CHECK(peers == Expected(groups, true, facesCamera, from, size, &both));  // Peers: and the PeersOnly ones
	}
}

void TheScopesDifferExactlyByThePeersOnlyGroups() {
	for (const ClassMask& row : ClassMasks(*BattleAddressesFor(ExeBuild::Steam))) CheckScopes(row.groups, kMementoVtable.end);
	for (const RegionMask& row : RegionMasks()) CheckScopes(row.groups, 0);
}

void CheckGroups(std::span<const MaskGroup> groups) {
	std::size_t ranges = 0;
	for (const MaskGroup& g : groups) {
		CHECK(g.reason != nullptr && std::strlen(g.reason) > 20);
		CHECK(!g.ranges.empty());
		for (const ByteRange& r : g.ranges) {
			CHECK(r.begin < r.end);
			CHECK(r.end == kWholeEntry.end || (r.begin % 4 == 0 && r.end % 4 == 0)); // words
		}
		ranges += g.ranges.size();
	}
	CHECK(ranges < kMaxHashedParts);
}

void EveryGroupSaysWhyAndCoversWords() {
	for (const ClassMask& row : ClassMasks(*BattleAddressesFor(ExeBuild::Steam))) {
		CHECK(row.name != nullptr);
		CheckGroups(row.groups);
	}
	for (const RegionMask& row : RegionMasks()) CheckGroups(row.groups);
}

// A RING row added without a mask row (or a mask row for a class that records nothing) fails here, in both exes.
void EveryRecordingClassHasExactlyOneRow() {
	for (const ExeBuild build : {ExeBuild::Steam, ExeBuild::Community}) {
		const BattleAddresses& a = *BattleAddressesFor(build);
		std::multiset<std::uintptr_t> rows;
		for (const ClassMask& row : ClassMasks(a)) rows.insert(row.vtable.va);
		std::multiset<std::uintptr_t> rings;
		for (std::size_t ring = 0; ring < RingClassCount(a); ++ring) rings.insert(RingClassVtable(a, ring).va);
		CHECK(rows == rings);
		CHECK(std::set<std::uintptr_t>(rows.begin(), rows.end()).size() == rows.size());
		CHECK(!rows.contains(0));
	}
}

void HashedPartsMergesClipsAndSkipsTheVtable() {
	constexpr ByteRange a[] = {{0x10, 0x20}, {0x18, 0x30}, {0x0, 0x8}};
	constexpr ByteRange b[] = {{0x28, 0x40}, {0x60, 0x1000}};
	const MaskGroup groups[] = {{MaskScope::Both, MaskWhen::Always, a, "overlapping and before the start"},
	                            {MaskScope::PeersOnly, MaskWhen::Always, b, "past the end of the entry"}};
	std::array<ByteRange, kMaxHashedParts> parts;
	std::size_t n = HashedParts(groups, HashScope::Local, false, {4, 0x50}, parts);
	CHECK_EQ(n, std::size_t(2));
	CHECK(parts[0].begin == 8 && parts[0].end == 0x10);
	CHECK(parts[1].begin == 0x30 && parts[1].end == 0x50);
	n = HashedParts(groups, HashScope::Peers, false, {4, 0x50}, parts);
	CHECK_EQ(n, std::size_t(2));
	CHECK(parts[0].begin == 8 && parts[0].end == 0x10);
	CHECK(parts[1].begin == 0x40 && parts[1].end == 0x50);
	CHECK_EQ(HashedParts({}, HashScope::Peers, false, {4, 4}, parts), std::size_t(0)); // a memento of its vftable alone
	CHECK_EQ(HashedParts({}, HashScope::Local, false, {0, 3}, parts), std::size_t(1));
}

} // namespace

// The masked bytes of [0, size) as {begin, end} runs.
std::vector<ByteRange> Runs(const std::vector<bool>& masked) {
	std::vector<ByteRange> runs;
	for (std::uint32_t o = 0; o < masked.size(); ++o) {
		if (!masked[o]) continue;
		if (!runs.empty() && runs.back().end == o) ++runs.back().end;
		else runs.push_back({o, o + 1});
	}
	return runs;
}

std::span<const MaskGroup> RegionRow(RegionKind kind) {
	for (const RegionMask& row : RegionMasks()) {
		if (row.kind == kind) return row.groups;
	}
	CHECK(!"a region kind with no mask row");
	return {};
}

bool Same(const std::vector<ByteRange>& a, std::initializer_list<ByteRange> b) {
	return std::equal(a.begin(), a.end(), b.begin(), b.end(),
	                  [](ByteRange x, ByteRange y) { return x.begin == y.begin && x.end == y.end; });
}

// The camera (EMBER_DETERMINISM.md section 7): between peers the display's words are masked; in both scopes the motion's
// aim and the shown view that carries it. The actor's own state has no mask row, and the two source EmCameras' position
// and easing are hashed in both.
void TheCameraMasksTheDisplaysWordsAndTheAim() {
	const auto& rows = ClassMasks(*BattleAddressesFor(ExeBuild::Steam));
	const auto view = std::find_if(rows.begin(), rows.end(), [](const ClassMask& r) { return std::strcmp(r.name, "View::Director") == 0; });
	CHECK(view != rows.end());
	const std::uint32_t from = kMementoVtable.end; // a memento's vftable word is never hashed
	CHECK(Same(Runs(Masked(view->groups, HashScope::Peers, false, from, 0x200)), {{0, 4}, {0x10, 0x54}, {0x64, 0x68}}));
	CHECK(Same(Runs(Masked(view->groups, HashScope::Local, false, from, 0x200)), {{0, 4}, {0x10, 0x50}}));
	CHECK(std::none_of(RegionMasks().begin(), RegionMasks().end(), [](const RegionMask& r) { return r.kind == RegionKind::Camera; }));
	const auto aim = RegionRow(RegionKind::CameraAim);
	CHECK(Same(Runs(Masked(aim, HashScope::Local, false, 0, 0x20)), {{0, 0x20}}));
	constexpr std::uint32_t kLens = 0xE0 - 0x10;
	const auto lens = RegionRow(RegionKind::CameraLens);
	CHECK(Same(Runs(Masked(lens, HashScope::Peers, false, 0, kLens)), {{0x40, 0x44}, {0x54, 0x58}, {0xBC, 0xCC}}));
	CHECK(Runs(Masked(lens, HashScope::Local, false, 0, kLens)).empty());
	const auto shown = RegionRow(RegionKind::ShownLens);
	CHECK(Same(Runs(Masked(shown, HashScope::Peers, false, 0, kLens)), {{0, 0x44}, {0x54, 0x58}, {0x80, 0xA0}, {0xBC, 0xCC}}));
	CHECK(Same(Runs(Masked(shown, HashScope::Local, false, 0, kLens)), {{0, 0x40}, {0x80, 0xA0}}));
}

// The Action holders' entries (HashMasks.cxx "the holders"), in the fighter's memento and the projectile's alike: the
// attack, hit and body vectors at the same distances, and in each entry only the embedded RectangleCollision (its
// vftable and world rectangle) is masked, in both scopes; every other word, the attack entry's hit count (+0x4C) and
// pending-hit flag (+0x50) among them, is hashed. No other vector masks a word in the Local scope.
void TheActionHoldersMaskOnlyTheirCollisions() {
	struct Holder {
		std::uint32_t fromAttack, elementSize;
		ByteRange collision;
	};
	constexpr Holder kHolders[] = {{0, 0x54, {0x38, 0x4C}}, {0x20C, 0x50, {0x34, 0x48}}, {0x364, 0x34, {0x20, 0x34}}};
	const struct {
		const char* row;
		std::uint32_t attack;
	} kClasses[] = {{"Chara::Detail::Actor", 0x1C94}, {"Projectile::Detail::Actor", 0x174}};
	const auto& rows = ClassMasks(*BattleAddressesFor(ExeBuild::Steam));
	std::size_t masked = 0;
	for (const ClassMask& row : rows) {
		for (const HashedVector& v : row.vectors) {
			masked += std::any_of(v.elementGroups.begin(), v.elementGroups.end(),
			                      [](const MaskGroup& g) { return g.scope == MaskScope::Both; });
		}
	}
	CHECK_EQ(masked, std::size(kClasses) * std::size(kHolders));
	for (const auto& c : kClasses) {
		const auto row = std::find_if(rows.begin(), rows.end(), [&](const ClassMask& r) { return std::strcmp(r.name, c.row) == 0; });
		CHECK(row != rows.end());
		if (row == rows.end()) continue;
		for (const Holder& h : kHolders) {
			const auto v = std::find_if(row->vectors.begin(), row->vectors.end(),
			                            [&](const HashedVector& x) { return x.offset == c.attack + h.fromAttack; });
			CHECK(v != row->vectors.end());
			if (v == row->vectors.end()) continue;
			CHECK_EQ(v->elementSize, h.elementSize);
			CHECK_EQ(v->elementGroups.size(), std::size_t{1});
			if (v->elementGroups.size() != 1) continue;
			CHECK(v->elementGroups[0].scope == MaskScope::Both);
			CHECK(Same(Runs(Masked(v->elementGroups, HashScope::Peers, false, 0, h.elementSize)), {h.collision}));
		}
	}
}

// Every category list of the three holders (HashMasks.cxx Holder: 6 attack lists, 12 hit lists, 1 body list, each a
// std::vector of pointers to its holder's entries) is read in one process and counted between peers, whatever a
// fighter's moves put in it: read by value, one heap address in a list Steve's moves fill ended matches between two
// healthy machines (2026-12-04).
void EveryHolderListCountsBetweenPeers() {
	struct Lists {
		std::uint32_t fromAttack, count;
	};
	constexpr Lists kLists[] = {{0x98, 6}, {0x20C + 0x94, 12}, {0x364 + 0x10, 1}};
	const auto& rows = ClassMasks(*BattleAddressesFor(ExeBuild::Steam));
	for (const auto& [name, attack] : {std::pair{"Chara::Detail::Actor", 0x1C94u}, std::pair{"Projectile::Detail::Actor", 0x174u}}) {
		const auto row = std::find_if(rows.begin(), rows.end(), [&](const ClassMask& r) { return std::strcmp(r.name, name) == 0; });
		CHECK(row != rows.end());
		if (row == rows.end()) continue;
		for (const Lists& l : kLists) {
			for (std::uint32_t i = 0; i < l.count; ++i) {
				const std::uint32_t at = attack + l.fromAttack + 0x10 * i;
				const auto v = std::find_if(row->vectors.begin(), row->vectors.end(), [&](const HashedVector& x) { return x.offset == at; });
				CHECK(v != row->vectors.end());
				if (v == row->vectors.end()) continue;
				CHECK_EQ(v->elementSize, 4u);
				CHECK(Same(Runs(Masked(v->elementGroups, HashScope::Peers, false, 0, 4)), {{0, 4}}));
			}
		}
	}
}

// Every vector's element groups: each says why and covers whole words inside one element, the scopes differ exactly by
// the PeersOnly groups, and a vector of heap pointers masks its elements between peers only.
void EveryVectorsElementGroupsHold() {
	for (const ClassMask& row : ClassMasks(*BattleAddressesFor(ExeBuild::Steam))) {
		for (const HashedVector& v : row.vectors) {
			if (v.elementGroups.empty()) continue;
			CHECK(v.elementSize > 0);
			CheckGroups(v.elementGroups);
			for (const MaskGroup& g : v.elementGroups) {
				CHECK(g.when == MaskWhen::Always); // an element has no facing: HashElements never applies FacesCamera
				for (const ByteRange& r : g.ranges) CHECK(r.end <= v.elementSize);
			}
			CheckScopes(v.elementGroups, 0);
			if (v.elementSize == 4) {
				CHECK(Runs(Masked(v.elementGroups, HashScope::Local, false, 0, 4)).empty());
				CHECK(Same(Runs(Masked(v.elementGroups, HashScope::Peers, false, 0, 4)), {{0, 4}}));
			}
		}
	}
}

int main() {
	TheActionHoldersMaskOnlyTheirCollisions();
	EveryVectorsElementGroupsHold();
	EveryHolderListCountsBetweenPeers();
	TheScopesDifferExactlyByThePeersOnlyGroups();
	TheCameraMasksTheDisplaysWordsAndTheAim();
	EveryGroupSaysWhyAndCoversWords();
	EveryRecordingClassHasExactlyOneRow();
	HashedPartsMergesClipsAndSkipsTheVtable();
	return 0;
}
