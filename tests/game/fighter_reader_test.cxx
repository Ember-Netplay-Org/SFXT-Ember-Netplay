// A move's hitbox timeline read from its action script (src/game/FighterReader.hxx, ReadActionScript), on a script laid
// out as the game's interpreter reads it (S 0x809710): the header, the command groups, an attack-box group's frame ranges
// and records, a record of kind 4 (no attack) left out, other groups skipped, and a script whose groups do not fit refused.

#include "game/FighterReader.hxx"

#include <cstdio>
#include <cstring>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

template <class T> void Put(std::vector<std::uint8_t>& bytes, std::size_t at, T value) {
	std::memcpy(bytes.data() + at, &value, sizeof value);
}

// A script with a hurtbox group (type 8) and an attack-box group of three commands: [4,7) kind 0, [2,3) kind 4, [9,11) kind 1.
std::vector<std::uint8_t> Script() {
	std::vector<std::uint8_t> bytes(0x200, 0);
	Put<std::int16_t>(bytes, 0, 4);
	Put<std::int16_t>(bytes, 2, 7);
	Put<std::int16_t>(bytes, 4, 20); // interrupt
	Put<std::int16_t>(bytes, 6, 28); // total
	Put<std::int32_t>(bytes, 0x18, 2);
	Put<std::int32_t>(bytes, 0x1C, 0x40);
	// Group 0 at 0x40: hurtboxes, one command.
	Put<std::int8_t>(bytes, 0x40, 8);
	Put<std::int16_t>(bytes, 0x42, 1);
	Put<std::int32_t>(bytes, 0x44, 0x20);
	Put<std::int32_t>(bytes, 0x48, 0x30);
	// Group 1 at 0x4C: attack boxes; ranges at 0x80, records at 0xA0.
	Put<std::int8_t>(bytes, 0x4C, 7);
	Put<std::int16_t>(bytes, 0x4E, 3);
	Put<std::int32_t>(bytes, 0x50, 0x80 - 0x4C);
	Put<std::int32_t>(bytes, 0x54, 0xA0 - 0x4C);
	const std::int16_t ranges[] = {4, 7, 2, 3, 9, 11};
	std::memcpy(bytes.data() + 0x80, ranges, sizeof ranges);
	Put<std::int8_t>(bytes, 0xA0 + kAttackKind, 0);
	Put<std::int8_t>(bytes, 0xA0 + kAttackRecordBytes + kAttackKind, kNoAttackKind);
	Put<std::int8_t>(bytes, 0xA0 + 2 * kAttackRecordBytes + kAttackKind, 1);
	return bytes;
}

void TheAttackBoxesAreTheTimeline() {
	const std::vector<std::uint8_t> bytes = Script();
	const std::optional<ActionScript> read = ReadActionScript(bytes.data(), bytes.size());
	CHECK(read.has_value());
	CHECK(read->interrupt == 20 && read->total == 28);
	CHECK(read->attacks.size() == 2);
	CHECK(read->attacks[0] == (ActionWindow{4, 7}));
	CHECK(read->attacks[1] == (ActionWindow{9, 11}));
	// The viewer's boxes: every attack record (kind 4 too), with its kind; the hurtbox command has no frames here.
	CHECK(read->boxes.size() == 3);
	CHECK(read->boxes[1].kind == kNoAttackKind && read->boxes[1].attack);
	CHECK(read->boxes[2].frames == (ActionWindow{9, 11}));
}

void AScriptWithoutGroupsHasNoBoxes() {
	std::vector<std::uint8_t> bytes(0x40, 0);
	Put<std::int16_t>(bytes, 6, 12);
	const std::optional<ActionScript> read = ReadActionScript(bytes.data(), bytes.size());
	CHECK(read && read->attacks.empty() && read->total == 12);
}

void GroupsThatDoNotFitAreRefused() {
	std::vector<std::uint8_t> bytes = Script();
	CHECK(!ReadActionScript(bytes.data(), 0x90)); // the records lie past the end
	Put<std::int32_t>(bytes, 0x18, 1000);
	CHECK(!ReadActionScript(bytes.data(), bytes.size()));
	CHECK(!ReadActionScript(nullptr, 0x100));
}

// A chara index is side * 2 + member; a projectile never handed out has -1 as its owner.
void AProjectilesOwnerIsACharaIndex() {
	CHECK(SideOfCharaIndex(0) == std::optional<std::uint8_t>(0));
	CHECK(SideOfCharaIndex(1) == std::optional<std::uint8_t>(0));
	CHECK(SideOfCharaIndex(2) == std::optional<std::uint8_t>(1));
	CHECK(SideOfCharaIndex(3) == std::optional<std::uint8_t>(1));
	CHECK(!SideOfCharaIndex(4));
	CHECK(!SideOfCharaIndex(~0u));
}

} // namespace

int main() {
	TheAttackBoxesAreTheTimeline();
	AScriptWithoutGroupsHasNoBoxes();
	GroupsThatDoNotFitAreRefused();
	AProjectilesOwnerIsACharaIndex();
	std::puts("fighter_reader_test: ok");
	return 0;
}
