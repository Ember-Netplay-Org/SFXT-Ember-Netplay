// The player's pick across sessions (SfxtPickStore.hxx).
#include "ember/SfxtPickStore.hxx"

#include "ember/SfxtCatalog.hxx"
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

json FighterJson(const picks::SfxtFighter& fighter)
{
	return {{"fighter", roster::FighterAt(fighter.id)->code}, {"costume", fighter.costume}, {"colour", fighter.colour}};
}

// A fighter the roster lacks reads as -1, which the codec fits.
picks::SfxtFighter FighterFrom(const json& value)
{
	return {roster::FighterIdOf(value.value("fighter", std::string()).c_str()), value.value("costume", 0), value.value("colour", 0)};
}

std::int64_t FittedStage(std::int64_t stage)
{
	return roster::VersusStageOf(stage) ? stage : catalog::VersusStageChoices().front();
}

PlayerPick Fitted(const PlayerPick& pick)
{
	return {picks::Fitted(pick.team), FittedStage(pick.stage)};
}

std::filesystem::path PickFile()
{
	return std::filesystem::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"sfxt-pick.json";
}

PlayerPick Load()
{
	std::ifstream file(PickFile(), std::ios::binary);
	if (!file) return Fitted({});
	std::stringstream text;
	text << file.rdbuf();
	return PickFromJson(text.str());
}

// Through a temporary file and a rename, so a crash mid-write leaves the last pick.
void Save(const PlayerPick& pick)
{
	const std::filesystem::path path = PickFile(), temporary = path.wstring() + L".new";
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	{
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		if (!(file << PickJson(pick))) return;
	}
	std::filesystem::rename(temporary, path, error);
}

PlayerPick& Stored()
{
	static PlayerPick pick = Load();
	return pick;
}

} // namespace

bool operator==(const PlayerPick& a, const PlayerPick& b)
{
	return a.team == b.team && a.stage == b.stage;
}

const PlayerPick& CurrentPick()
{
	return Stored();
}

const PlayerPick& SetPick(const PlayerPick& pick)
{
	PlayerPick& stored = Stored();
	const PlayerPick fitted = Fitted(pick);
	if (fitted == stored) return stored;
	stored = fitted;
	Save(stored);
	return stored;
}

std::string PickJson(const PlayerPick& pick)
{
	const std::optional<roster::StageFloor> stage = roster::VersusStageOf(pick.stage);
	json value = {{"point", FighterJson(pick.team.point)}, {"partner", FighterJson(pick.team.partner)}, {"gems", pick.team.gems}};
	if (stage) value["stage"] = {{"code", roster::StageAt(stage->stage)->code}, {"floor", stage->floor}};
	return value.dump(1, '\t');
}

PlayerPick PickFromJson(const std::string& text)
{
	const json value = json::parse(text, nullptr, false);
	if (!value.is_object()) return Fitted({});
	PlayerPick pick;
	try {
		pick.team.point = FighterFrom(value.value("point", json::object()));
		pick.team.partner = FighterFrom(value.value("partner", json::object()));
		pick.team.gems = value.value("gems", picks::kGemsOff);
		const json stage = value.value("stage", json::object());
		pick.stage = roster::StageChoice(roster::StageIdOf(stage.value("code", std::string()).c_str()), stage.value("floor", 0));
	} catch (const json::exception&) {
		return Fitted({});
	}
	return Fitted(pick);
}

} // namespace sfxte
