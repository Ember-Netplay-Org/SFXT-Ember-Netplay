#include "ember/SfxtRoster.hxx"

#include "ember/SfxtLook.hxx"

#include <cstring>
#include <iterator>

namespace sfxte::roster {

namespace {

#include "SfxtRosterData.inc"

static_assert(std::size(kFighters) <= 255, "a fighter id travels in one byte");
static_assert(kDataColours == looks::kColourChoices, "the data and the look model agree on the colour choices");
static_assert(std::size(kCostumeNames) == kMaxCostumes, "a name for every costume number");

template<class Entry, std::size_t N> const Entry* At(const Entry (&table)[N], int id)
{
	return id >= 0 && static_cast<std::size_t>(id) < N ? &table[id] : nullptr;
}

template<class Entry, std::size_t N> int IdOf(const Entry (&table)[N], const char* code)
{
	for (std::size_t i = 0; code && i < N; ++i)
		if (!std::strcmp(table[i].code, code)) return static_cast<int>(i);
	return -1;
}

} // namespace

const char* CostumeName(int costume)
{
	const char* const* name = At(kCostumeNames, costume);
	return name ? *name : "?";
}

int FighterCount()
{
	return static_cast<int>(std::size(kFighters));
}

int StageCount()
{
	return static_cast<int>(std::size(kStages));
}

const Fighter* FighterAt(int id)
{
	return At(kFighters, id);
}

const Stage* StageAt(int id)
{
	return At(kStages, id);
}

int FighterIdOf(const char* code)
{
	return IdOf(kFighters, code);
}

int StageIdOf(const char* code)
{
	return IdOf(kStages, code);
}

std::int64_t StageChoice(int stage, int floor)
{
	const Stage* entry = StageAt(stage);
	if (!entry || floor < 0 || floor >= entry->floors) return -1;
	return static_cast<std::int64_t>(stage) * kFloorSlots + floor;
}

std::optional<StageFloor> VersusStageOf(std::int64_t choice)
{
	if (choice < 0) return std::nullopt;
	const int stage = static_cast<int>(choice / kFloorSlots);
	const int floor = static_cast<int>(choice % kFloorSlots);
	const Stage* entry = choice / kFloorSlots < StageCount() ? StageAt(stage) : nullptr;
	if (!entry || !entry->versus || floor >= entry->floors) return std::nullopt;
	return StageFloor{stage, floor};
}

const char* SourceSha256()
{
	return kSourceSha256;
}

const char* Fingerprint()
{
	return kFingerprint;
}

} // namespace sfxte::roster
