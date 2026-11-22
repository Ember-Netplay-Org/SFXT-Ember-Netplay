// The battle loadout line (net/FighterLoadout.hxx): the record's fields at their offsets, empty gems and an unknown
// unit spelled out.
#include "net/FighterLoadout.hxx"
#include "test_support.hxx"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using namespace sfxt::net;

int main() {
	unsigned char record[0xB0] = {};
	const int costume = 2;
	std::memcpy(record + 0x04, &costume, 4);
	const std::uint16_t gems[5] = {12, 343, 500, 0xFFFF, 0xFFFF};
	std::memcpy(record + 0x50, gems, sizeof gems);
	const std::uint32_t colours[10] = {0, 1, 14, 2, 65, 0, 0, 0, 0, 3};
	std::memcpy(record + 0x28, colours, sizeof colours);
	CHECK_EQ(LoadoutLine(1, "CDY", ReadLoadout(record, 3)),
	         std::string("battle: fighter 1 chara CDY costume 2 gem unit 3 gems [12,343,500,-,-] colours [0,1,14,2,65,0,0,0,0,3]"));
	CHECK_EQ(LoadoutLine(0, "", ReadLoadout(record, -1)).substr(0, 47), std::string("battle: fighter 0 chara ? costume 2 gem unit ? "));
	CHECK(kRecordGems + 2 * kLoadoutGems <= 0x5A && kRecordColours + 4 * kLoadoutColours == kRecordGems);
	std::puts("SfxtFighterLoadout: ok");
	return 0;
}
