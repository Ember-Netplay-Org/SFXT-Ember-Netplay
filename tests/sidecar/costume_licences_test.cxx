// Every costume in the data offered in the game's menus (CostumeLicences.hxx): a fighter's word gains the menus' bit of
// each costume its data has, and nothing else; the walk reaches every fighter of a map laid out as the game's and
// refuses one that is not; the fill's row is ported to both builds.

#include "CostumeLicences.hxx"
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
	// A fighter that is not 'default' (a DLC fighter in another build's data) keeps whatever else its word says.
	CHECK_EQ(WithEveryCostume(0x0007), std::uint16_t{0x0707});
	CHECK_EQ(WithEveryCostume(0x0001), std::uint16_t{0x0101});
}

// A map of the game's layout: the head, and three fighters (the root with a left and a right child).
struct Map {
	FlagNode head{}, root{}, left{}, right{};
	CostumeFlags flags{};
	Map() {
		head.isHead = 1;
		head.parent = &root;
		head.left = &left;
		head.right = &right;
		root = {&left, &head, &right, {}, 0x0307, {}, 1, 0};
		left = {&head, &root, &head, {}, 0x0107, {}, 0, 0};
		right = {&head, &root, &head, {}, 0x0101, {}, 0, 0};
		flags = {nullptr, nullptr, &head, 3};
	}
};

void EveryFighterIsReached() {
	Map map;
	CHECK_EQ(AuthorizeEveryCostume(map.flags), 2);
	CHECK_EQ(map.root.flags, std::uint16_t{0x0707});
	CHECK_EQ(map.left.flags, std::uint16_t{0x0707});
	CHECK_EQ(map.right.flags, std::uint16_t{0x0101});
	// A second fill's hook finds nothing left to widen.
	CHECK_EQ(AuthorizeEveryCostume(map.flags), 0);
	// An empty map: the head is its own root.
	FlagNode head{};
	head.isHead = 1;
	head.parent = head.left = head.right = &head;
	CostumeFlags empty{nullptr, nullptr, &head, 0};
	CHECK_EQ(AuthorizeEveryCostume(empty), 0);
}

void AMapThatIsNotOneIsRefused() {
	{
		Map map;
		map.flags.size = 2; // more nodes than the size says
		CHECK_EQ(AuthorizeEveryCostume(map.flags), -1);
	}
	{
		Map map;
		map.right.right = nullptr; // a null link
		CHECK_EQ(AuthorizeEveryCostume(map.flags), -1);
	}
	{
		Map map;
		map.head.isHead = 0; // no head
		CHECK_EQ(AuthorizeEveryCostume(map.flags), -1);
		CHECK_EQ(map.root.flags, std::uint16_t{0x0307});
	}
	{
		Map map;
		map.flags.head = nullptr;
		CHECK_EQ(AuthorizeEveryCostume(map.flags), -1);
	}
	{
		Map map;
		map.flags.size = static_cast<std::uint32_t>(kMaxNodes + 1);
		CHECK_EQ(AuthorizeEveryCostume(map.flags), -1);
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
	AMapThatIsNotOneIsRefused();
	TheFillIsPortedToBothBuilds();
	std::puts("SfxtCostumeLicences: ok");
	return 0;
}
