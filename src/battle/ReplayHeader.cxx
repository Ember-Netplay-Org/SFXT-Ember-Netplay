// The replay file's header record as JSON (ReplayFile.hxx): readable in any text view of the file's first bytes, and
// read back strictly: every field there, of its type and range.
//   {"product": "SFxT Ember", "version": "...", "build": "sfxt/...", "exe": "...", "data": "patch=...", "battle": "...",
//    "startedAt": 1764961200, "teams": [{"point": 3, "partner": 7}, {...}], "stageChoice": 12, "gameRule": 0,
//    "launch": {"teams": [{"point": F, "partner": F}, {...}], "stage": "UWZ", "floors": "all" or n,
//               "rounds": 3, "roundSeconds": 99, "seed": 305419896, "bgm": "stage"}}
// with each fighter F {"code": "RYU", "costume": 0, "colour": 0, "palette": [10 ids], "gems": [5 ids], "voice": 0}; a
// fighter's "voice" may be absent in a replay recorded before it existed (the character's own voice, Voice::Default).
#include "battle/ReplayFile.hxx"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <utility>

namespace sfxt::replay {

namespace {

using nlohmann::json;

constexpr char kAllFloors[] = "all";
constexpr char kStageTheme[] = "stage";

template <class Int>
bool ReadInt(const json& value, Int* out)
{
	if (value.is_number_unsigned()) {
		const std::uint64_t read = value.get<std::uint64_t>();
		if (!std::in_range<Int>(read)) return false;
		*out = static_cast<Int>(read);
		return true;
	}
	if (!value.is_number_integer()) return false;
	const std::int64_t read = value.get<std::int64_t>();
	if (!std::in_range<Int>(read)) return false;
	*out = static_cast<Int>(read);
	return true;
}

const json* Member(const json& object, const char* key)
{
	if (!object.is_object()) return nullptr;
	const auto it = object.find(key);
	return it == object.end() ? nullptr : &*it;
}

template <class Int>
bool ReadNumber(const json& object, const char* key, Int* out)
{
	const json* value = Member(object, key);
	return value && ReadInt(*value, out);
}

bool ReadText(const json& object, const char* key, std::string* out)
{
	const json* value = Member(object, key);
	if (!value || !value->is_string()) return false;
	*out = value->get<std::string>();
	return true;
}

template <class Int, std::size_t N>
bool ReadNumbers(const json& object, const char* key, std::array<Int, N>* out)
{
	const json* value = Member(object, key);
	if (!value || !value->is_array() || value->size() != N) return false;
	for (std::size_t i = 0; i < N; ++i) {
		if (!ReadInt((*value)[i], &(*out)[i])) return false;
	}
	return true;
}

// A two-entry array, one per side.
const json* Sides(const json& object, const char* key)
{
	const json* value = Member(object, key);
	return value && value->is_array() && value->size() == 2 ? value : nullptr;
}

// A fighter's or stage's three letters.
std::string CodeText(const std::array<char, 4>& code)
{
	return std::string(code.data(), strnlen(code.data(), 3));
}

bool ReadCode(const json& object, const char* key, std::array<char, 4>* out)
{
	std::string text;
	if (!ReadText(object, key, &text) || text.size() != 3) return false;
	*out = {text[0], text[1], text[2], '\0'};
	return true;
}

json FighterJson(const game::LaunchFighter& fighter)
{
	return {{"code", CodeText(fighter.code)}, {"costume", fighter.costume}, {"colour", fighter.colour}, {"palette", fighter.palette},
		{"gems", fighter.gems}, {"voice", static_cast<std::uint8_t>(fighter.voice)}};
}

bool ReadFighter(const json& object, const char* key, game::LaunchFighter* out)
{
	const json* value = Member(object, key);
	if (!value || !ReadCode(*value, "code", &out->code) || !ReadNumber(*value, "costume", &out->costume) ||
		!ReadNumber(*value, "colour", &out->colour) || !ReadNumbers(*value, "palette", &out->palette) ||
		!ReadNumbers(*value, "gems", &out->gems))
		return false;
	// A replay from before the field existed really played with the character's own voice; a present value must be one
	// the game has.
	out->voice = game::Voice::Default;
	if (const json* voice = Member(*value, "voice")) {
		int read = 0;
		if (!ReadInt(*voice, &read) || read < 0) return false;
		const std::optional<game::Voice> named = game::VoiceFrom(static_cast<std::uint32_t>(read));
		if (!named) return false;
		out->voice = *named;
	}
	return true;
}

const char* BgmText(game::BgmRule rule)
{
	switch (rule) {
	case game::BgmRule::StageTheme: return kStageTheme;
	}
	return kStageTheme;
}

json LaunchJson(const game::BattleLaunch& launch)
{
	json teams = json::array();
	for (const game::LaunchTeam& team : launch.teams) teams.push_back({{"point", FighterJson(team.point)}, {"partner", FighterJson(team.partner)}});
	return {{"teams", std::move(teams)}, {"stage", CodeText(launch.stage)},
		{"floors", launch.floors.AllFloors() ? json(kAllFloors) : json(launch.floors.StartingFloor())}, {"rounds", launch.rounds},
		{"roundSeconds", launch.roundSeconds}, {"seed", launch.seed}, {"bgm", BgmText(launch.bgm)}};
}

bool ReadFloors(const json& object, game::Floors* out)
{
	const json* value = Member(object, "floors");
	if (!value) return false;
	if (value->is_string()) {
		if (value->get<std::string>() != kAllFloors) return false;
		*out = game::Floors::All();
		return true;
	}
	int floor = 0;
	if (!ReadInt(*value, &floor) || floor < 0) return false;
	*out = game::Floors::Fixed(floor);
	return true;
}

bool ReadLaunch(const json& object, game::BattleLaunch* out)
{
	const json* value = Member(object, "launch");
	const json* teams = value ? Sides(*value, "teams") : nullptr;
	if (!teams) return false;
	for (std::size_t side = 0; side < 2; ++side) {
		if (!ReadFighter((*teams)[side], "point", &out->teams[side].point) || !ReadFighter((*teams)[side], "partner", &out->teams[side].partner))
			return false;
	}
	std::string bgm;
	if (!ReadCode(*value, "stage", &out->stage) || !ReadFloors(*value, &out->floors) || !ReadNumber(*value, "rounds", &out->rounds) ||
		!ReadNumber(*value, "roundSeconds", &out->roundSeconds) || !ReadNumber(*value, "seed", &out->seed) || !ReadText(*value, "bgm", &bgm) ||
		bgm != kStageTheme)
		return false;
	out->bgm = game::BgmRule::StageTheme;
	return true;
}

} // namespace

std::string HeaderJson(const Header& header)
{
	json teams = json::array();
	for (const TeamPicks& team : header.teams) teams.push_back({{"point", team.point}, {"partner", team.partner}});
	const json value = {{"product", header.product}, {"version", header.version}, {"build", header.copy.build}, {"exe", header.copy.exe},
		{"data", header.copy.data}, {"battle", header.copy.battle}, {"startedAt", header.startedAt}, {"teams", std::move(teams)}, {"stageChoice", header.stageChoice},
		{"gameRule", header.gameRule}, {"launch", LaunchJson(header.launch)}};
	// A text that is not UTF-8 (none is expected: Ember's version, ids and codes) is written with its bad bytes replaced.
	return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

bool HeaderFromJson(std::string_view text, Header* out)
{
	const json value = json::parse(text, nullptr, false);
	if (value.is_discarded() || !value.is_object()) return false;
	Header header;
	const json* teams = Sides(value, "teams");
	if (!teams || !ReadText(value, "product", &header.product) || !ReadText(value, "version", &header.version) ||
		!ReadText(value, "build", &header.copy.build) || !ReadText(value, "exe", &header.copy.exe) ||
		!ReadText(value, "data", &header.copy.data) || !ReadText(value, "battle", &header.copy.battle) ||
		!ReadNumber(value, "startedAt", &header.startedAt) || !ReadNumber(value, "stageChoice", &header.stageChoice) ||
		!ReadNumber(value, "gameRule", &header.gameRule) || !ReadLaunch(value, &header.launch))
		return false;
	for (std::size_t side = 0; side < 2; ++side) {
		if (!ReadNumber((*teams)[side], "point", &header.teams[side].point) || !ReadNumber((*teams)[side], "partner", &header.teams[side].partner))
			return false;
	}
	*out = std::move(header);
	return true;
}

} // namespace sfxt::replay
