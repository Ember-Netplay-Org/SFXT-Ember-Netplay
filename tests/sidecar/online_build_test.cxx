// OnlineBuild's rows, field by name (review F-NAT-6). kOnlineBuilds is a positional aggregate of 17 addresses per row:
// a column added in the wrong place shifts every value after it and still compiles. Each value below is the one
// OnlineBuild.cxx's verification notes (and ADDRESSES.md) give for that field, so a shifted row fails here.
#include <cstdio>

#include "OnlineBuild.hxx"
#include "test_support.hxx"

using namespace sfxt;

namespace {

// A new column fails this first: add it to both rows below with its verified value.
static_assert(sizeof(OnlineBuild) == sizeof(const char*) + 17 * sizeof(uintptr_t) + sizeof(const guests::Sites*),
              "OnlineBuild gained a column");

void CommunityRow() {
	const OnlineBuild* b = FindOnlineBuild("Community Fix v1.1");
	CHECK(b != nullptr);
	// SC1 boot patches.
	CHECK_EQ(b->multiInstanceCmp, uintptr_t{0x56C654});
	CHECK_EQ(b->multiInstanceJump, uintptr_t{0x56C659});
	CHECK_EQ(b->saveXuidPush, uintptr_t{0x7F92F9});
	// FB.
	CHECK_EQ(b->titlePressWait, uintptr_t{0x9F7870});
	CHECK_EQ(b->fastBootCountdown, uintptr_t{0x9F80DF});
	CHECK_EQ(b->dialogOpen, uintptr_t{0x9E03A0});
	CHECK_EQ(b->padDevices, uintptr_t{0x7C9A40});
	CHECK_EQ(b->padAssign, uintptr_t{0x7A5420});
	// UNLOCK.
	CHECK_EQ(b->mainMenuReady, uintptr_t{0x9F2A30});
	CHECK_EQ(b->spectatorRoundJump, uintptr_t{0x82309D});
	// COLOURS.
	CHECK_EQ(b->colourPalette, uintptr_t{0x620B0B});
	CHECK_EQ(b->colourTable, uintptr_t{0xF3EA58});
	CHECK_EQ(b->colourTableBound, uintptr_t{0x622D5F});
	CHECK_EQ(b->colourItemRef, uintptr_t{0x622DC9});
	CHECK_EQ(b->colourIdRef, uintptr_t{0x622D7B});
	CHECK_EQ(b->colourOfferRef, uintptr_t{0x622DA8});
	CHECK_EQ(b->colourTitleRef, uintptr_t{0x622DB4});
	// GUESTS: the sites' own table (its rows are checked by SfxtGuests); the fighter code table.
	CHECK(b->guests != nullptr);
	CHECK_EQ(b->guests->codeTable, uintptr_t{0xF84CD0});
}

void SteamRow() {
	const OnlineBuild* b = FindOnlineBuild("Steam");
	CHECK(b != nullptr);
	CHECK_EQ(b->multiInstanceCmp, uintptr_t{0x56CB04});
	CHECK_EQ(b->multiInstanceJump, uintptr_t{0x56CB09});
	CHECK_EQ(b->saveXuidPush, uintptr_t{0x7FE4F9});
	CHECK_EQ(b->titlePressWait, uintptr_t{0x9FBFD0});
	CHECK_EQ(b->fastBootCountdown, uintptr_t{0x9FC83F});
	CHECK_EQ(b->dialogOpen, uintptr_t{0x9E4C60});
	CHECK_EQ(b->padDevices, uintptr_t{0x7CE650});
	CHECK_EQ(b->padAssign, uintptr_t{0x7A5C90});
	CHECK_EQ(b->mainMenuReady, uintptr_t{0x9F7190});
	// The spectator fix and the colours: Community only, every one 0 on Steam.
	const uintptr_t notPorted[] = {b->spectatorRoundJump,
		b->colourPalette, b->colourTable, b->colourTableBound, b->colourItemRef, b->colourIdRef, b->colourOfferRef,
		b->colourTitleRef};
	for (uintptr_t v : notPorted) CHECK_EQ(v, uintptr_t{0});
	CHECK(b->guests == nullptr);
}

void UnknownBuild() {
	CHECK(FindOnlineBuild(nullptr) == nullptr);
	CHECK(FindOnlineBuild("retail 1.0") == nullptr);
}

} // namespace

int main() {
	CommunityRow();
	SteamRow();
	UnknownBuild();
	std::puts("SfxtOnlineBuildRows: ok");
	return 0;
}
