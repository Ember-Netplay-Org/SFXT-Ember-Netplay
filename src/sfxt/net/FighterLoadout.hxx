// The info-only battle line of each fighter's loadout (gems and custom colours, research sfxt-gems-colours-select
// 2026-11-22): what a two-PC match needs to show that each side's saved gem set and custom colours reach the other.
// Read from the final Battle::Setting chara record (0xB0 bytes, Community fc1d9604): costume +0x04, the 10 custom
// colour words +0x28..+0x4F (0 or 1 = the costume's own, else a palette id + 2), the gems u16[5] +0x50..+0x59 (0xFFFF
// none). The gem unit (0..4) is the select slot info's +0x50, known on the sender's machine only (-1 elsewhere).
// Header-only, no Windows or game includes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace sfxt::net {

constexpr std::size_t kRecordCostume = 0x04, kRecordColours = 0x28, kRecordGems = 0x50, kLoadoutGems = 5, kLoadoutColours = 10;

struct Loadout {
	int costume = 0, unit = -1;
	std::uint16_t gems[kLoadoutGems]{};
	std::uint32_t colours[kLoadoutColours]{};
};

// The loadout fields of a chara record (`record` at least 0x5A bytes).
inline Loadout ReadLoadout(const unsigned char* record, int unit) {
	Loadout l;
	std::memcpy(&l.costume, record + kRecordCostume, 4);
	std::memcpy(l.gems, record + kRecordGems, sizeof l.gems);
	std::memcpy(l.colours, record + kRecordColours, sizeof l.colours);
	l.unit = unit;
	return l;
}

// `battle: fighter N chara CODE costume C gem unit U gems [a,b,c,d,e] colours [w0,...,w9]`; an empty gem is `-`, an
// unknown unit `?`.
inline std::string LoadoutLine(int fighter, const char* code, const Loadout& l) {
	std::string line = "battle: fighter " + std::to_string(fighter) + " chara " + (code && *code ? code : "?") + " costume " +
	                   std::to_string(l.costume) + " gem unit " + (l.unit >= 0 ? std::to_string(l.unit) : std::string("?")) + " gems [";
	for (std::size_t i = 0; i < kLoadoutGems; ++i)
		line += (i ? "," : "") + (l.gems[i] == 0xFFFF ? std::string("-") : std::to_string(l.gems[i]));
	line += "] colours [";
	for (std::size_t i = 0; i < kLoadoutColours; ++i) line += (i ? "," : "") + std::to_string(l.colours[i]);
	return line + "]";
}

} // namespace sfxt::net
