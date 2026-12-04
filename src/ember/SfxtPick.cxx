#include "ember/SfxtPick.hxx"

#include "ember/SfxtRoster.hxx"

#include <algorithm>
#include <array>

namespace sfxte::picks {

namespace {

using sf4e::selection::Pick;
using sf4e::selection::SeatPayload;

int Draw(const Random& random, int bound)
{
	return static_cast<int>(random(static_cast<unsigned>(bound)) % static_cast<unsigned>(bound));
}

SfxtFighter FittedFighter(SfxtFighter fighter)
{
	const roster::Fighter* entry = roster::FighterAt(fighter.id);
	if (!entry) return SfxtFighter{};
	if (fighter.costume < 0 || fighter.costume >= entry->costumes) fighter.costume = 0;
	if (!looks::ValidColour(fighter.colour)) fighter.colour = 0;
	return fighter;
}

SfxtFighter RandomFighter(const Random& random, int id)
{
	return SfxtFighter{id, Draw(random, roster::FighterAt(id)->costumes), Draw(random, looks::kColourChoices)};
}

} // namespace

bool operator==(const SfxtFighter& a, const SfxtFighter& b)
{
	return a.id == b.id && a.costume == b.costume && a.colour == b.colour;
}

bool operator==(const SfxtTeam& a, const SfxtTeam& b)
{
	return a.point == b.point && a.partner == b.partner && a.gems == b.gems;
}

bool operator==(const SeatTeam& a, const SeatTeam& b)
{
	return a.team == b.team && a.palettes == b.palettes;
}

Pick ToPick(const SfxtTeam& team)
{
	Pick pick;
	pick.fighter = team.point.id;
	pick.costume = team.point.costume;
	pick.color = team.point.colour;
	pick.ultra = team.partner.id;
	pick.personalAction = team.partner.costume;
	pick.winQuote = team.partner.colour;
	pick.handicap = team.gems;
	pick.edition = kEdition;
	pick.size = 0;
	return pick;
}

SfxtTeam FromPick(const Pick& pick)
{
	SfxtTeam team;
	team.point = SfxtFighter{pick.fighter, pick.costume, pick.color};
	team.partner = SfxtFighter{pick.ultra, pick.personalAction, pick.winQuote};
	team.gems = pick.handicap;
	return team;
}

SeatPayload ToPayload(const SeatTeam& seat)
{
	std::array<std::uint8_t, kPayloadBytes> bytes{};
	std::copy(seat.palettes[0].begin(), seat.palettes[0].end(), bytes.begin());
	std::copy(seat.palettes[1].begin(), seat.palettes[1].end(), bytes.begin() + looks::kClusters);
	SeatPayload payload;
	payload.Assign(bytes.data(), bytes.size());
	return payload;
}

SeatTeam FromSeat(const Pick& pick, const SeatPayload& payload)
{
	SeatTeam seat{FromPick(pick), {}};
	if (payload.size() != kPayloadBytes) return seat;
	std::copy(payload.begin(), payload.begin() + looks::kClusters, seat.palettes[0].begin());
	std::copy(payload.begin() + looks::kClusters, payload.end(), seat.palettes[1].begin());
	return seat;
}

bool ValidFighter(const SfxtFighter& fighter)
{
	const roster::Fighter* entry = roster::FighterAt(fighter.id);
	return entry && fighter.costume >= 0 && fighter.costume < entry->costumes && looks::ValidColour(fighter.colour);
}

bool ValidTeam(const SfxtTeam& team)
{
	return ValidFighter(team.point) && ValidFighter(team.partner) && team.point.id != team.partner.id &&
		team.gems == kGemsOff;
}

bool ValidPick(const Pick& pick)
{
	return pick.edition == kEdition && pick.size == 0 && ValidTeam(FromPick(pick));
}

bool ValidSeat(const Pick& pick, const SeatPayload& payload)
{
	if (payload.size() != kPayloadBytes || !ValidPick(pick)) return false;
	const SeatTeam seat = FromSeat(pick, payload);
	return looks::PaletteFits(seat.team.point.colour, seat.palettes[0]) && looks::PaletteFits(seat.team.partner.colour, seat.palettes[1]);
}

SfxtTeam Fitted(const SfxtTeam& team)
{
	SfxtTeam fitted;
	fitted.point = FittedFighter(team.point);
	fitted.partner = FittedFighter(team.partner);
	if (fitted.partner.id == fitted.point.id) fitted.partner = SfxtFighter{(fitted.point.id + 1) % roster::FighterCount(), 0, 0};
	return fitted;
}

bool FitPick(Pick& pick)
{
	const Pick fitted = ToPick(Fitted(FromPick(pick)));
	const bool changed = fitted.fighter != pick.fighter || fitted.costume != pick.costume || fitted.color != pick.color ||
		fitted.ultra != pick.ultra || fitted.personalAction != pick.personalAction || fitted.winQuote != pick.winQuote ||
		fitted.handicap != pick.handicap || fitted.edition != pick.edition || fitted.size != pick.size;
	pick = fitted;
	return changed;
}

SfxtTeam RandomTeam(const Random& random)
{
	SfxtTeam team;
	const int count = roster::FighterCount();
	team.point = RandomFighter(random, Draw(random, count));
	const int other = Draw(random, count - 1);
	team.partner = RandomFighter(random, other < team.point.id ? other : other + 1);
	return team;
}

} // namespace sfxte::picks
