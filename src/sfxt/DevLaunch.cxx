// The developer's Versus from switches and the harness's presses (DevLaunch.hxx). Derived from FRaccie's ForceMatch
// (Match.cxx), MIT.
#include "DevLaunch.hxx"

#include <windows.h>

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
// field is the customisation block: one palette id for every cluster ("RYU/1/2/5"), or the ten ids of a save slot
// separated by dots ("RYU/1/1/4.4.2.3.0.0.0.0.0.0").
std::optional<game::LaunchFighter> Fighter(const char* item) {
	char code[8] = {}, block[64] = {};
	int costume = 1, colour = 1;
	sscanf_s(item, "%7[^/]/%d/%d/%63s", code, static_cast<unsigned>(sizeof code), &costume, &colour, block,
		static_cast<unsigned>(sizeof block));
	if (guests::IsGuest(code)) costume = 1; // their only costume
	game::LaunchFighter fighter{Code(code), costume - 1, colour - 1, {}};
	int ids[game::kPaletteClusters] = {};
	const int read = sscanf_s(block, "%d.%d.%d.%d.%d.%d.%d.%d.%d.%d", &ids[0], &ids[1], &ids[2], &ids[3], &ids[4], &ids[5],
		&ids[6], &ids[7], &ids[8], &ids[9]);
	if (read != 0 && read != EOF && read != 1 && read != static_cast<int>(game::kPaletteClusters)) return std::nullopt;
	for (std::size_t cluster = 0; cluster < game::kPaletteClusters; ++cluster) {
		const int id = read == 1 ? ids[0] : ids[cluster]; // one id paints every cluster
		if (id < 0 || id > game::kMaxPaletteId) return std::nullopt;
		fighter.palette[cluster] = static_cast<std::uint8_t>(id);
	}
	return fighter;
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
		const std::optional<game::LaunchFighter> fighter = Fighter(item);
		if (!fighter) {
			Log("match: the developer launch's \"%s\" is not CODE/costume/colour[/ids]: refused", item);
			return false;
		}
		(slot & 1 ? team.partner : team.point) = *fighter;
	}
	// SFXT_FORCE_STAGE: CODE (all floors, the game's own default: floor 0, floors change after KO rounds) or CODE/<floor>
	// (that floor, fixed).
	char stage[8] = "UWZ";
	if (const char* text = getenv("SFXT_FORCE_STAGE")) {
		int floor = -1;
		sscanf_s(text, "%7[^/]/%d", stage, static_cast<unsigned>(sizeof stage), &floor);
		launch.floors = floor >= 0 ? game::Floors::Fixed(floor) : game::Floors::All();
	}
	launch.stage = Code(stage);
	// SFXT_FORCE_GEMS: up to five gem ids separated by dots ("312.6.26.509"), equipped by all four fighters (the lab's
	// gem coverage); ids from the game's gem table, unchecked here.
	if (const char* text = getenv("SFXT_FORCE_GEMS")) {
		game::Gems gems = game::kNoGems;
		int ids[5] = {-1, -1, -1, -1, -1};
		const int read = sscanf_s(text, "%d.%d.%d.%d.%d", &ids[0], &ids[1], &ids[2], &ids[3], &ids[4]);
		for (int i = 0; i < read && i < 5; ++i)
			if (ids[i] >= 0 && ids[i] < 0xFFFF) gems[static_cast<std::size_t>(i)] = static_cast<std::uint16_t>(ids[i]);
		for (game::LaunchTeam& team : launch.teams) team.point.gems = team.partner.gems = gems;
	}
	if (const char* rules = getenv("SFXT_FORCE_RULES")) sscanf_s(rules, "%d/%d", &launch.rounds, &launch.roundSeconds);
	// SFXT_FORCE_PAIRS=scramble|tag (game::PairLineupOfWord; "1" is Scramble): two humans a side, each playing one fighter
	// (docs/design/EMBER_2V2.md): four player records, all four fighters on screen (the game's Scramble) or one a side,
	// tagging. Unset or any other word: one human a side.
	const char* pairs = getenv("SFXT_FORCE_PAIRS");
	launch.lineup = pairs ? game::PairLineupOfWord(pairs).value_or(game::Lineup::Singles) : game::Lineup::Singles;
	const char* seed = getenv("SFXT_FORCE_SEED");
	launch.seed = seed ? static_cast<uint32_t>(strtoul(seed, nullptr, 16)) : 0x5EED0000u;
	if (const std::optional<game::LaunchRefusal> refusal = game::CheckLaunch(launch)) {
		Log("match: the developer launch %s is refused: %s", picks, game::Describe(*refusal));
		return false;
	}
	s_launch = launch;
	Log("match: developer launch %s on %s/%d%s, %d round(s) of %d s, seed %08x, %s", picks, stage, launch.floors.StartingFloor(),
		launch.floors.Change() ? " (all floors)" : " (fixed)", launch.rounds, launch.roundSeconds, launch.seed,
		game::Name(launch.lineup));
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

namespace {

std::string CleanForLog(std::string_view text) {
	const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
	while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
	while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
	constexpr std::size_t kMaxLogChars = 64;
	std::string out;
	out.reserve(text.size() < kMaxLogChars ? text.size() : kMaxLogChars);
	for (const char c : text) {
		if (out.size() >= kMaxLogChars) break;
		const unsigned char u = static_cast<unsigned char>(c);
		out.push_back(u >= 0x20 && u < 0x7F ? c : ' ');
	}
	return out;
}

// SFXT_PRESS=1 (unattended tests): <data dir>\press.txt holds a hex button mask (each e2e instance has its own
// SFXT_DATA_DIR). No window focus needed.
bool TakeTestPress(DWORD& mask) {
	static PolledFile* const file = PressEnabled() ? new PolledFile(L"press.txt") : nullptr;
	if (!file) return false;
	const std::optional<std::string> text = file->Take();
	if (!text) return false;
	const std::optional<std::uint32_t> parsed = ParseHexMask(*text);
	if (!parsed) {
		Log("match: test press ignored (malformed: \"%s\")", CleanForLog(*text).c_str());
		return false;
	}
	mask = static_cast<DWORD>(*parsed);
	Log("match: test press %08lx", mask);
	return true;
}

} // namespace

bool PressEnabled() {
	static const bool enabled = PressSwitchEnabled(getenv("SFXT_PRESS"));
	return enabled;
}

void PadFrame(DWORD* entries) {
	// A test press is held on pad 0 for 6 frames, pressed (and repeated) on the first.
	static DWORD pressMask = 0, pressFrames = 0;
	if (PressEnabled()) {
		if (!pressFrames && TakeTestPress(pressMask)) pressFrames = 6;
		if (pressFrames) {
			entries[1] |= pressMask;
			if (pressFrames == 6) entries[2] |= pressMask, entries[4] |= pressMask;
			--pressFrames;
		}
	}
	Frame();
}

unsigned MenuPress() {
	static PolledFile* const file = PressEnabled() ? new PolledFile(L"menu.txt") : nullptr;
	if (!file) return 0;
	const std::optional<std::string> text = file->Take();
	if (!text) return 0;
	const std::optional<unsigned> mask = ParseMenuPressMask(*text);
	if (!mask) {
		Log("shell: menu press ignored (malformed: \"%s\")", CleanForLog(*text).c_str());
		return 0;
	}
	Log("shell: test press %08x", *mask);
	return *mask;
}

} // namespace sfxt::devlaunch
