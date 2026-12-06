#pragma once

// A player's pick in SFxT: a team of two fighters, the point character and the
// partner, each with a costume, a colour choice (SfxtLook.hxx) and a gem unit
// choice (SfxtGems.hxx); and, as a seat carries it, the ten palette ids of each
// fighter wearing a custom colour, the gem ids of both units and both fighters'
// voices (SeatTeam).
// One typed model and the only code that reads or writes the shared
// `selection::Pick` and the seat's payload for SFxT: Ember's room protocol
// carries one fixed pick per player, so a team rides in it as the table below
// says (docs/design/EMBER_PICKS.md), and the palettes ride in the seat's
// payload beside it (docs/design/EMBER_COSTUMES.md). Nothing else may touch
// those fields or bytes.
//
//   Pick field                   SFxT meaning
//   fighter, costume, color      the point fighter, costume, colour
//   ultra                        the partner's fighter id
//   personalAction, winQuote     the partner's costume, colour
//   handicap                     the gem choices: the point's in bits 0-3, the partner's in 4-7
//   edition                      always kEdition (SFxT has none)
//   size                         always 0
//   seat payload (32 bytes)      the point's ten palette ids, then the partner's (20 bytes);
//                                then both gem units, packed (gems::Pack, 12 bytes), whose ten
//                                nine-bit slots leave six bits: the point's voice and the
//                                partner's in the first four (two each), the last two unused
//
// Fighters, costumes and colours count from 0 (SfxtRoster.hxx, SfxtLook.hxx). A
// team is valid when both fighters, costumes and colours exist and the two
// fighters differ (a team never has one fighter twice; docs/design/EMBER_PICKS.md has the
// source). A seat is valid when, besides, each fighter's units are what its choice
// gives it and the table's gem rule allows that choice (docs/design/EMBER_GEMS.md).
//
// Only the C++ standard library, the library's common/SelectionPick.hxx and
// common/SeatPayload.hxx, and the game layer's Voice.hxx (an enum alone): the
// room host builds it on Linux with g++ alone. No state.

#include "ember/SfxtGems.hxx"
#include "ember/SfxtLook.hxx"

#include "common/SeatPayload.hxx"
#include "common/SelectionPick.hxx"
#include "game/Voice.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

namespace sfxte::picks {

// The pick's `edition`, the library's default.
constexpr int kEdition = 14;
// The seat payload's size: one byte for each palette id of the two fighters, then the packed gem units (whose spare bits
// hold the two voices).
constexpr std::size_t kPaletteBytes = 2 * looks::kClusters;
constexpr std::size_t kPayloadBytes = kPaletteBytes + gems::kPackedBytes;

struct SfxtFighter {
	int id = 0;
	int costume = 0;
	int colour = 0; // a looks::Colour
	gems::Choice gems = gems::Choice::None;
};

struct SfxtTeam {
	SfxtFighter point{0, 0, 0};
	SfxtFighter partner{1, 0, 0};
};

// A team as a seat carries it to the battle: the pick's team, each fighter's palette ([0] the point's, [1] the
// partner's: the custom colour's ten ids from its owner's save, ten 0 ids for Own and Second), each fighter's gem unit
// (the ids its choice gives it: a preset's from the game's table, an own set's from its owner's pick store), and each
// fighter's voice ([0] the point's, [1] the partner's: its owner's save's sound option for that chara, Voice.hxx).
struct SeatTeam {
	SfxtTeam team;
	std::array<looks::Palette, 2> palettes{};
	gems::TeamUnits units = gems::kNoUnits;
	std::array<sfxt::game::Voice, 2> voices{};
};

bool operator==(const SfxtFighter& a, const SfxtFighter& b);
bool operator==(const SfxtTeam& a, const SfxtTeam& b);
bool operator==(const SeatTeam& a, const SeatTeam& b);

// The team's pick, field by field as the table says. Whatever the team holds is
// written; use Fitted first for a team of unknown origin.
sf4e::selection::Pick ToPick(const SfxtTeam& team);
// The team a pick holds, field by field. Out-of-range numbers stay as they are
// (a pick from the network is untrusted): check with ValidTeam or Fitted.
SfxtTeam FromPick(const sf4e::selection::Pick& pick);
// The seat's palettes, gem units and voices as its payload: kPayloadBytes bytes.
sf4e::selection::SeatPayload ToPayload(const SeatTeam& seat);
// What a seat carries: its pick's team with the palettes, gem units and voices of its payload. A payload that is not
// kPayloadBytes long gives ten 0 ids, no units and Default voices; ValidSeat refuses it.
SeatTeam FromSeat(const sf4e::selection::Pick& pick, const sf4e::selection::SeatPayload& payload);
// The gem units a seat's payload carries (point, partner); none for a payload that is not kPayloadBytes long or whose
// units do not unpack. The payload's spare bits (the voices) are ignored. What another member's board shows of the seat
// (room::Member::seatPayload).
std::optional<gems::TeamUnits> UnitsIn(const sf4e::selection::SeatPayload& payload);

bool ValidFighter(const SfxtFighter& fighter);
bool ValidTeam(const SfxtTeam& team);
// A pick the codec could have written for a valid team.
bool ValidPick(const sf4e::selection::Pick& pick);
// A pick and payload the codec could have written for a valid team, each
// palette fitting its fighter's colour (looks::PaletteFits), each unit its
// fighter's gem choice (gems::Fits) and each voice a value 0..2, under a table
// whose gem rule (gems::Rule, room::Rules::gameRule) allows both choices: the
// catalog's validSeatPayload (GameCatalog::seatPayloadBytes is kPayloadBytes).
bool ValidSeat(const sf4e::selection::Pick& pick, const sf4e::selection::SeatPayload& payload, std::uint8_t gameRule);

// The valid team nearest the given one: a fighter the game lacks becomes the
// first fighter; a costume or colour it lacks, its first; a partner equal to the
// point, the next fighter; a gem choice it lacks, None. A valid team is returned unchanged.
SfxtTeam Fitted(const SfxtTeam& team);
// Makes the pick a valid one; true when that changed it. The catalog's
// normalizePick.
bool FitPick(sf4e::selection::Pick& pick);

// A number in [0, bound) from the caller's source of randomness (bound > 0);
// a larger answer is reduced modulo the bound.
using Random = std::function<unsigned(unsigned bound)>;
// A uniformly drawn valid team: point fighter, costume, colour, then the partner
// from the other fighters, its costume and colour; no gems.
SfxtTeam RandomTeam(const Random& random);

} // namespace sfxte::picks
