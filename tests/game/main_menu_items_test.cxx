// The main menu's LIVE Battle item (src/game/MainMenuItems.hxx) over a fake item jump table: only entry 2 changes, the
// rest of the table stays the game's, and the routing is made once.

#include "game/MainMenuItems.hxx"

#include <array>
#include <cstdint>
#include <cstdio>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

bool TakeEveryItem(int) { return true; }

void RoutesEntryTwoOnly() {
	// A fake image: the table at VA 0x400100, eleven cases each pointing somewhere of its own.
	alignas(16) static std::array<std::uintptr_t, 0x100> image{};
	constexpr std::size_t tableAt = 0x100 / sizeof(std::uintptr_t);
	for (std::size_t i = 0; i < 11; ++i) image[tableAt + i] = 0x1000 + i;
	const std::array<std::uintptr_t, 0x100> before = image;
	const PortAddresses::LiveBattle table{Code{0x400100, {}}, Code{0x400040, {}}, 0x1DC};
	CHECK(RouteLiveBattleItem(table, &TakeEveryItem, image.data()));
	CHECK(image[tableAt + kLiveBattleItem] != before[tableAt + kLiveBattleItem]);
	for (std::size_t i = 0; i < image.size(); ++i)
		if (i != tableAt + kLiveBattleItem) CHECK_EQ(image[i], before[i]);
	// Once per process: a second owner is refused and nothing changes.
	const std::uintptr_t routed = image[tableAt + kLiveBattleItem];
	CHECK(!RouteLiveBattleItem(table, &TakeEveryItem, image.data()));
	CHECK_EQ(image[tableAt + kLiveBattleItem], routed);
}

void KnowsBothBuildsTables() {
	CHECK_EQ(PortAddressesFor(ExeBuild::Community).liveBattle.cases.va + 4 * kLiveBattleItem, std::uintptr_t{0xB33C14}); // ADDRESSES.md top.jt2
	CHECK_EQ(PortAddressesFor(ExeBuild::Community).liveBattle.busyOffset, std::uint32_t{0x1DC});
	CHECK_EQ(PortAddressesFor(ExeBuild::Steam).liveBattle.busyOffset, std::uint32_t{0x1F0});
}

} // namespace

int main() {
	KnowsBothBuildsTables();
	RoutesEntryTwoOnly();
	std::puts("main_menu_items_test: ok");
	return 0;
}
