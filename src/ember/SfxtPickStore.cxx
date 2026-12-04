// The player's pick across sessions (SfxtPickStore.hxx).
#include "ember/SfxtPickStore.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"

#include "netplay/SettingsStore.hxx"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

namespace sfxte {

namespace {

using nlohmann::json;

// The Random stage's word in the file, where a stage's code would be.
constexpr const char* kRandomStageWord = "random";

json LookJson(const picks::SfxtFighter& fighter)
{
	return {{"costume", fighter.costume}, {"colour", fighter.colour}};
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
	return {id, value.value("costume", 0), value.value("colour", 0)};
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
	return stage == catalog::kRandomStage || roster::VersusStageOf(stage) ? stage : catalog::VersusStageChoices().front();
}

PlayerPick Fitted(const PlayerPick& pick)
{
	return {picks::Fitted(pick.team), FittedStage(pick.stage), pick.random};
}

// A look the roster's fighter can wear: its own costumes, the colours every costume has.
std::optional<picks::SfxtFighter> FittedLook(const picks::SfxtFighter& look)
{
	const roster::Fighter* fighter = roster::FighterAt(look.id);
	if (!fighter) return std::nullopt;
	const bool fits = look.costume >= 0 && look.costume < fighter->costumes && look.colour >= 0 && look.colour < looks::kColourChoices;
	return fits ? look : picks::SfxtFighter{look.id, 0, 0};
}

std::filesystem::path PickFile()
{
	return std::filesystem::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"sfxt-pick.json";
}

StoredPicks Load()
{
	std::ifstream file(PickFile(), std::ios::binary);
	if (!file) return {Fitted({}), {}};
	std::stringstream text;
	text << file.rdbuf();
	return PickFromJson(text.str());
}

// Through a temporary file and a rename, so a crash mid-write leaves the last pick.
void Save(const StoredPicks& stored)
{
	const std::filesystem::path path = PickFile(), temporary = path.wstring() + L".new";
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	{
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		if (!(file << PickJson(stored))) return;
	}
	std::filesystem::rename(temporary, path, error);
}

// What is stored, and the dummy's pick as the picker reads it (its team, or the player's, on the player's stage).
struct Store {
	StoredPicks stored;
	PlayerPick dummy;
};

void FollowDummy(Store& store)
{
	store.dummy = {store.stored.dummy.value_or(store.stored.pick.team), store.stored.pick.stage, false};
}

Store& TheStore()
{
	static Store store = [] {
		Store loaded{Load(), {}};
		FollowDummy(loaded);
		return loaded;
	}();
	return store;
}

bool Same(const StoredPicks& a, const StoredPicks& b)
{
	return a.pick == b.pick && a.looks == b.looks && a.dummy == b.dummy && a.dummyLooks == b.dummyLooks;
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

} // namespace

bool operator==(const PlayerPick& a, const PlayerPick& b)
{
	return a.team == b.team && a.stage == b.stage && a.random == b.random;
}

const PlayerPick& CurrentPick(Whose whose)
{
	Store& store = TheStore();
	return whose == Whose::Player ? store.stored.pick : store.dummy;
}

const PlayerPick& SetPick(const PlayerPick& pick, Whose whose)
{
	Store& store = TheStore();
	StoredPicks next = store.stored;
	const PlayerPick fitted = Fitted(pick);
	if (whose == Whose::Player) next.pick = fitted;
	else next.dummy = fitted.team;
	Looks& looks = whose == Whose::Player ? next.looks : next.dummyLooks;
	for (const picks::SfxtFighter& member : {fitted.team.point, fitted.team.partner}) looks[member.id] = member;
	if (!Same(next, store.stored)) {
		store.stored = std::move(next);
		FollowDummy(store);
		Save(store.stored);
	}
	return CurrentPick(whose);
}

const Looks& RememberedLooks(Whose whose)
{
	const StoredPicks& stored = TheStore().stored;
	return whose == Whose::Player ? stored.looks : stored.dummyLooks;
}

picks::SfxtFighter LookIn(const Looks& looks, int fighter)
{
	const auto found = looks.find(fighter);
	return found == looks.end() ? picks::SfxtFighter{fighter, 0, 0} : found->second;
}

std::string PickJson(const StoredPicks& stored)
{
	const PlayerPick& pick = stored.pick;
	json value = {{"point", FighterJson(pick.team.point)}, {"partner", FighterJson(pick.team.partner)}, {"gems", pick.team.gems},
		{"random", pick.random}};
	if (pick.stage == catalog::kRandomStage) value["stage"] = kRandomStageWord;
	else if (const std::optional<roster::StageFloor> stage = roster::VersusStageOf(pick.stage))
		value["stage"] = {{"code", roster::StageAt(stage->stage)->code}, {"floor", FloorsJson(stage->floors)}};
	value["looks"] = LooksJson(stored.looks);
	if (stored.dummy)
		value["dummy"] = {{"point", FighterJson(stored.dummy->point)}, {"partner", FighterJson(stored.dummy->partner)},
			{"looks", LooksJson(stored.dummyLooks)}};
	return value.dump(1, '\t');
}

StoredPicks PickFromJson(const std::string& text)
{
	const json value = json::parse(text, nullptr, false);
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
		pick.team.gems = value.value("gems", picks::kGemsOff);
		pick.random = value.value("random", false);
		const json stage = value.value("stage", json::object());
		pick.stage = stage == kRandomStageWord ? catalog::kRandomStage :
			stage.is_object() ? StageFromJson(stage) : -1;
		stored.looks = LooksFrom(value.value("looks", json::object()));
		if (const json dummy = value.value("dummy", json::object()); !dummy.empty()) {
			stored.dummy = picks::Fitted({member(dummy, "point"), member(dummy, "partner"), picks::kGemsOff});
			stored.dummyLooks = LooksFrom(dummy.value("looks", json::object()));
		}
	} catch (const json::exception&) {
		return {Fitted({}), {}};
	}
	pick = Fitted(pick);
	return stored;
}

} // namespace sfxte
