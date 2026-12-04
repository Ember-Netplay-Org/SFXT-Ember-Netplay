// The main menu's LIVE Battle item (src/game/MainMenuItems.hxx) over a fake item jump table: a slot of a HookSet, verified
// against the game's case, that changes entry 2 only and comes out with the set.

#include "game/MainMenuItems.hxx"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

bool TakeEveryItem(int) { return true; }

void RoutesEntryTwoOnly() {
	// A fake image: the table at VA 0x400100, eleven cases each pointing somewhere of its own; entry 2 is the game's case
	// for LIVE Battle, at VA 0x400080.
	alignas(16) static std::array<std::uintptr_t, 0x100> image{};
	constexpr std::size_t tableAt = 0x100 / sizeof(std::uintptr_t);
	const auto at = [](std::uintptr_t va) { return reinterpret_cast<std::uintptr_t>(Resolve(va, image.data())); };
	for (std::size_t i = 0; i < 11; ++i) image[tableAt + i] = 0x1000 + i;
	image[tableAt + kLiveBattleItem] = at(0x400080);
	const std::array<std::uintptr_t, 0x100> before = image;
	const PortAddresses::LiveBattle table{Code{0x400100, {}}, Code{0x400080, {}}, Code{0x400040, {}}, 0x1DC};
	{
		HookSet hooks;
		RouteLiveBattleItem(hooks, table, &TakeEveryItem, image.data());
		CHECK(static_cast<bool>(hooks.Commit()));
		CHECK(image[tableAt + kLiveBattleItem] != before[tableAt + kLiveBattleItem]);
		for (std::size_t i = 0; i < image.size(); ++i)
			if (i != tableAt + kLiveBattleItem) CHECK_EQ(image[i], before[i]);
	}
	CHECK(image == before); // the set's end puts the game's case back
	// An entry that is not the game's case (another build, or something else routed it): nothing changes.
	image[tableAt + kLiveBattleItem] = 0x2000;
	HookSet hooks;
	RouteLiveBattleItem(hooks, table, &TakeEveryItem, image.data());
	const HookResult refused = hooks.Commit();
	CHECK(refused.status == HookStatus::TargetMismatch);
	CHECK_EQ(refused.hook, std::string("liveBattle.cases"));
	CHECK_EQ(image[tableAt + kLiveBattleItem], std::uintptr_t{0x2000});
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
