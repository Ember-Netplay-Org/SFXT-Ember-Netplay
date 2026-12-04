// The player's custom colours read from the game's loaded save (src/game/CustomizeData): CharaCustomizeData's map of
// fighter codes to 3 x 3 x 10 palette ids, laid out in fake memory as the exe lays it out (MSVC's red-black tree, its
// head node, the keys' in-place and heap strings); a fighter the save lacks, an id the save cannot hold, a broken tree
// and unreadable memory; and the palette's ids and colours.

#include "game/CustomizeData.hxx"

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::game;
using namespace sfxt::game::customize;
using namespace sfxt::game::msvc;

namespace {

class FakeMemory final : public MemoryReader {
public:
	std::uint8_t* Make(std::uintptr_t address, std::size_t size) {
		regions_[address].assign(size, 0);
		return regions_[address].data();
	}
	bool Read(std::uintptr_t address, void* out, std::size_t size) const override {
		for (const auto& [base, bytes] : regions_)
			if (address >= base && address + size <= base + bytes.size()) {
				std::memcpy(out, bytes.data() + (address - base), size);
				return true;
			}
		return false;
	}

private:
	std::map<std::uintptr_t, std::vector<std::uint8_t>> regions_;
};

void Put32(std::uint8_t* at, std::uint32_t value) {
	std::memcpy(at, &value, 4);
}

constexpr std::uintptr_t kData = 0x10000, kHead = 0x20000, kHeapText = 0x30000;
constexpr std::size_t kNodeBytes = kNodeIsNil + 8;

// A node of the map at `address`: its links, its key (in place, or on the heap as a string that once grew past 15
// characters keeps it) and its 360 bytes, each id `seed + costume * 30 + slot * 10 + cluster` within the save's bound.
void Node(FakeMemory& memory, std::uintptr_t address, const char* key, std::uintptr_t left, std::uintptr_t right, int seed,
	bool onHeap = false) {
	std::uint8_t* node = memory.Make(address, kNodeBytes);
	Put32(node + kNodeLeft, static_cast<std::uint32_t>(left));
	Put32(node + kNodeParent, static_cast<std::uint32_t>(kHead));
	Put32(node + kNodeRight, static_cast<std::uint32_t>(right));
	const std::size_t length = std::strlen(key);
	if (!onHeap) {
		std::memcpy(node + kNodeKey, key, length);
		Put32(node + kNodeKey + kStringCapacity, 15);
	} else {
		std::uint8_t* text = memory.Make(kHeapText, length + 1);
		std::memcpy(text, key, length);
		Put32(node + kNodeKey, static_cast<std::uint32_t>(kHeapText));
		Put32(node + kNodeKey + kStringCapacity, 31);
	}
	Put32(node + kNodeKey + kStringSize, static_cast<std::uint32_t>(length));
	for (int i = 0; i < kSaveCostumes * kSaveSlots * static_cast<int>(kPaletteClusters); ++i)
		Put32(node + kNodeRecord + 4 * static_cast<std::size_t>(i), static_cast<std::uint32_t>((seed + i) % (kMaxPaletteId + 1)));
}

// CNL < KEN < RYU: KEN at the root.
FakeMemory Save() {
	FakeMemory memory;
	Put32(memory.Make(kData, 0x40) + kMapHead, static_cast<std::uint32_t>(kHead));
	std::uint8_t* head = memory.Make(kHead, kNodeBytes);
	head[kNodeIsNil] = 1;
	Put32(head + kNodeParent, 0x21000);
	Node(memory, 0x21000, "KEN", 0x22000, 0x23000, 1);
	Node(memory, 0x22000, "CNL", kHead, kHead, 2);
	Node(memory, 0x23000, "RYU", kHead, kHead, 3);
	return memory;
}

void EveryFightersRecordIsFound() {
	const FakeMemory memory = Save();
	for (const auto& [code, seed] : std::vector<std::pair<const char*, int>>{{"KEN", 1}, {"CNL", 2}, {"RYU", 3}}) {
		const SaveRead read = ReadFighterPalettes(memory, kData, code);
		CHECK(read.palettes.has_value());
		// [costume][slot][cluster] in the save's order: costume 2, slot 1, cluster 9 is the 79th id.
		CHECK_EQ(int((*read.palettes)[0][0][0]), seed);
		CHECK_EQ(int((*read.palettes)[2][1][9]), (seed + 2 * 30 + 1 * 10 + 9) % 64);
	}
	const SaveRead missing = ReadFighterPalettes(memory, kData, "ZZZ");
	CHECK(!missing.palettes && missing.error == SaveReadError::NoFighter);
	const SaveRead first = ReadFighterPalettes(memory, kData, "ABL"); // left of everything
	CHECK(!first.palettes && first.error == SaveReadError::NoFighter);
}

void AKeyOnTheHeapIsReadThroughItsPointer() {
	FakeMemory memory = Save();
	Node(memory, 0x23000, "RYU", kHead, kHead, 5, true);
	const SaveRead read = ReadFighterPalettes(memory, kData, "RYU");
	CHECK(read.palettes && (*read.palettes)[0][0][0] == 5);
	CHECK(ReadFighterPalettes(memory, kData, "KEN").palettes);
}

void ABrokenTreeOrUnreadableMemoryIsNoRecord() {
	FakeMemory memory = Save();
	// A node whose left link is itself: the walk is bounded.
	Node(memory, 0x22000, "CNL", 0x22000, 0x22000, 2);
	const SaveRead looped = ReadFighterPalettes(memory, kData, "BLR");
	CHECK(!looped.palettes && looped.error == SaveReadError::Unreadable);
	CHECK(!ReadFighterPalettes(memory, 0, "KEN").palettes);
	CHECK(!ReadFighterPalettes(memory, 0x99000, "KEN").palettes);
	// A root pointing nowhere.
	FakeMemory lost;
	Put32(lost.Make(kData, 0x40) + kMapHead, static_cast<std::uint32_t>(kHead));
	Put32(lost.Make(kHead, kNodeBytes) + kNodeParent, 0x55000);
	CHECK(ReadFighterPalettes(lost, kData, "KEN").error == SaveReadError::Unreadable);
}

void AnIdBeyondTheSavesBoundIsRefused() {
	FakeMemory memory = Save();
	std::uint8_t* ryu = memory.Make(0x23000, kNodeBytes);
	Node(memory, 0x23000, "RYU", kHead, kHead, 3);
	Put32(ryu + kNodeRecord + 4 * 17, kMaxPaletteId + 1);
	const SaveRead read = ReadFighterPalettes(memory, kData, "RYU");
	CHECK(!read.palettes && read.error == SaveReadError::BadValue);
	Put32(ryu + kNodeRecord + 4 * 17, 0xFFFFFFFFu); // -1
	CHECK(ReadFighterPalettes(memory, kData, "RYU").error == SaveReadError::BadValue);
}

void ThePalettesIdsAndColours() {
	CHECK(!PaletteEntryOf(0));
	CHECK(!PaletteEntryOf(1));
	CHECK(PaletteEntryOf(2) == std::size_t(0));
	CHECK(PaletteEntryOf(63) == std::size_t(61));
	CHECK(!PaletteEntryOf(64));
	float rgba[kPaletteEntries][4] = {};
	rgba[0][0] = 1.f;
	rgba[0][3] = 1.f;
	rgba[1][1] = 0.5f;
	rgba[1][3] = 1.f;
	rgba[2][2] = 2.f; // out of range: clamped
	rgba[2][3] = 1.f;
	const auto palette = PaletteFromFloats(rgba);
	CHECK(palette[0].r == 255 && palette[0].g == 0 && !palette[0].blank);
	CHECK(palette[1].g == 128);
	CHECK(palette[2].b == 255);
	CHECK(palette[3].blank);
}

} // namespace

int main() {
	EveryFightersRecordIsFound();
	AKeyOnTheHeapIsReadThroughItsPointer();
	ABrokenTreeOrUnreadableMemoryIsNoRecord();
	AnIdBeyondTheSavesBoundIsRefused();
	ThePalettesIdsAndColours();
	std::puts("customize_data_test: ok");
	return 0;
}
