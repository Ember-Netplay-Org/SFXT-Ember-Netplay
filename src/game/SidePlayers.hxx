#pragma once

// Who plays a battle and how (docs/design/EMBER_2V2.md section 1): how many humans play each side, and what that makes
// of the battle's input slots. One human a side plays the team's point and partner and tags between them (every 1v1):
// two input slots, slot s is side s. Two humans a side each play one fighter of the team: four input slots, slot k is
// player record k and chara k, in the order side 0's point, side 0's partner, side 1's point, side 1's partner. The one
// owner of that layout. Header only. Includes: the C++ library alone.

namespace sfxt::game {

enum class SidePlayers { One, Two };

// A battle's lineup. Singles: one human a side (every 1v1). Two humans a side, each playing one fighter of their side's
// team: Scramble, all four fighters on screen at once (the game's Scramble: the Setting's +0x18, S 0x9A9330 rules[6]),
// or Tag, one fighter a side on screen and each human tagging their own fighter in (the game's tag battle with four
// player records and +0x18 clear, as its online pair play builds it, S 0xA9EA60).
enum class Lineup { Singles, Scramble, Tag };

// The lineup's word in logs.
constexpr const char* Name(Lineup lineup) {
	return lineup == Lineup::Scramble ? "scramble" : lineup == Lineup::Tag ? "tag" : "singles";
}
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
constexpr int SlotsOf(Lineup lineup) {
	return SlotsOf(SidePlayersOf(lineup));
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
