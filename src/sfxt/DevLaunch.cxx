// The developer's Versus from switches (DevLaunch.hxx). Derived from FRaccie's ForceMatch (Match.cxx), MIT.
#include "DevLaunch.hxx"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#include "Guests.hxx"
#include "PolledFile.hxx"
#include "Sfxt.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"

namespace sfxt::devlaunch {

namespace {

std::optional<game::BattleLaunch> s_launch;

std::array<char, 4> Code(const char* text) {
	std::array<char, 4> code{};
	strncpy_s(code.data(), code.size(), text, _TRUNCATE);
	return code;
}

// "RYU/1/1": costume and colour file from 1, as the game's request counts them; Ember's launch counts from 0. A fourth
// number is the palette value painted on every cluster of the custom colour (file 2): "RYU/1/2/5".
game::LaunchFighter Fighter(const char* item) {
	char code[8] = {};
	int costume = 1, colour = 1, paint = 0;
	sscanf_s(item, "%7[^/]/%d/%d/%d", code, static_cast<unsigned>(sizeof code), &costume, &colour, &paint);
	if (guests::IsGuest(code)) costume = 1; // their only costume
	return {Code(code), costume - 1, colour - 1, paint};
}

} // namespace

bool Configure() {
	const char* picks = getenv("SFXT_FORCE_PICKS");
	if (!picks || !*picks) return false;
	game::BattleLaunch launch;
	char list[128];
	strncpy_s(list, picks, _TRUNCATE);
	char* next = nullptr;
	int slot = 0;
	for (char* item = strtok_s(list, ",", &next); item && slot < 4; item = strtok_s(nullptr, ",", &next), ++slot) {
		game::LaunchTeam& team = launch.teams[static_cast<size_t>(slot / 2)];
		(slot & 1 ? team.partner : team.point) = Fighter(item);
	}
	char stage[8] = "UWZ";
	if (const char* text = getenv("SFXT_FORCE_STAGE")) sscanf_s(text, "%7[^/]/%d", stage, static_cast<unsigned>(sizeof stage), &launch.floor);
	launch.stage = Code(stage);
	if (const char* rules = getenv("SFXT_FORCE_RULES")) sscanf_s(rules, "%d/%d", &launch.rounds, &launch.roundSeconds);
	const char* seed = getenv("SFXT_FORCE_SEED");
	launch.seed = seed ? static_cast<uint32_t>(strtoul(seed, nullptr, 16)) : 0x5EED0000u;
	if (const std::optional<game::LaunchRefusal> refusal = game::CheckLaunch(launch)) {
		Log("match: the developer launch %s is refused: %s", picks, game::Describe(*refusal));
		return false;
	}
	s_launch = launch;
	Log("match: developer launch %s on %s/%d, %d round(s) of %d s, seed %08x", picks, stage, launch.floor, launch.rounds,
		launch.roundSeconds, launch.seed);
	return true;
}

void Frame() {
	if (!s_launch) return;
	if (game::MainMenuInFront() && !game::LaunchArmed())
		if (const std::optional<game::LaunchRefusal> refusal = game::ArmLaunch(*s_launch)) {
			static bool told;
			if (!told) Log("match: the developer launch cannot be armed: %s", game::Describe(*refusal));
			told = true;
		}
	static PolledFile commands(L"command.txt");
	const std::optional<std::string> command = commands.Take();
	if (!command) return;
	Log("match: developer command \"%s\"", command->c_str());
	if (command->rfind("versus", 0) == 0) game::EnterVersus();
	else if (command->rfind("leave", 0) == 0) game::RequestLeaveBattle(game::LeaveReason::Developer);
}

} // namespace sfxt::devlaunch
