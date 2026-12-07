#include "ember/SfxtGems.hxx"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <string_view>

namespace sfxte::gems {

namespace {

#include "ember/SfxtGemData.inc"

// The tournament sets: v2013's five default gem units, the ones a new save gets and the ones Evo 2013 allowed, the same
// for every fighter (docs/design/EMBER_GEMS.md "Standard sets"). In the game's list numbers: Attack 001 019 038, Defense
// 046 050 056, Cross Gauge 207 205 214, Pandora 024 245 139, Balance 001 048 205; below, those gems' ids.
constexpr std::array<Unit, 5> kStandardSets{{
	{1, 12, 33, kNoGem, kNoGem},    // Attack: Immense Power Lv. 1, Lv. 1, Lv. 2
	{64, 47, 46, kNoGem, kNoGem},   // Defense: Iron Wall Lv. 1, Lv. 1, Lv. 1
	{202, 218, 206, kNoGem, kNoGem}, // Cross Gauge: Onslaught Lv. 1, Lv. 1, Lv. 2
	{19, 242, 138, kNoGem, kNoGem}, // Pandora: Immense Power, Proficiency, Divine Speed, each on Pandora
	{1, 66, 218, kNoGem, kNoGem},   // Balance: Immense Power Lv. 1, Iron Wall Lv. 2, Onslaught Lv. 1
}};
static_assert(kStandardSets.size() == kStandardSlots, "a tournament set for every Standard choice");

constexpr bool IdsAscend()
{
	for (std::size_t i = 1; i < std::size(kGemRecords); ++i)
		if (kGemRecords[i - 1].id >= kGemRecords[i].id) return false;
	return true;
}
static_assert(IdsAscend(), "SfxtGemData.inc lists the gems in id order");

constexpr std::size_t kGemCount = std::size(kGemRecords);
// Nine bits per slot: 0 for an empty slot (so payload bytes of zeros carry no gems), else the gem's place in the table + 1.
constexpr unsigned kSlotBits = 9;
// The spare field's first bit: after the point's and the partner's five slots.
constexpr unsigned kSpareBit = 2 * kUnitSlots * kSlotBits;
static_assert(kSpareBit + kSpareBits == 8 * kPackedBytes, "ten slots and the spare field fill the packed bytes");
static_assert(kGemCount < (1u << kSlotBits), "every gem's place + 1 fits a slot");

std::optional<std::size_t> PlaceOf(std::uint16_t id)
{
	const auto at = std::lower_bound(std::begin(kGemRecords), std::end(kGemRecords), id,
		[](const GemRecord& record, std::uint16_t wanted) { return record.id < wanted; });
	if (at == std::end(kGemRecords) || at->id != id) return std::nullopt;
	return static_cast<std::size_t>(at - std::begin(kGemRecords));
}

const SampleUnits* SamplesOf(const char* code)
{
	if (!code) return nullptr;
	for (const SampleUnits& samples : kSampleUnits)
		if (std::strcmp(samples.code, code) == 0) return &samples;
	return nullptr;
}

} // namespace

std::span<const GemRecord> All()
{
	return {kGemRecords, kGemCount};
}

bool InGemMenu(const GemRecord& gem)
{
	return !std::string_view(gem.nameKey).empty();
}

const GemRecord* Find(std::uint16_t id)
{
	const std::optional<std::size_t> place = PlaceOf(id);
	return place ? &kGemRecords[*place] : nullptr;
}

const char* SourceSha256()
{
	return kGemDataSha256;
}

int CostOf(const Unit& unit)
{
	int cost = 0;
	for (const std::uint16_t id : unit)
		if (const GemRecord* gem = Find(id)) cost += gem->slots;
	return cost;
}

UnitProblem Check(const Unit& unit)
{
	if (Packed(unit) != unit) return UnitProblem::NotPacked;
	if (unit[kUnitGems] != kNoGem) return UnitProblem::TooManyGems;
	for (std::size_t i = 0; i < unit.size() && unit[i] != kNoGem; ++i) {
		const GemRecord* gem = Find(unit[i]);
		if (!gem) return UnitProblem::UnknownGem;
		int same = 0;
		int family = 0;
		for (std::size_t j = 0; j <= i; ++j) {
			const GemRecord* other = Find(unit[j]);
			same += other->id == gem->id;
			family += gem->kind == GemKind::Assist && other->kind == GemKind::Assist && other->category == gem->category;
		}
		if (same > 2) return UnitProblem::SameGemThrice;
		if (family > 2) return UnitProblem::AssistFamilyThrice;
	}
	return CostOf(unit) > kMaxUnitCost ? UnitProblem::OverCost : UnitProblem::None;
}

Unit Packed(const Unit& unit)
{
	Unit packed = kEmptyUnit;
	std::size_t next = 0;
	for (const std::uint16_t id : unit)
		if (id != kNoGem) packed[next++] = id;
	return packed;
}

std::optional<int> StandardOf(Choice choice)
{
	const int at = static_cast<int>(choice) - static_cast<int>(Choice::Standard1);
	if (at >= 0 && at < kStandardSlots) return at;
	return std::nullopt;
}

std::optional<int> PresetOf(Choice choice)
{
	const int at = static_cast<int>(choice) - static_cast<int>(Choice::Preset1);
	if (at >= 0 && at < kPresets) return at;
	return std::nullopt;
}

std::optional<int> OwnOf(Choice choice)
{
	const int at = static_cast<int>(choice) - static_cast<int>(Choice::Own1);
	if (at >= 0 && at < kOwnSets) return at;
	return std::nullopt;
}

std::optional<Unit> PresetUnit(const char* code, int preset)
{
	const SampleUnits* samples = SamplesOf(code);
	if (!samples || preset < 0 || preset >= kPresets) return std::nullopt;
	Unit unit = kEmptyUnit;
	const auto& ids = samples->units[static_cast<std::size_t>(preset)];
	std::copy(ids.begin(), ids.end(), unit.begin());
	return Packed(unit);
}

std::span<const Unit> StandardSets()
{
	return {kStandardSets.data(), kStandardSets.size()};
}

std::optional<Unit> FixedUnit(Choice choice, const char* code)
{
	if (const std::optional<int> set = StandardOf(choice))
		return Packed(kStandardSets[static_cast<std::size_t>(*set)]);
	if (const std::optional<int> preset = PresetOf(choice)) return PresetUnit(code, *preset);
	return std::nullopt;
}

bool Fits(Choice choice, const Unit& unit, const char* code)
{
	if (choice == Choice::None) return unit == kEmptyUnit;
	if (OwnOf(choice)) return Check(unit) == UnitProblem::None;
	const std::optional<Unit> fixed = FixedUnit(choice, code);
	return fixed && *fixed == unit;
}

bool Allows(Rule rule, Choice choice)
{
	switch (rule) {
	case Rule::Standard: return choice == Choice::None || StandardOf(choice).has_value();
	case Rule::Casual: return ValidChoice(static_cast<int>(choice));
	case Rule::Off: return choice == Choice::None;
	}
	return false;
}

Choice Allowed(Rule rule, Choice choice)
{
	return Allows(rule, choice) ? choice : Choice::None;
}

PackedBlock Pack(const UnitBlock& block)
{
	assert(block.spare >> kSpareBits == 0 && "the spare field has kSpareBits bits");
	PackedBlock bytes{};
	unsigned bit = 0;
	const auto put = [&bytes, &bit](unsigned value, unsigned bits) {
		for (unsigned b = 0; b < bits; ++b, ++bit)
			if (value >> b & 1u) bytes[bit / 8] |= static_cast<std::uint8_t>(1u << (bit % 8));
	};
	for (const Unit& unit : block.units) {
		for (const std::uint16_t id : unit) {
			const std::optional<std::size_t> place = id == kNoGem ? std::nullopt : PlaceOf(id);
			put(place ? static_cast<unsigned>(*place) + 1 : 0, kSlotBits);
		}
	}
	put(block.spare, static_cast<unsigned>(kSpareBits));
	return bytes;
}

std::optional<UnitBlock> Unpack(std::span<const std::uint8_t> bytes)
{
	if (bytes.size() != kPackedBytes) return std::nullopt;
	UnitBlock block;
	unsigned bit = 0;
	const auto take = [&bytes, &bit](unsigned bits) {
		unsigned value = 0;
		for (unsigned b = 0; b < bits; ++b, ++bit) value |= static_cast<unsigned>(bytes[bit / 8] >> (bit % 8) & 1u) << b;
		return value;
	};
	for (Unit& unit : block.units) {
		for (std::uint16_t& id : unit) {
			const unsigned value = take(kSlotBits);
			if (value == 0) continue;
			if (value > kGemCount) return std::nullopt;
			id = kGemRecords[value - 1].id;
		}
	}
	block.spare = static_cast<std::uint8_t>(take(static_cast<unsigned>(kSpareBits)));
	return block;
}

} // namespace sfxte::gems
