#include "ember/SfxtPick.hxx"

#include "ember/SfxtRoster.hxx"

#include <algorithm>
#include <array>

namespace sfxte::picks {

namespace {

using sf4e::selection::Pick;
using sf4e::selection::SeatPayload;

constexpr int kChoiceBits = 4;
constexpr int kChoiceMask = (1 << kChoiceBits) - 1;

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
	if (!gems::ValidChoice(static_cast<int>(fighter.gems))) fighter.gems = gems::Choice::None;
	return fighter;
}

SfxtFighter RandomFighter(const Random& random, int id)
{
	return SfxtFighter{id, Draw(random, roster::FighterAt(id)->costumes), Draw(random, looks::kColourChoices)};
}

// The gem block's spare bits: the point's voice, the partner's, two bits each (0..2, 3 refused). They ride there because
// the seat payload's 32 bytes are full (SeatPayload.hxx); the gem module owns where the spare region starts and how many
// bits it has (gems::kSpareBit, gems::kSpareBits).
constexpr std::size_t kVoiceBit = gems::kSpareBit;
constexpr std::size_t kVoiceBits = 2;
static_assert(2 * kVoiceBits <= gems::kSpareBits, "the voices fit the gem block's spare bits");

unsigned BitsAt(const std::uint8_t* bytes, std::size_t bit, std::size_t count)
{
	unsigned value = 0;
	for (std::size_t b = 0; b < count; ++b) value |= static_cast<unsigned>(bytes[(bit + b) / 8] >> ((bit + b) % 8) & 1u) << b;
	return value;
}

void PutBits(std::uint8_t* bytes, std::size_t bit, std::size_t count, unsigned value)
{
	for (std::size_t b = 0; b < count; ++b) {
		if (!(value >> b & 1u)) continue;
		bytes[(bit + b) / 8] |= static_cast<std::uint8_t>(1u << ((bit + b) % 8));
	}
}

// The payload's gem block as gems::Unpack reads it: the spare bits the payload uses (the voices) cleared (a kPayloadBytes
// payload only).
std::array<std::uint8_t, gems::kPackedBytes> UnitBytes(const SeatPayload& payload)
{
	std::array<std::uint8_t, gems::kPackedBytes> bytes{};
	std::copy(payload.begin() + kPaletteBytes, payload.end(), bytes.begin());
	for (std::size_t b = 0; b < gems::kSpareBits; ++b)
		bytes[(gems::kSpareBit + b) / 8] &= static_cast<std::uint8_t>(~(1u << ((gems::kSpareBit + b) % 8)));
	return bytes;
}

// The voice the gem block carries for `member` (the point first); none for a value above English, which ValidSeat refuses.
std::optional<sfxt::game::Voice> VoiceOf(const SeatPayload& payload, std::size_t member)
{
	const unsigned value = BitsAt(payload.begin() + kPaletteBytes, kVoiceBit + member * kVoiceBits, kVoiceBits);
	if (value > static_cast<unsigned>(sfxt::game::Voice::English)) return std::nullopt;
	return static_cast<sfxt::game::Voice>(value);
}

// A payload decoded once: the seat it carries, its gem units when the gem block unpacks, and whether both voices are
// values the game has. FromSeat uses the seat alone; ValidSeat needs the two facts, which the seat cannot hold (an
// unreadable gem block reads as no units).
struct DecodedSeat {
	SeatTeam seat;
	std::optional<gems::TeamUnits> units;
	bool voices = false;
};

DecodedSeat DecodeSeat(const Pick& pick, const SeatPayload& payload)
{
	DecodedSeat decoded{};
	decoded.seat = SeatTeam{FromPick(pick), {}, gems::kNoUnits, {}};
	if (payload.size() != kPayloadBytes) return decoded;
	std::copy(payload.begin(), payload.begin() + looks::kClusters, decoded.seat.palettes[0].begin());
	std::copy(payload.begin() + looks::kClusters, payload.begin() + kPaletteBytes, decoded.seat.palettes[1].begin());
	decoded.units = UnitsIn(payload);
	decoded.seat.units = decoded.units.value_or(gems::kNoUnits);
	bool voices = true;
	for (std::size_t member = 0; member < decoded.seat.voices.size(); ++member) {
		const std::optional<sfxt::game::Voice> voice = VoiceOf(payload, member);
		voices = voices && voice.has_value();
		decoded.seat.voices[member] = voice.value_or(sfxt::game::Voice::Default);
	}
	decoded.voices = voices;
	return decoded;
}

} // namespace

bool operator==(const SfxtFighter& a, const SfxtFighter& b)
{
	return a.id == b.id && a.costume == b.costume && a.colour == b.colour && a.gems == b.gems;
}

bool operator==(const SfxtTeam& a, const SfxtTeam& b)
{
	return a.point == b.point && a.partner == b.partner;
}

bool operator==(const SeatTeam& a, const SeatTeam& b)
{
	return a.team == b.team && a.palettes == b.palettes && a.units == b.units && a.voices == b.voices;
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
	pick.handicap = static_cast<int>(team.point.gems) | static_cast<int>(team.partner.gems) << kChoiceBits;
	pick.edition = kEdition;
	pick.size = 0;
	return pick;
}

SfxtTeam FromPick(const Pick& pick)
{
	SfxtTeam team;
	// A handicap outside a byte keeps its high bits in the partner's choice, which ValidChoice then refuses.
	team.point = SfxtFighter{pick.fighter, pick.costume, pick.color, static_cast<gems::Choice>(pick.handicap & kChoiceMask)};
	team.partner = SfxtFighter{pick.ultra, pick.personalAction, pick.winQuote, static_cast<gems::Choice>(pick.handicap >> kChoiceBits)};
	return team;
}

SeatPayload ToPayload(const SeatTeam& seat)
{
	std::array<std::uint8_t, kPayloadBytes> bytes{};
	std::copy(seat.palettes[0].begin(), seat.palettes[0].end(), bytes.begin());
	std::copy(seat.palettes[1].begin(), seat.palettes[1].end(), bytes.begin() + looks::kClusters);
	const gems::PackedUnits units = gems::Pack(seat.units);
	std::copy(units.begin(), units.end(), bytes.begin() + kPaletteBytes);
	for (std::size_t member = 0; member < seat.voices.size(); ++member)
		PutBits(bytes.data() + kPaletteBytes, kVoiceBit + member * kVoiceBits, kVoiceBits, static_cast<unsigned>(seat.voices[member]));
	SeatPayload payload;
	payload.Assign(bytes.data(), bytes.size());
	return payload;
}

SeatTeam FromSeat(const Pick& pick, const SeatPayload& payload)
{
	return DecodeSeat(pick, payload).seat;
}

std::optional<gems::TeamUnits> UnitsIn(const SeatPayload& payload)
{
	if (payload.size() != kPayloadBytes) return std::nullopt;
	const std::array<std::uint8_t, gems::kPackedBytes> bytes = UnitBytes(payload);
	return gems::Unpack(bytes);
}

bool ValidFighter(const SfxtFighter& fighter)
{
	const roster::Fighter* entry = roster::FighterAt(fighter.id);
	return entry && fighter.costume >= 0 && fighter.costume < entry->costumes && looks::ValidColour(fighter.colour) &&
		gems::ValidChoice(static_cast<int>(fighter.gems));
}

bool ValidTeam(const SfxtTeam& team)
{
	return ValidFighter(team.point) && ValidFighter(team.partner) && team.point.id != team.partner.id;
}

bool ValidPick(const Pick& pick)
{
	return pick.edition == kEdition && pick.size == 0 && pick.handicap >= 0 && pick.handicap <= 0xFF && ValidTeam(FromPick(pick));
}

bool ValidSeat(const Pick& pick, const SeatPayload& payload, std::uint8_t gameRule)
{
	if (payload.size() != kPayloadBytes || !ValidPick(pick) || !gems::ValidRule(gameRule)) return false;
	const DecodedSeat decoded = DecodeSeat(pick, payload);
	if (!decoded.units || !decoded.voices) return false;
	const SeatTeam& seat = decoded.seat;
	const gems::Rule rule = static_cast<gems::Rule>(gameRule);
	const SfxtFighter* members[2] = {&seat.team.point, &seat.team.partner};
	for (std::size_t i = 0; i < 2; ++i) {
		const SfxtFighter& fighter = *members[i];
		if (!looks::PaletteFits(fighter.colour, seat.palettes[i]) || !gems::Allows(rule, fighter.gems) ||
			!gems::Fits(fighter.gems, seat.units[i], roster::FighterAt(fighter.id)->code))
			return false;
	}
	return true;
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
