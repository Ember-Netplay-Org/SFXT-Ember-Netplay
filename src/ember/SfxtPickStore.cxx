// The player's pick across sessions (SfxtPickStore.hxx).
#include "ember/SfxtPickStore.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSettings.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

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

// The overlay section's key, as SFV's picks are "sfvPicks".
constexpr const char* kSection = "sfxtPicks";

// A pick file an earlier build or a test rig left beside the settings.
std::filesystem::path PickFile()
{
	return std::filesystem::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"sfxt-pick.json";
}

struct Store {
	StoredPicks stored;
	bool writable = true; // false: the settings could not be read, so this run's picks never replace them
};

// The pick at the first use: a pick file left beside the settings (taken, then removed), else the settings' own.
Store Load()
{
	Store store{{Fitted({}), {}}, true};
	if (std::ifstream file{PickFile(), std::ios::binary}) {
		std::stringstream text;
		text << file.rdbuf();
		file.close();
		store.stored = PickFromJson(nlohmann::json::parse(text.str(), nullptr, false));
		std::error_code ignored;
		std::filesystem::remove(PickFile(), ignored);
		settings::QueueOverlay({{kSection, PickJson(store.stored)}});
		sfxt::Log("picks: the pick file beside the settings is taken into them");
		return store;
	}
	json overlay;
	std::string error;
	if (!settings::Store().LoadOverlay(overlay, error)) {
		sfxt::Log("picks: the saved picks could not be read (%s); this run starts without them and does not write them", error.c_str());
		store.writable = false;
		return store;
	}
	if (const auto saved = overlay.find(kSection); saved != overlay.end()) store.stored = PickFromJson(*saved);
	return store;
}

Store& Stored()
{
	static Store store = Load();
	return store;
}

} // namespace

bool operator==(const PlayerPick& a, const PlayerPick& b)
{
	return a.team == b.team && a.stage == b.stage && a.random == b.random;
}

const PlayerPick& CurrentPick()
{
	return Stored().stored.pick;
}

const PlayerPick& SetPick(const PlayerPick& pick)
{
	Store& store = Stored();
	StoredPicks next{Fitted(pick), store.stored.looks};
	for (const picks::SfxtFighter& member : {next.pick.team.point, next.pick.team.partner}) next.looks[member.id] = member;
	if (next.pick == store.stored.pick && next.looks == store.stored.looks) return store.stored.pick;
	store.stored = std::move(next);
	if (store.writable) settings::QueueOverlay({{kSection, PickJson(store.stored)}});
	return store.stored.pick;
}

const Looks& RememberedLooks()
{
	return Stored().stored.looks;
}

picks::SfxtFighter LookIn(const Looks& looks, int fighter)
{
	const auto found = looks.find(fighter);
	return found == looks.end() ? picks::SfxtFighter{fighter, 0, 0} : found->second;
}

json PickJson(const StoredPicks& stored)
{
	const PlayerPick& pick = stored.pick;
	json value = {{"point", FighterJson(pick.team.point)}, {"partner", FighterJson(pick.team.partner)}, {"gems", pick.team.gems},
		{"random", pick.random}};
	if (pick.stage == catalog::kRandomStage) value["stage"] = kRandomStageWord;
	else if (const std::optional<roster::StageFloor> stage = roster::VersusStageOf(pick.stage))
		value["stage"] = {{"code", roster::StageAt(stage->stage)->code}, {"floor", FloorsJson(stage->floors)}};
	json looks = json::object();
	for (const auto& [id, look] : stored.looks) looks[roster::FighterAt(id)->code] = LookJson(look);
	value["looks"] = std::move(looks);
	return value;
}

StoredPicks PickFromJson(const json& value)
{
	if (!value.is_object()) return {Fitted({}), {}};
	StoredPicks stored;
	PlayerPick& pick = stored.pick;
	try {
		const auto member = [&value](const char* key) {
			const json fighter = value.value(key, json::object());
			return FighterFrom(fighter, roster::FighterIdOf(fighter.value("fighter", std::string()).c_str()));
		};
		pick.team.point = member("point");
		pick.team.partner = member("partner");
		pick.team.gems = value.value("gems", picks::kGemsOff);
		pick.random = value.value("random", false);
		const json stage = value.value("stage", json::object());
		pick.stage = stage == kRandomStageWord ? catalog::kRandomStage :
			stage.is_object() ? StageFromJson(stage) : -1;
		const json looks = value.value("looks", json::object());
		for (const auto& [code, look] : looks.items()) {
			if (const auto fitted = FittedLook(FighterFrom(look, roster::FighterIdOf(code.c_str())))) stored.looks[fitted->id] = *fitted;
		}
	} catch (const json::exception&) {
		return {Fitted({}), {}};
	}
	pick = Fitted(pick);
	return stored;
}

} // namespace sfxte
