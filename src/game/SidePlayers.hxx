#pragma once

// Who plays a battle and how (docs/design/EMBER_2V2.md section 1): how many humans play each side, and what that makes
// of the battle's input slots. One human a side plays the team's point and partner and tags between them (every 1v1):
// two input slots, slot s is side s. Two humans a side each play one fighter of the team: four input slots, slot k is
// player record k and chara k, in the order side 0's point, side 0's partner, side 1's point, side 1's partner. The one
// owner of that layout and of every lineup's typed specification. Header only. Includes: the C++ library alone.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sfxt::game {

// Native pad topology, independent of how many machines own the pads. In TwoLeft the third pad can be neutral.
enum class SidePlayers { One, Two, TwoLeft };

inline constexpr int kMaxSlots = 4;
inline constexpr std::uint8_t kNoSlot = 0xFF;

// The native player records of a side layout, and how many of them side 0 (left) owns, at its SidePlayers index.
struct SideLayout {
	SidePlayers players = SidePlayers::One;
	int slots = 0;
	int leftSlots = 0;
};
inline constexpr std::array<SideLayout, 3> kSideLayouts{{
	{SidePlayers::One, 2, 1},
	{SidePlayers::Two, 4, 2},
	{SidePlayers::TwoLeft, 3, 2},
}};
namespace detail {
constexpr bool ValidSideLayouts() {
	for (std::size_t i = 0; i < kSideLayouts.size(); ++i)
		if (static_cast<std::size_t>(kSideLayouts[i].players) != i) return false;
	return true;
}
} // namespace detail
static_assert(detail::ValidSideLayouts(), "every SideLayout sits at its SidePlayers index");

constexpr const SideLayout& LayoutOf(SidePlayers players) {
	return kSideLayouts[static_cast<std::size_t>(players)];
}
// The battle's native input slots: one per player record.
constexpr int SlotsOf(SidePlayers players) { return LayoutOf(players).slots; }
// The native input slots on side 0 (left).
constexpr int LeftSlotsOf(SidePlayers players) { return LayoutOf(players).leftSlots; }
// The side a slot plays: record 0/1 left (point, partner), record 2 the right solo / dummy; in four records 0,1 left
// and 2,3 right.
constexpr int SideOfSlot(SidePlayers players, int slot) { return slot < LeftSlotsOf(players) ? 0 : 1; }
// The slot of the other side in the same place (side 0's point faces side 1's point): the mirror a symmetric bot plays.
// The three-record layouts have one right slot facing both left slots, so its mirror is the left point (slot 0).
constexpr int AcrossSlot(SidePlayers players, int slot) {
	switch (players) {
	case SidePlayers::One: return slot == 0 ? 1 : 0;
	case SidePlayers::Two: return slot < 2 ? slot + 2 : slot - 2;
	case SidePlayers::TwoLeft: return slot < 2 ? 2 : 0;
	}
	return 0;
}

// A battle's lineup. Singles: one human a side (every 1v1). Two humans a side, each playing one fighter of their side's
// team: Scramble, all four fighters on screen at once (the game's Scramble: the Setting's +0x18, S 0x9A9330 rules[6]),
// or Tag, one fighter a side on screen and each human tagging their own fighter in (the game's tag battle with four
// player records and +0x18 clear, as its online pair play builds it, S 0xA9EA60). DuoVsSolo: three human machines,
// seat 0 the left point, seat 1 the right solo playing both right fighters, seat 2 the left partner: three native
// player records, devices {0, 1, 2, 2}, no Scramble. CoopTraining: two human machines seated 0 and 1; the left pair
// is seat 0's point and seat 1's point, the right team is a deterministic dummy made from seat 0's whole pick (for
// now); three native records, devices {0, 1, 2, 2}, with director slot 2 neutral (not a GGPO player).
enum class Lineup { Singles, Scramble, Tag, DuoVsSolo, CoopTraining };

// Which room seat(s) supply one side's LaunchTeam: one whole team (partner == kNoSlot) or two seats' points.
struct SidePick {
	std::uint8_t point = 0;
	std::uint8_t partner = kNoSlot;
	constexpr bool IsPair() const { return partner != kNoSlot; }
};

// The one typed specification of a battle lineup: native Versus player records vs playing human seats, the room-seat to
// native-director-slot map (kNoSlot past `seats`; unowned native slots stay neutral, as CoopTraining's slot 2 dummy),
// Versus create-request device filling and Scramble word, room-seat team filling, and watch/capture/practice rules.
struct LineupSpec {
	Lineup lineup = Lineup::Singles;
	const char* name = "";
	SidePlayers sidePlayers = SidePlayers::One;
	int nativePlayers = 0;                              // Versus create-request player records (SlotsOf(sidePlayers))
	int leftPlayers = 0;                                // side 0 native player records (LeftSlotsOf(sidePlayers))
	int seats = 0;                                      // human playing seats / GGPO machines (<= nativePlayers)
	std::array<int, kMaxSlots> devices{};               // Versus create-request device-per-slot list
	int scramble = 0;                                   // Versus team mode option (+0x40) and Setting +0x18
	std::array<std::uint8_t, kMaxSlots> directorSlot{}; // room seat p (< seats) -> native director slot; kNoSlot past seats
	std::array<SidePick, 2> sidePicks{};                // room seats supplying side 0 and side 1 teams
	bool allowsWatchers = false;                        // room watchers may join beyond `seats`
	bool recordable = false;                            // ReplayRecording captures this lineup
	bool practice = false;                              // practice drill: Cross Gauge refills on playable frames

	constexpr bool HasNeutralDummy() const { return seats < nativePlayers; }
	constexpr bool OwnsDirectorSlot(int slot) const {
		if (slot < 0 || slot >= nativePlayers) return false;
		for (int seat = 0; seat < seats; ++seat)
			if (directorSlot[static_cast<std::size_t>(seat)] == static_cast<std::uint8_t>(slot)) return true;
		return false;
	}
	constexpr bool GrantFits(std::size_t fighters, std::size_t participants, std::size_t localSlot) const {
		const auto playing = static_cast<std::size_t>(seats);
		return fighters == playing && participants >= playing && localSlot < participants &&
		       (allowsWatchers || participants == playing);
	}
};

inline constexpr std::array<LineupSpec, 5> kLineupSpecs{{
	{.lineup = Lineup::Singles, .name = "singles", .sidePlayers = SidePlayers::One, .nativePlayers = 2, .leftPlayers = 1,
	 .seats = 2, .devices = {0, 0, 1, 1}, .scramble = 0, .directorSlot = {0, 1, kNoSlot, kNoSlot},
	 .sidePicks = {SidePick{0, kNoSlot}, SidePick{1, kNoSlot}}, .allowsWatchers = true, .recordable = true, .practice = false},
	{.lineup = Lineup::Scramble, .name = "scramble", .sidePlayers = SidePlayers::Two, .nativePlayers = 4, .leftPlayers = 2,
	 .seats = 4, .devices = {0, 1, 2, 3}, .scramble = 1, .directorSlot = {0, 2, 1, 3},
	 .sidePicks = {SidePick{0, 2}, SidePick{1, 3}}, .allowsWatchers = false, .recordable = false, .practice = false},
	{.lineup = Lineup::Tag, .name = "tag", .sidePlayers = SidePlayers::Two, .nativePlayers = 4, .leftPlayers = 2,
	 .seats = 4, .devices = {0, 1, 2, 3}, .scramble = 0, .directorSlot = {0, 2, 1, 3},
	 .sidePicks = {SidePick{0, 2}, SidePick{1, 3}}, .allowsWatchers = false, .recordable = false, .practice = false},
	{.lineup = Lineup::DuoVsSolo, .name = "duo-vs-solo", .sidePlayers = SidePlayers::TwoLeft, .nativePlayers = 3, .leftPlayers = 2,
	 .seats = 3, .devices = {0, 1, 2, 2}, .scramble = 0, .directorSlot = {0, 2, 1, kNoSlot},
	 .sidePicks = {SidePick{0, 2}, SidePick{1, kNoSlot}}, .allowsWatchers = false, .recordable = false, .practice = false},
	{.lineup = Lineup::CoopTraining, .name = "coop-training", .sidePlayers = SidePlayers::TwoLeft, .nativePlayers = 3, .leftPlayers = 2,
	 .seats = 2, .devices = {0, 1, 2, 2}, .scramble = 0, .directorSlot = {0, 1, kNoSlot, kNoSlot},
	 .sidePicks = {SidePick{0, 1}, SidePick{0, kNoSlot}}, .allowsWatchers = false, .recordable = false, .practice = true},
}};

namespace detail {
constexpr bool ValidLineupSpecs() {
	for (std::size_t i = 0; i < kLineupSpecs.size(); ++i) {
		const LineupSpec& s = kLineupSpecs[i];
		if (static_cast<std::size_t>(s.lineup) != i) return false;
		if (s.nativePlayers != SlotsOf(s.sidePlayers) || s.leftPlayers != LeftSlotsOf(s.sidePlayers)) return false;
		if (s.seats < 2 || s.seats > s.nativePlayers || s.nativePlayers > kMaxSlots) return false;
		const int leftDevices = s.devices[0] == s.devices[1] ? 1 : 2;
		const int rightDevices = s.devices[2] == s.devices[3] ? 1 : 2;
		if (leftDevices != s.leftPlayers || leftDevices + rightDevices != s.nativePlayers) return false;
		unsigned taken = 0;
		for (int seat = 0; seat < kMaxSlots; ++seat) {
			const std::uint8_t slot = s.directorSlot[static_cast<std::size_t>(seat)];
			if (seat < s.seats) {
				if (slot >= static_cast<std::uint8_t>(s.nativePlayers) || (taken & (1u << slot))) return false;
				taken |= 1u << slot;
			} else if (slot != kNoSlot) {
				return false;
			}
		}
		for (const SidePick& pick : s.sidePicks) {
			if (pick.point >= static_cast<std::uint8_t>(s.seats)) return false;
			if (pick.IsPair() && (pick.partner >= static_cast<std::uint8_t>(s.seats) || pick.partner == pick.point)) return false;
		}
	}
	return true;
}
} // namespace detail
static_assert(detail::ValidLineupSpecs(), "every LineupSpec agrees on its topology, seats, devices and director slots");

// ValidLineupSpecs gives every row its Lineup value as its index: a Lineup that names a row indexes its spec directly,
// and one made from an integer is checked with ValidLineup first.
constexpr const LineupSpec& SpecOf(Lineup lineup) {
	return kLineupSpecs[static_cast<std::size_t>(lineup)];
}
constexpr bool ValidLineup(Lineup lineup) { return static_cast<std::size_t>(lineup) < kLineupSpecs.size(); }

// The lineup's word, in logs and in the developer switches that choose one (PairLineupOfWord).
constexpr const char* Name(Lineup lineup) { return SpecOf(lineup).name; }
// SFXT_FORCE_PAIRS and SFXT_DEV_TEAMS: the lineup name, plus the older aliases for Scramble.
constexpr std::optional<Lineup> PairLineupOfWord(std::string_view word) {
	if (word == "1" || word == "pairs") return Lineup::Scramble;
	for (const LineupSpec& spec : kLineupSpecs)
		if (spec.lineup != Lineup::Singles && word == spec.name) return spec.lineup;
	return std::nullopt;
}
// The slot layout of a lineup: Scramble and Tag both seat two humans a side.
constexpr SidePlayers SidePlayersOf(Lineup lineup) { return SpecOf(lineup).sidePlayers; }
// The native input slots of a lineup: 2, 4, 4, 3, 3 for Singles, Scramble, Tag, DuoVsSolo, CoopTraining.
constexpr int SlotsOf(Lineup lineup) { return SpecOf(lineup).nativePlayers; }
// The playing machines (GGPO players, room seats) of a lineup: 2, 4, 4, 3, 2 for Singles, Scramble, Tag, DuoVsSolo,
// CoopTraining. CoopTraining's third native director slot is neutral and no machine drives it.
constexpr int SeatsOf(Lineup lineup) { return SpecOf(lineup).seats; }

} // namespace sfxt::game
