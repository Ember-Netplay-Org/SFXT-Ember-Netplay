#pragma once

// Who plays a battle and how (docs/design/EMBER_2V2.md section 1): how many humans play each side, and what that makes
// of the battle's input slots. One human a side plays the team's point and partner and tags between them (every 1v1):
// two input slots, slot s is side s. Two humans a side each play one fighter of the team: four input slots, slot k is
// player record k and chara k, in the order side 0's point, side 0's partner, side 1's point, side 1's partner. The one
// owner of that layout. Header only. Includes: the C++ library alone.

#include <optional>
#include <string_view>

namespace sfxt::game {

enum class SidePlayers { One, Two };

// A battle's lineup. Singles: one human a side (every 1v1). Two humans a side, each playing one fighter of their side's
// team: Scramble, all four fighters on screen at once (the game's Scramble: the Setting's +0x18, S 0x9A9330 rules[6]),
// or Tag, one fighter a side on screen and each human tagging their own fighter in (the game's tag battle with four
// player records and +0x18 clear, as its online pair play builds it, S 0xA9EA60).
enum class Lineup { Singles, Scramble, Tag };

// The lineup's word, in logs and in the developer switches that choose one (PairLineupOfWord).
constexpr const char* Name(Lineup lineup) {
	switch (lineup) {
	case Lineup::Singles: return "singles";
	case Lineup::Scramble: return "scramble";
	case Lineup::Tag: return "tag";
	}
	return "?";
}
// The developer switches' word for two humans a side (SFXT_FORCE_PAIRS, SFXT_DEV_TEAMS): Name's "scramble" or "tag",
// with "1" and "pairs" kept as the older words for Scramble. None for any other word.
constexpr std::optional<Lineup> PairLineupOfWord(std::string_view word) {
	if (word == Name(Lineup::Scramble) || word == "1" || word == "pairs") return Lineup::Scramble;
	if (word == Name(Lineup::Tag)) return Lineup::Tag;
	return std::nullopt;
}
// The slot layout of a lineup: Scramble and Tag both seat two humans a side.
constexpr SidePlayers SidePlayersOf(Lineup lineup) {
	return lineup == Lineup::Singles ? SidePlayers::One : SidePlayers::Two;
}

// The battle's input slots: one per player record.
constexpr int SlotsOf(SidePlayers players) {
	return players == SidePlayers::Two ? 4 : 2;
}
// The side players of a battle with `slots` input slots (one per playing machine): two humans a side at four.
constexpr SidePlayers SidePlayersOfSlots(int slots) {
	return slots == SlotsOf(SidePlayers::Two) ? SidePlayers::Two : SidePlayers::One;
}
// The side a slot plays.
constexpr int SideOfSlot(SidePlayers players, int slot) {
	return players == SidePlayers::Two ? slot / 2 : slot;
}
// The slot of the other side in the same place (side 0's point faces side 1's point): the mirror a symmetric bot plays.
constexpr int AcrossSlot(SidePlayers players, int slot) {
	const int perSide = SlotsOf(players) / 2;
	return slot < perSide ? slot + perSide : slot - perSide;
}

} // namespace sfxt::game
