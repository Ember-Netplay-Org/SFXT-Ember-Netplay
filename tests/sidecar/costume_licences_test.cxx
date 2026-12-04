// Every costume in the data offered in the game's menus (CostumeLicences.hxx): a fighter's word gains the menus' bit of
// each costume its data has, and nothing else; every fighter of a map laid out as the game's is reached, through the
// process's reader as the hook reads it; a map that does not read as one is left untouched; the fill's row is ported to
// both builds.
#include <cstring>

#include "CostumeLicences.hxx"
#include "game/MemoryReader.hxx"
#include "game/PortAddresses.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::costumes;

namespace {

void TheWordGainsWhatTheDataHas() {
	// Three costumes in the data, Original offered ('default'): Swap and Alternate offered too.
	CHECK_EQ(WithEveryCostume(0x0107), std::uint16_t{0x0707});
	// Swap licensed already: Alternate joins it.
	CHECK_EQ(WithEveryCostume(0x0307), std::uint16_t{0x0707});
	// A guest's one costume: nothing to add.
	CHECK_EQ(WithEveryCostume(0x0101), std::uint16_t{0x0101});
	// A fighter that is not 'default' keeps whatever else its word says.
	CHECK_EQ(WithEveryCostume(0x0007), std::uint16_t{0x0707});
	CHECK_EQ(WithEveryCostume(0x0001), std::uint16_t{0x0101});
}

// A map laid out as the game's (MemoryReader.hxx msvc, CostumeLicences.hxx): the flags object, the head and three
// fighters, the root with a left and a right child, in this process's memory.
struct Map {
	alignas(4) std::uint8_t flags[0x10]{}, head[0x30]{}, root[0x30]{}, left[0x30]{}, right[0x30]{};
	static void Put(std::uint8_t* at, std::size_t offset, std::uint32_t value) { std::memcpy(at + offset, &value, 4); }
	static std::uint32_t Address(const std::uint8_t* node) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(node)); }
	static void Link(std::uint8_t* node, const std::uint8_t* l, const std::uint8_t* parent, const std::uint8_t* r) {
		Put(node, game::msvc::kNodeLeft, Address(l));
		Put(node, game::msvc::kNodeParent, Address(parent));
		Put(node, game::msvc::kNodeRight, Address(r));
	}
	static void Word(std::uint8_t* node, std::uint16_t word) { std::memcpy(node + kNodeFlags, &word, 2); }
	static std::uint16_t WordOf(const std::uint8_t* node) {
		std::uint16_t word;
		std::memcpy(&word, node + kNodeFlags, 2);
		return word;
	}
	Map() {
		head[kNodeIsNil] = 1;
		Link(head, left, root, right);
		Link(root, left, head, right);
		Link(left, head, root, head);
		Link(right, head, root, head);
		Word(root, 0x0307);
		Word(left, 0x0107);
		Word(right, 0x0101);
		Put(flags, kFlagsHead, Address(head));
		Put(flags, kFlagsSize, 3);
	}
	std::optional<int> Authorize() const { return AuthorizeEveryCostume(game::ProcessMemory(), reinterpret_cast<std::uintptr_t>(flags)); }
	bool Untouched() const { return WordOf(root) == 0x0307 && WordOf(left) == 0x0107 && WordOf(right) == 0x0101; }
};

void EveryFighterIsReached() {
	Map map;
	CHECK(map.Authorize() == std::optional<int>(2));
	CHECK_EQ(Map::WordOf(map.root), std::uint16_t{0x0707});
	CHECK_EQ(Map::WordOf(map.left), std::uint16_t{0x0707});
	CHECK_EQ(Map::WordOf(map.right), std::uint16_t{0x0101});
	// The next fill's hook finds nothing left to widen.
	CHECK(map.Authorize() == std::optional<int>(0));
	// An empty map: the head is its own root.
	Map empty;
	Map::Link(empty.head, empty.head, empty.head, empty.head);
	Map::Put(empty.flags, kFlagsSize, 0);
	CHECK(empty.Authorize() == std::optional<int>(0));
}

void AMapThatDoesNotReadAsOneIsLeftUntouched() {
	{
		Map map;
		Map::Put(map.flags, kFlagsSize, 2); // more nodes than the size says
		CHECK(!map.Authorize());
		CHECK(map.Untouched());
	}
	{
		Map map;
		Map::Put(map.right, game::msvc::kNodeRight, 0); // a null link, reached after the root and one child
		CHECK(!map.Authorize());
		CHECK(map.Untouched());
	}
	{
		Map map;
		Map::Put(map.flags, kFlagsHead, 0); // no head
		CHECK(!map.Authorize());
		CHECK(map.Untouched());
	}
	{
		Map map;
		Map::Link(map.left, map.root, map.root, map.head); // a loop back to the root: more nodes than kMaxNodes
		Map::Put(map.flags, kFlagsSize, static_cast<std::uint32_t>(kMaxNodes));
		CHECK(!map.Authorize());
		CHECK(map.Untouched());
	}
	{
		Map map;
		Map::Put(map.flags, kFlagsSize, static_cast<std::uint32_t>(kMaxNodes + 1));
		CHECK(!map.Authorize());
		CHECK(map.Untouched());
	}
}

void TheFillIsPortedToBothBuilds() {
	CHECK_EQ(game::PortAddressesFor(game::ExeBuild::Community).costumes.authorizedFill.va, std::uintptr_t{0x7DFAD0});
	CHECK_EQ(game::PortAddressesFor(game::ExeBuild::Steam).costumes.authorizedFill.va, std::uintptr_t{0x7E4710});
}

} // namespace

int main() {
	TheWordGainsWhatTheDataHas();
	EveryFighterIsReached();
	AMapThatDoesNotReadAsOneIsLeftUntouched();
	TheFillIsPortedToBothBuilds();
	std::puts("SfxtCostumeLicences: ok");
	return 0;
}
