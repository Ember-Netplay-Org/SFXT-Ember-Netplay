#pragma once

// A player's pick in SFxT: a team of two fighters, the point character and the
// partner, each with a costume, a colour choice and, for a custom colour, the
// ten palette ids of the player's save slot (SfxtLook.hxx), and the gem set.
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
//   handicap                     the gem set (0 = off)
//   edition                      always kEdition (SFxT has none)
//   size                         always 0
//   seat payload (20 bytes)      the point's ten palette ids, then the partner's
//
// Fighters, costumes and colours count from 0 (SfxtRoster.hxx, SfxtLook.hxx). A
// team is valid when both fighters, costumes and colours exist, each palette
// fits its colour (ten 0 ids unless it is a custom colour) and the two fighters
// differ (a team never has one fighter twice; docs/design/EMBER_PICKS.md has the
// source). Gems are off until the game's gem model is read (not verified).
//
// Only the C++ standard library and the library's common/SelectionPick.hxx and
// common/SeatPayload.hxx: the room host builds it on Linux with g++ alone. No
// state.

#include "ember/SfxtLook.hxx"

#include "common/SeatPayload.hxx"
#include "common/SelectionPick.hxx"

#include <cstddef>
#include <functional>

namespace sfxte::picks {

// The pick's `edition`, the library's default.
constexpr int kEdition = 14;
// The only gem set a team may carry for now: none.
constexpr int kGemsOff = 0;

// The seat payload's size: one byte for each palette id of the two fighters.
constexpr std::size_t kPayloadBytes = 2 * looks::kClusters;

struct SfxtFighter {
	int id = 0;
	int costume = 0;
	int colour = 0;             // a looks::Colour
	looks::Palette palette{};   // the custom colour's ten ids; ten 0 ids for Own and Second
};

struct SfxtTeam {
	SfxtFighter point{0, 0, 0};
	SfxtFighter partner{1, 0, 0};
	int gems = kGemsOff;
};

bool operator==(const SfxtFighter& a, const SfxtFighter& b);
bool operator==(const SfxtTeam& a, const SfxtTeam& b);

// The team's pick, field by field as the table says. Whatever the team holds is
// written; use Fitted first for a team of unknown origin.
sf4e::selection::Pick ToPick(const SfxtTeam& team);
// The team a pick holds, field by field, with no palettes (ten 0 ids each).
// Out-of-range numbers stay as they are (a pick from the network is untrusted):
// check with ValidTeam or Fitted.
SfxtTeam FromPick(const sf4e::selection::Pick& pick);
// The team's palettes as the seat's payload: kPayloadBytes bytes.
sf4e::selection::SeatPayload ToPayload(const SfxtTeam& team);
// The team a seat carries: its pick with the palettes of its payload. A payload
// that is not kPayloadBytes long gives no palettes; ValidSeat refuses it.
SfxtTeam FromSeat(const sf4e::selection::Pick& pick, const sf4e::selection::SeatPayload& payload);

bool ValidFighter(const SfxtFighter& fighter);
bool ValidTeam(const SfxtTeam& team);
// A pick the codec could have written for a valid team.
bool ValidPick(const sf4e::selection::Pick& pick);
// A pick and payload the codec could have written for a valid team: the
// catalog's validSeatPayload (GameCatalog::seatPayloadBytes is kPayloadBytes).
bool ValidSeat(const sf4e::selection::Pick& pick, const sf4e::selection::SeatPayload& payload);

// The valid team nearest the given one: a fighter the game lacks becomes the
// first fighter; a costume or colour it lacks, its first; a palette that does
// not fit its colour, ten 0 ids; a partner equal to the point, the next fighter;
// gems, off. A valid team is returned unchanged.
SfxtTeam Fitted(const SfxtTeam& team);
// Makes the pick a valid one; true when that changed it. The catalog's
// normalizePick.
bool FitPick(sf4e::selection::Pick& pick);

// A number in [0, bound) from the caller's source of randomness (bound > 0);
// a larger answer is reduced modulo the bound.
using Random = std::function<unsigned(unsigned bound)>;
// A uniformly drawn valid team: point fighter, costume, colour, then the partner
// from the other fighters, its costume and colour; no palettes; gems off.
SfxtTeam RandomTeam(const Random& random);

} // namespace sfxte::picks
