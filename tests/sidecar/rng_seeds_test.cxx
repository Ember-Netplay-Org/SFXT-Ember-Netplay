// net/RngSeeds.hxx: a saved seed is written back only where an EmRandom still holds it; the P-CDY9 case (a "seed" that
// became a sound queue's map slot) is left alone.
#include "net/RngSeeds.hxx"
#include "test_support.hxx"

#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace sfxt::net;

int main() {
	constexpr std::uint32_t kEmRandom = 0x0104FF54; // Community fc1d9604 at its usual base (the dump's fighters)
	std::uint32_t fighter[2] = {kEmRandom, 0x11111111};
	std::uint32_t map[16] = {};
	map[10] = 0x13ECF390; // a block pointer, the word before the bad slot
	map[11] = 0;          // the slot the next push fills
	std::uint32_t stale;
	std::memcpy(&stale, "1.dl", 4);
	const std::vector<SavedSeed> saved = {{&fighter[1], 0x882719FE}, {&map[11], stale}};
	CHECK(IsSeed(&fighter[1], kEmRandom));
	CHECK(!IsSeed(&map[11], kEmRandom));
	CHECK_EQ(RestoreSeeds(saved, kEmRandom), std::size_t{1});
	CHECK_EQ(fighter[1], 0x882719FEu);
	CHECK_EQ(map[11], 0u);
	CHECK_EQ(map[10], 0x13ECF390u);
	std::puts("SfxtRngSeeds: ok");
	return 0;
}
