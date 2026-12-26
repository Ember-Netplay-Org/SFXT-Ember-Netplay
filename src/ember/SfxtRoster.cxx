#include "ember/SfxtRoster.hxx"

#include "ember/SfxtLook.hxx"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>
#include <set>
#include <string>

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

// The custom fighters Adopt took, for the rest of the process. `fighter.code` and `fighter.name` point into the entry's
// own strings, set once the vector is where it stays.
struct CustomFighter {
	std::string code, name;
	int costumes = 0;
	Fighter fighter{};
};
std::vector<CustomFighter> s_custom;
// Written by Adopt alone, in the sidecar's DllMain before any other thread runs and before Ember is installed; only
// read after that. The atomic is not what makes that safe.
// Something has asked how many fighters there are (the catalog and the pictures keep the answer): a roster that grew
// after that would be two rosters, so Adopt refuses.
std::atomic<bool> s_counted{false};

bool UsableCode(const std::string& code)
{
	return code.size() == 3 && std::all_of(code.begin(), code.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
}

// A name the shell's font can draw and its rows have room for; any other is not shown (the code is).
bool UsableName(const std::string& name)
{
	return !name.empty() && name.size() <= 32 && std::all_of(name.begin(), name.end(), [](char c) { return c >= 0x20 && c < 0x7F; });
}

std::string Described(const std::string& code, int costumes)
{
	return code + " with " + std::to_string(costumes) + (costumes == 1 ? " costume" : " costumes");
}

} // namespace

int BuiltInFighterCount()
{
	return static_cast<int>(std::size(kFighters));
}

Adopted Adopt(const std::vector<ListedFighter>& listed)
{
	const std::size_t builtIn = std::size(kFighters);
	if (s_counted.load(std::memory_order_relaxed)) return {0, "the roster was read before the game's const.lua"};
	if (listed.size() < builtIn)
		return {0, "const.lua lists " + std::to_string(listed.size()) + " fighters, this build's roster has " + std::to_string(builtIn)};
	for (std::size_t id = 0; id < builtIn; ++id)
		if (listed[id].code != kFighters[id].code || listed[id].costumes != kFighters[id].costumes)
			return {0, "const.lua's fighter " + std::to_string(id) + " is " + Described(listed[id].code, listed[id].costumes) +
				", this build's is " + Described(kFighters[id].code, kFighters[id].costumes)};
	if (listed.size() == builtIn) return {};
	if (listed.size() > static_cast<std::size_t>(kMaxFighters))
		return {0, "const.lua lists " + std::to_string(listed.size()) + " fighters, more than the " + std::to_string(kMaxFighters) + " a room can name"};
	std::set<std::string> seen;
	for (const Fighter& fighter : kFighters) seen.insert(fighter.code);
	std::vector<CustomFighter> custom;
	for (std::size_t id = builtIn; id < listed.size(); ++id) {
		const ListedFighter& entry = listed[id];
		if (!UsableCode(entry.code)) return {0, "const.lua's fighter " + std::to_string(id) + " has no three-character code"};
		if (!seen.insert(entry.code).second) return {0, "const.lua lists " + entry.code + " twice"};
		if (entry.costumes < 1 || entry.costumes > kMaxCostumes)
			return {0, "const.lua's " + entry.code + " has " + std::to_string(entry.costumes) + " costumes"};
		custom.push_back({entry.code, UsableName(entry.name) ? entry.name : entry.code, entry.costumes});
	}
	s_custom = std::move(custom);
	for (CustomFighter& entry : s_custom) entry.fighter = {entry.code.c_str(), entry.name.c_str(), entry.costumes, false, true};
	return {static_cast<int>(s_custom.size()), {}};
}

void ForgetCustom()
{
	s_custom.clear();
	s_counted.store(false, std::memory_order_relaxed);
}

const char* CostumeName(int costume)
{
	const char* const* name = At(kCostumeNames, costume);
	return name ? *name : "?";
}

int FighterCount()
{
	if (!s_counted.load(std::memory_order_relaxed)) s_counted.store(true, std::memory_order_relaxed);
	return BuiltInFighterCount() + static_cast<int>(s_custom.size());
}

int StageCount()
{
	return static_cast<int>(std::size(kStages));
}

const Fighter* FighterAt(int id)
{
	const int custom = id - BuiltInFighterCount();
	if (custom >= 0) return static_cast<std::size_t>(custom) < s_custom.size() ? &s_custom[static_cast<std::size_t>(custom)].fighter : nullptr;
	return At(kFighters, id);
}

const Stage* StageAt(int id)
{
	return At(kStages, id);
}

int FighterIdOf(const char* code)
{
	for (std::size_t i = 0; code && i < s_custom.size(); ++i)
		if (s_custom[i].code == code) return BuiltInFighterCount() + static_cast<int>(i);
	return IdOf(kFighters, code);
}

int StageIdOf(const char* code)
{
	return IdOf(kStages, code);
}

namespace {

bool Offers(int stage, Floors floors)
{
	const std::vector<Floors> choices = FloorChoices(stage);
	return std::find(choices.begin(), choices.end(), floors) != choices.end();
}

} // namespace

std::vector<Floors> FloorChoices(int stage)
{
	const Stage* entry = StageAt(stage);
	if (!entry) return {};
	std::vector<Floors> choices{Floors::All()};
	for (int floor = 0; entry->floors > 1 && floor < entry->floors; ++floor) choices.push_back(Floors::Fixed(floor));
	return choices;
}

std::int64_t StageChoice(int stage, Floors floors)
{
	if (!Offers(stage, floors)) return -1;
	return static_cast<std::int64_t>(stage) * kFloorSlots + (floors.AllFloors() ? kAllFloorsSlot : floors.StartingFloor());
}

std::optional<StageFloor> StageFloorOf(std::int64_t choice)
{
	if (choice < 0) return std::nullopt;
	const int stage = static_cast<int>(choice / kFloorSlots);
	const int slot = static_cast<int>(choice % kFloorSlots);
	const Stage* entry = choice / kFloorSlots < StageCount() ? StageAt(stage) : nullptr;
	const Floors floors = slot == kAllFloorsSlot ? Floors::All() : Floors::Fixed(slot);
	if (!entry || !Offers(stage, floors)) return std::nullopt;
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
