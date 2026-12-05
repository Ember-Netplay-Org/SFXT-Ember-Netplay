#include "ember/SfxtGems.hxx"

#include <algorithm>
#include <cstring>

namespace sfxte::gems {

namespace {

#include "ember/SfxtGemData.inc"

// The community's standard sets, the same for every fighter (docs/design/EMBER_GEMS.md "Standard sets"). Empty until
// the community's numbers are in: then the Standard rule offers Capcom's presets alone.
constexpr std::array<Unit, 0> kStandardSets{};
static_assert(kStandardSets.size() <= kStandardSlots, "the standard sets fit their choices");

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
static_assert(kGemCount < (1u << kSlotBits), "every gem's place + 1 fits a slot");
static_assert(2 * kUnitSlots * kSlotBits <= 8 * kPackedBytes, "ten slots fit the packed bytes");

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
		return *set < static_cast<int>(kStandardSets.size()) ? std::optional<Unit>(Packed(kStandardSets[static_cast<std::size_t>(*set)])) : std::nullopt;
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
	case Rule::Standard: return choice == Choice::None || StandardOf(choice).has_value() || PresetOf(choice).has_value();
	case Rule::Casual: return ValidChoice(static_cast<int>(choice));
	case Rule::Off: return choice == Choice::None;
	}
	return false;
}

Choice Allowed(Rule rule, Choice choice)
{
	return Allows(rule, choice) ? choice : Choice::None;
}

PackedUnits Pack(const TeamUnits& units)
{
	PackedUnits bytes{};
	unsigned bit = 0;
	for (const Unit& unit : units) {
		for (const std::uint16_t id : unit) {
			const std::optional<std::size_t> place = id == kNoGem ? std::nullopt : PlaceOf(id);
			const unsigned value = place ? static_cast<unsigned>(*place) + 1 : 0;
			for (unsigned b = 0; b < kSlotBits; ++b, ++bit)
				if (value >> b & 1u) bytes[bit / 8] |= static_cast<std::uint8_t>(1u << (bit % 8));
		}
	}
	return bytes;
}

std::optional<TeamUnits> Unpack(std::span<const std::uint8_t> bytes)
{
	if (bytes.size() != kPackedBytes) return std::nullopt;
	TeamUnits units = kNoUnits;
	unsigned bit = 0;
	for (Unit& unit : units) {
		for (std::uint16_t& id : unit) {
			unsigned value = 0;
			for (unsigned b = 0; b < kSlotBits; ++b, ++bit)
				value |= static_cast<unsigned>(bytes[bit / 8] >> (bit % 8) & 1u) << b;
			if (value == 0) continue;
			if (value > kGemCount) return std::nullopt;
			id = kGemRecords[value - 1].id;
		}
	}
	for (; bit < 8 * kPackedBytes; ++bit)
		if (bytes[bit / 8] >> (bit % 8) & 1u) return std::nullopt;
	return units;
}

} // namespace sfxte::gems
