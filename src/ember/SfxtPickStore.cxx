// The player's pick across sessions (SfxtPickStore.hxx).
#include "ember/SfxtPickStore.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSettings.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

namespace sfxte {

namespace {

using nlohmann::json;

// The Random stage's word in the file, where a stage's code would be.
constexpr const char* kRandomStageWord = "random";

// A fighter's gem choice in the file. Picks saved by Beta 20 and before wrote it as "gems", where No gems was what a
// player who never chose got: read once, that None becomes the default (gems::kDefaultChoice) and any set a player
// chose stays. A choice saved since then, None included, is the player's own and reads as it is.
constexpr const char* kGemChoiceKey = "gemChoice";
constexpr const char* kOldGemChoiceKey = "gems";

gems::Choice GemChoiceFrom(const json& value)
{
	const auto choice = [](int read) { return gems::ValidChoice(read) ? static_cast<gems::Choice>(read) : gems::Choice::None; };
	if (value.contains(kGemChoiceKey)) return choice(value.value(kGemChoiceKey, 0));
	const gems::Choice old = choice(value.value(kOldGemChoiceKey, 0));
	return old == gems::Choice::None ? gems::kDefaultChoice : old;
}

json LookJson(const picks::SfxtFighter& fighter)
{
	return {{"costume", fighter.costume}, {"colour", fighter.colour}, {kGemChoiceKey, static_cast<int>(fighter.gems)}};
}

json FighterJson(const picks::SfxtFighter& fighter)
{
	json value = LookJson(fighter);
	value["fighter"] = roster::FighterAt(fighter.id)->code;
	return value;
}

// A fighter the roster lacks reads as -1, which the codec fits.
picks::SfxtFighter FighterFrom(const json& value, int id)
{
	return {id, value.value("costume", 0), value.value("colour", 0), GemChoiceFrom(value)};
}

// The stage's floors in the file: "all", or a fixed floor's number. A number the stage offers no fixed floor for (a file
// from before the floor choice wrote 0 for a one-floor stage) reads as all floors.
constexpr const char* kAllFloorsWord = "all";

json FloorsJson(roster::Floors floors)
{
	return floors.AllFloors() ? json(kAllFloorsWord) : json(floors.StartingFloor());
}

std::int64_t StageFromJson(const json& stage)
{
	const int id = roster::StageIdOf(stage.value("code", std::string()).c_str());
	const json floor = stage.value("floor", json(kAllFloorsWord));
	const std::int64_t fixed = floor.is_number_integer() ? roster::StageChoice(id, roster::Floors::Fixed(floor.get<int>())) : -1;
	return fixed >= 0 ? fixed : roster::StageChoice(id, roster::Floors::All());
}

std::int64_t FittedStage(std::int64_t stage)
{
	return stage == catalog::kRandomStage || roster::StageFloorOf(stage) ? stage : catalog::VersusStageChoices().front();
}

// The codec's repair: a fighter it puts in place of an unknown one or a twin partner carries its own No gems; in the
// player's pick it is a fighter newly picked, in the default look (LookIn).
picks::SfxtTeam FittedTeam(const picks::SfxtTeam& team)
{
	picks::SfxtTeam fitted = picks::Fitted(team);
	for (picks::SfxtFighter picks::SfxtTeam::*member : {&picks::SfxtTeam::point, &picks::SfxtTeam::partner})
		if ((fitted.*member).id != (team.*member).id) fitted.*member = LookIn({}, (fitted.*member).id);
	return fitted;
}

PlayerPick Fitted(const PlayerPick& pick)
{
	return {FittedTeam(pick.team), FittedStage(pick.stage), pick.random};
}

// A look the roster's fighter can wear: its own costumes, the colours every costume has.
std::optional<picks::SfxtFighter> FittedLook(const picks::SfxtFighter& look)
{
	const roster::Fighter* fighter = roster::FighterAt(look.id);
	if (!fighter) return std::nullopt;
	const bool fits = look.costume >= 0 && look.costume < fighter->costumes && look.colour >= 0 && look.colour < looks::kColourChoices;
	return fits ? look : picks::SfxtFighter{look.id, 0, 0, look.gems};
}

// The name cut to kGemSetNameBytes, never inside a UTF-8 sequence: the cut backs up to the byte that starts one.
std::string NameCut(const std::string& name)
{
	std::size_t cut = std::min(name.size(), kGemSetNameBytes);
	while (cut > 0 && cut < name.size() && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut;
	return name.substr(0, cut);
}

bool EmptySet(const GemSet& set)
{
	return set.name.empty() && set.unit == gems::kEmptyUnit;
}

bool EmptySets(const FighterGemSets& sets)
{
	return std::all_of(sets.begin(), sets.end(), EmptySet);
}

// One set as the file holds it: {} when empty, else its name (left out when empty) and its gem ids (left out when none).
json GemSetJson(const GemSet& set)
{
	json value = json::object();
	if (!set.name.empty()) value["name"] = set.name;
	if (set.unit != gems::kEmptyUnit) {
		json ids = json::array();
		for (const std::uint16_t id : set.unit)
			if (id != gems::kNoGem) ids.push_back(id);
		value["gems"] = ids;
	}
	return value;
}

// Every fighter that has a set, by the fighter's code: five entries each.
json GemSetsJson(const GemSets& sets)
{
	json value = json::object();
	for (const auto& [id, fighterSets] : sets) {
		if (EmptySets(fighterSets)) continue;
		json entries = json::array();
		for (const GemSet& set : fighterSets) entries.push_back(GemSetJson(set));
		value[roster::FighterAt(id)->code] = entries;
	}
	return value;
}

// A set's gem ids as a unit: packed, and empty when they are not ids in a unit the game's rules allow.
gems::Unit UnitFrom(const json& ids)
{
	if (!ids.is_array() || ids.size() > gems::kUnitSlots) return gems::kEmptyUnit;
	gems::Unit unit = gems::kEmptyUnit;
	for (std::size_t slot = 0; slot < ids.size(); ++slot) {
		if (!ids[slot].is_number_integer()) return gems::kEmptyUnit;
		const std::int64_t id = ids[slot].get<std::int64_t>();
		if (id < 0 || id >= gems::kNoGem) return gems::kEmptyUnit;
		unit[slot] = static_cast<std::uint16_t>(id);
	}
	unit = gems::Packed(unit);
	return gems::Check(unit) == gems::UnitProblem::None ? unit : gems::kEmptyUnit;
}

// One entry of the file: a name that is not a string is no name, gems that are not a unit are none; an entry that is
// not an object is an empty set.
GemSet GemSetFrom(const json& entry)
{
	GemSet set;
	if (!entry.is_object()) return set;
	if (const auto name = entry.find("name"); name != entry.end() && name->is_string()) set.name = NameCut(name->get<std::string>());
	if (const auto ids = entry.find("gems"); ids != entry.end()) set.unit = UnitFrom(*ids);
	return set;
}

// The file's sets: a fighter the roster lacks, or whose entries are not an array, is skipped; entries past five are
// dropped; a fighter whose five are all empty is not kept.
GemSets GemSetsFrom(const json& value)
{
	GemSets sets;
	if (!value.is_object()) return sets;
	for (const auto& [code, entries] : value.items()) {
		const int fighter = roster::FighterIdOf(code.c_str());
		if (!roster::FighterAt(fighter) || !entries.is_array()) continue;
		FighterGemSets fighterSets;
		for (std::size_t i = 0; i < fighterSets.size() && i < entries.size(); ++i) fighterSets[i] = GemSetFrom(entries[i]);
		if (!EmptySets(fighterSets)) sets[fighter] = fighterSets;
	}
	return sets;
}

// The overlay section's key, as SFV's picks are "sfvPicks".
constexpr const char* kSection = "sfxtPicks";

std::filesystem::path s_rigFile; // UseRigPickFile's, set in DllMain before any use

// What is stored, and the dummy's pick as the picker reads it (its team, or the player's, on the player's stage).
struct Store {
	StoredPicks stored;
	PlayerPick dummy;
	bool writable = true; // false: the settings could not be read, so this run's picks never replace them
};

// Hands the stored picks to the settings' writer, unless the settings could not be read.
void Persist(const Store& store)
{
	if (store.writable) settings::QueueOverlay({{kSection, PickJson(store.stored)}});
}

void FollowDummy(Store& store)
{
	store.dummy = {store.stored.dummy.value_or(store.stored.pick.team), store.stored.pick.stage, false};
}

json LooksJson(const Looks& looks)
{
	json value = json::object();
	for (const auto& [id, look] : looks) value[roster::FighterAt(id)->code] = LookJson(look);
	return value;
}

Looks LooksFrom(const json& value)
{
	Looks looks;
	for (const auto& [code, look] : value.items()) {
		if (const auto fitted = FittedLook(FighterFrom(look, roster::FighterIdOf(code.c_str())))) looks[fitted->id] = *fitted;
	}
	return looks;
}

// The pick at the first use: a test rig's pick file (a lab build's, UseRigPickFile: taken, then removed), else the
// settings' own.
Store Load()
{
	Store store{{Fitted({}), {}}, {}, true};
	if (std::ifstream file{s_rigFile, std::ios::binary}; !s_rigFile.empty() && file) {
		std::stringstream text;
		text << file.rdbuf();
		file.close();
		store.stored = PickFromJson(nlohmann::json::parse(text.str(), nullptr, false));
		std::error_code ignored;
		std::filesystem::remove(s_rigFile, ignored);
		Persist(store);
		sfxt::Log("picks: the rig's pick file is taken into the settings");
		return store;
	}
	std::string error;
	const std::optional<json> overlay = settings::ReadSaved(settings::Store(), settings::View::Overlay, error);
	if (!overlay) {
		sfxt::Log("picks: the saved picks could not be read (%s); this run starts without them and does not write them", error.c_str());
		store.writable = false;
		return store;
	}
	if (const auto saved = overlay->find(kSection); saved != overlay->end()) store.stored = PickFromJson(*saved);
	return store;
}

Store& Stored()
{
	static Store store = [] {
		Store loaded = Load();
		FollowDummy(loaded);
		return loaded;
	}();
	return store;
}

} // namespace

void UseRigPickFile(std::filesystem::path file)
{
	s_rigFile = std::move(file);
}

bool operator==(const PlayerPick& a, const PlayerPick& b)
{
	return a.team == b.team && a.stage == b.stage && a.random == b.random;
}

const PlayerPick& CurrentPick(Whose whose)
{
	Store& store = Stored();
	return whose == Whose::Player ? store.stored.pick : store.dummy;
}

const PlayerPick& SetPick(const PlayerPick& pick, Whose whose)
{
	Store& store = Stored();
	StoredPicks next = store.stored;
	const PlayerPick fitted = Fitted(pick);
	if (whose == Whose::Player) next.pick = fitted;
	else next.dummy = fitted.team;
	Looks& looks = whose == Whose::Player ? next.looks : next.dummyLooks;
	for (const picks::SfxtFighter& member : {fitted.team.point, fitted.team.partner}) looks[member.id] = member;
	if (next != store.stored) {
		store.stored = std::move(next);
		FollowDummy(store);
		Persist(store);
	}
	return CurrentPick(whose);
}

const Looks& RememberedLooks(Whose whose)
{
	const StoredPicks& stored = Stored().stored;
	return whose == Whose::Player ? stored.looks : stored.dummyLooks;
}

picks::SfxtFighter LookIn(const Looks& looks, int fighter)
{
	const auto found = looks.find(fighter);
	return found == looks.end() ? picks::SfxtFighter{fighter, 0, 0, gems::kDefaultChoice} : found->second;
}

const FighterGemSets& GemSetsOf(int fighter)
{
	const GemSets& sets = Stored().stored.gemSets;
	const auto found = sets.find(fighter);
	if (found != sets.end()) return found->second;
	static const FighterGemSets empty{};
	return empty;
}

std::string OwnSetLabel(int index)
{
	return "My set " + std::to_string(index + 1);
}

bool SetGemSet(int fighter, int index, const GemSet& set)
{
	if (index < 0 || index >= gems::kOwnSets || !roster::FighterAt(fighter)) return false;
	const gems::Unit unit = gems::Packed(set.unit);
	if (gems::Check(unit) != gems::UnitProblem::None) return false;
	Store& store = Stored();
	StoredPicks next = store.stored;
	FighterGemSets& sets = next.gemSets[fighter];
	sets[index] = {NameCut(set.name), unit};
	if (EmptySets(sets)) next.gemSets.erase(fighter);
	if (next == store.stored) return true;
	store.stored = std::move(next);
	Persist(store);
	return true;
}

json PickJson(const StoredPicks& stored)
{
	const PlayerPick& pick = stored.pick;
	json value = {{"point", FighterJson(pick.team.point)}, {"partner", FighterJson(pick.team.partner)}, {"random", pick.random}};
	if (pick.stage == catalog::kRandomStage) value["stage"] = kRandomStageWord;
	else if (const std::optional<roster::StageFloor> stage = roster::StageFloorOf(pick.stage))
		value["stage"] = {{"code", roster::StageAt(stage->stage)->code}, {"floor", FloorsJson(stage->floors)}};
	value["looks"] = LooksJson(stored.looks);
	if (stored.dummy)
		value["dummy"] = {{"point", FighterJson(stored.dummy->point)}, {"partner", FighterJson(stored.dummy->partner)},
			{"looks", LooksJson(stored.dummyLooks)}};
	if (const json gemSets = GemSetsJson(stored.gemSets); !gemSets.empty()) value["gemSets"] = gemSets;
	return value;
}

StoredPicks PickFromJson(const json& value)
{
	if (!value.is_object()) return {Fitted({}), {}};
	StoredPicks stored;
	PlayerPick& pick = stored.pick;
	try {
		const auto member = [](const json& team, const char* key) {
			const json fighter = team.value(key, json::object());
			return FighterFrom(fighter, roster::FighterIdOf(fighter.value("fighter", std::string()).c_str()));
		};
		pick.team.point = member(value, "point");
		pick.team.partner = member(value, "partner");
		pick.random = value.value("random", false);
		const json stage = value.value("stage", json::object());
		pick.stage = stage == kRandomStageWord ? catalog::kRandomStage :
			stage.is_object() ? StageFromJson(stage) : -1;
		stored.looks = LooksFrom(value.value("looks", json::object()));
		if (const json dummy = value.value("dummy", json::object()); !dummy.empty()) {
			stored.dummy = FittedTeam(picks::SfxtTeam{member(dummy, "point"), member(dummy, "partner")});
			stored.dummyLooks = LooksFrom(dummy.value("looks", json::object()));
		}
		stored.gemSets = GemSetsFrom(value.value("gemSets", json::object()));
	} catch (const json::exception&) {
		return {Fitted({}), {}};
	}
	pick = Fitted(pick);
	return stored;
}

} // namespace sfxte
