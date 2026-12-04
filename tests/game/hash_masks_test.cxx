// HashMasks (src/game/battle/HashMasks.hxx), the table itself: the two scopes differ exactly by the PeersOnly groups,
// every recording class of both exes has exactly one row and nothing else does, every group says why, and HashedParts
// leaves out exactly what the applicable groups cover.

#include <algorithm>
#include <cstring>
#include <set>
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

// The camera between peers (EMBER_DETERMINISM.md section 7): only the display's words and the actor's unwritten padding
// are masked; in one process nothing is.
void TheCameraMasksOnlyTheDisplaysWords() {
	const auto& rows = ClassMasks(*BattleAddressesFor(ExeBuild::Steam));
	const auto view = std::find_if(rows.begin(), rows.end(), [](const ClassMask& r) { return std::strcmp(r.name, "View::Director") == 0; });
	CHECK(view != rows.end());
	const std::uint32_t from = kMementoVtable.end; // a memento's vftable word is never hashed
	CHECK(Same(Runs(Masked(view->groups, HashScope::Peers, false, from, 0x200)), {{0, 4}, {0x50, 0x54}, {0x64, 0x68}}));
	CHECK(Same(Runs(Masked(view->groups, HashScope::Local, false, from, 0x200)), {{0, 4}}));
	const auto actor = RegionRow(RegionKind::Camera);
	CHECK(Same(Runs(Masked(actor, HashScope::Peers, false, 0, 0x128 - 0x74)), {{0x10, 0x1C}, {0x30, 0x3C}}));
	CHECK(Runs(Masked(actor, HashScope::Local, false, 0, 0x128 - 0x74)).empty());
	const auto lens = RegionRow(RegionKind::CameraLens);
	CHECK(Same(Runs(Masked(lens, HashScope::Peers, false, 0, 0xE0 - 0x4)), {{0x0, 0xC}, {0x4C, 0x50}, {0x60, 0x64}, {0xD0, 0xD8}}));
	CHECK(Runs(Masked(lens, HashScope::Local, false, 0, 0xE0 - 0x4)).empty());
}

int main() {
	TheScopesDifferExactlyByThePeersOnlyGroups();
	TheCameraMasksOnlyTheDisplaysWords();
	EveryGroupSaysWhyAndCoversWords();
	EveryRecordingClassHasExactlyOneRow();
	HashedPartsMergesClipsAndSkipsTheVtable();
	return 0;
}
