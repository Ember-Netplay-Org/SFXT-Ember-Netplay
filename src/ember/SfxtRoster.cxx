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
static_assert([] {
	for (const Stage& stage : kStages)
		if (stage.floors < 1 || stage.floors > kAllFloorsSlot) return false;
	return true;
}(), "every stage's floors fit below the All floors slot of a stage choice");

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

namespace {

bool Offers(const Stage& stage, Floors floors)
{
	return floors.kind == Floors::Kind::All || (stage.floors > 1 && floors.fixed >= 0 && floors.fixed < stage.floors);
}

} // namespace

std::int64_t StageChoice(int stage, Floors floors)
{
	const Stage* entry = StageAt(stage);
	if (!entry || !Offers(*entry, floors)) return -1;
	return static_cast<std::int64_t>(stage) * kFloorSlots + (floors.kind == Floors::Kind::All ? kAllFloorsSlot : floors.fixed);
}

std::optional<StageFloor> VersusStageOf(std::int64_t choice)
{
	if (choice < 0) return std::nullopt;
	const int stage = static_cast<int>(choice / kFloorSlots);
	const int slot = static_cast<int>(choice % kFloorSlots);
	const Stage* entry = choice / kFloorSlots < StageCount() ? StageAt(stage) : nullptr;
	const Floors floors = slot == kAllFloorsSlot ? Floors::AllFloors() : Floors::Fixed(slot);
	if (!entry || !entry->versus || !Offers(*entry, floors)) return std::nullopt;
	return StageFloor{stage, floors};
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
