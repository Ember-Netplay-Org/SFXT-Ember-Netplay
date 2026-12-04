#pragma once

// SFxT's own ranks for Ember's rating bands: the game's Battle Class, ten classes from D to Grand Master
// (docs/design/EMBER_RANKS.md). The bridge rates SFxT Ember's public games in a pool of their own (game key "sfxt") and
// sends each player's band, 1 to ember::RankingClassCount; SFxT Ember names and draws band n as the game's class n, as
// SFV Ember draws its bands as SFV's leagues. The order is the game's own: the player-record menu's class table
// (CLASS_D, CLASS_DP, ... CLASS_M, CLASS_GM; Steam 0x8F5D20), indexed by the class the record holds.
//
// The emblems are the game's art, read at run time from the player's own game folder (sfxt::game::GameFolder) and
// never shipped: the ten entries of art::files::kClassEmblems (SfxtPortraits.hxx), 64x64 DXT1 each. The letter classes'
// names are the game's tokens (its own text has no word for them, the emblems carry the letter); Master and Grand
// Master are words, named from the shared catalog (class.master, class.grand_master) so they read in the player's
// language.
//
// The PC benchmark grade (OptionData +0xD4, $SYSTEM/SystemCRank, "computer rank" A to E) is not a rank: it is a
// hardware label and is never shown as one.

#include "common/ProductIdentity.hxx"

#include <string_view>

namespace sfxte::ranks {

// Band n (1 to 10) is kBattleClasses[n - 1].
inline constexpr ember::RankingClass kBattleClasses[ember::RankingClassCount] = {
	{"class_icon_d.dds", "D", nullptr},
	{"class_icon_dplus.dds", "D+", nullptr},
	{"class_icon_c.dds", "C", nullptr},
	{"class_icon_cplus.dds", "C+", nullptr},
	{"class_icon_b.dds", "B", nullptr},
	{"class_icon_bplus.dds", "B+", nullptr},
	{"class_icon_a.dds", "A", nullptr},
	{"class_icon_aplus.dds", "A+", nullptr},
	{"class_icon_master.dds", nullptr, "class.master"},
	{"class_icon_gm.dds", nullptr, "class.grand_master"},
};

// The class (0 to 9) whose emblem is the archive entry `entry`; -1 for an entry that is none of them.
constexpr int ClassOfEmblem(std::string_view entry)
{
	for (int index = 0; index < ember::RankingClassCount; ++index)
		if (entry == kBattleClasses[index].emblem) return index;
	return -1;
}

} // namespace sfxte::ranks
