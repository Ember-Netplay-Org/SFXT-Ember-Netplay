// A Versus battle built from data (VersusLaunch.hxx). Derived from FRaccie's forced Versus (src/sfxt/Match.cxx:
// ForceMatch, FillRequest, SetVersusCharas, StartedHook), MIT.
//
// Every field of the Setting that came from this machine, and what a launch makes of it (EMBER_VERSUS_RE.md Q1/Q2; the
// "Today" column there is FRaccie's forced Versus). Two machines with the same launch build the same bytes:
//
//   Setting field                  game's source (machine-local)                  forced to                    requirement
//   +0x00 rules: a Versus          create-request writes 1                         1                            constant
//   +0x04 CPU level                Versus options +0x3C                            3 (the menu's default)       no CPU player exists, but the word is in the Setting
//   +0x08 rounds                   Versus options +0x34                            launch.rounds (1/3/5/7)      the room's rule
//   +0x0C round time, frames       Versus options +0x38                            launch.roundSeconds * 60     the room's rule (30/60/99 s)
//   +0x18 Scramble                 Versus options +0x40 (team mode)                the shape's (1 for Scramble, the launch's Lineup
//                                                                                  else 0)
//   +0x70 fighters' seed base      UI EmRandom seeded by the clock (Setting ctor)  launch.seed                  the room's seed
//   +0x74 side records +0x00..0F   an empty name's unused inline bytes             0                            stack bytes differ per machine
//                                                                                                               (two copies' second match, 2026-12-03)
//   +0x74 side records +0x18       heap, never written                             0                            heap bytes differ per machine
//   +0x74 side records +0x34..7F   ModeEvent's carry-over (Rematch, Change Chara)  0                            every launch is a fresh VersusMode's first battle
//   +0x74 side records +0x2F0      the word before its second vector, never        0                            (the F9 pair's dumps, 2026-12-03)
//                                  written
//   +0x74 side records +0x300      heap, never written                             0                            heap bytes differ per machine
//   +0x84 player records: count    device-per-slot list + team mode option         the shape's (2, 3 or 4): the one player per side, or two
//                                                                                  list and option read the
//                                                                                  launch's ShapeOf while
//                                                                                  create-request runs
//   +0x84 players +0x1C type       CPU (2) where a slot has no device              0, human                     netplay feeds both sides' pads
//   +0x84 players +0x20 device     the device-per-slot list                        the player's index           the same on both machines
//   +0x84 players +0x24 CPU level  Versus options +0x3C for a CPU player           -1, a human's                every player is human
//   +0x84 players +0x00..+0x0F,    the name string's unused inline bytes and its   0                            stack bytes differ per machine
//          +0x18, +0x5C            last word, the record's last word               (two copies' dumps, 2026-12-03:
//                                  (create-request's stack record)                  +0x5C 0x0F on one, 0 on the other)
//   +0x94 charas +0x18 voice       the game's select: local sound option           the launch's (Fill WriteFighters)   the same on both machines (the seat's voice)
//   +0x94 charas +0x50..+0x59 gems the game's select: local gem set                the launch's (the seat's     the same ids on both
//                                                                                  unit, gems::Unit)            machines
//   +0x94 charas +0x5A, +0x68      chara info ctor leaves them (stack bytes)       0                            stack bytes differ per machine
//   +0xB8, +0xBC screen            ScreenSettings +0x18, +0x1C                     1, 1                         a default save's
//   +0xC0, +0xC4 screen            ScreenSettings +0x04, +0x08 less/more 100 when  NOT FORCED: this machine's   presentation only (the HUD's
//                                  the window is not wide (window aspect)          own (setting::kOwnScreen)    bars; no simulation reader)
//   +0x104..+0x183                 the game's table; [16] = 1 by ScreenSettings    the table (settingDefaults)  a local option
//                                  +0x0C
// The fighters (+0x94: code, costume + 1, colour + 1, partner flag), the stage and floor (+0xA4) and the stage's BGM
// (+0xB4) are written by the game's own functions from the launch (Fill), as FRaccie's FillRequest did.
#include "VersusLaunch.hxx"

#include <cstdio>
#include <cstring>

#include "CodePatch.hxx"
#include "GameLog.hxx"
#include "MenuFlow.hxx"
#include "SaveManager.hxx"

namespace sfxt::game {

const char* Describe(LaunchRefusal refusal) {
	switch (refusal) {
	case LaunchRefusal::NotInstalled: return "Versus launches are not installed in this build";
	case LaunchRefusal::AlreadyArmed: return "a launch is already armed";
	case LaunchRefusal::BadLineup: return "the lineup is not one the game plays";
	case LaunchRefusal::BadRounds: return "rounds are not 1, 3, 5 or 7";
	case LaunchRefusal::BadRoundTime: return "the round time is not 30, 60 or 99 s";
	case LaunchRefusal::BadFighter: return "a fighter is not one the game names";
	case LaunchRefusal::BadStage: return "the stage is not one the game names";
	}
	return "?";
}

namespace {

template <class T> T& At(std::uint8_t* p, std::size_t offset) {
	return *reinterpret_cast<T*>(p + offset);
}
// A vector's elements in a Setting (setting::RecordsAt), `size` bytes each.
template <class F> void Each(std::uint8_t* data, std::size_t vector, std::size_t size, F&& f) {
	const setting::Records records = setting::RecordsAt(data, vector, size);
	for (int index = 0; index < records.count; ++index) f(records.first + static_cast<std::size_t>(index) * size, index);
}

// A side or player record starts with its name, an MSVC std::string (size +0x10, capacity +0x14): an empty inline one
// keeps whatever bytes the stack record it was copied from held.
void ClearEmptyName(std::uint8_t* record) {
	if (At<std::uint32_t>(record, 0x10) == 0 && At<std::uint32_t>(record, 0x14) < 16) std::memset(record, 0, 16);
}

} // namespace

std::optional<LaunchRefusal> CheckLaunch(const BattleLaunch& launch) {
	if (!SpecOf(launch.lineup)) return LaunchRefusal::BadLineup;
	if (launch.rounds != 1 && launch.rounds != 3 && launch.rounds != 5 && launch.rounds != 7) return LaunchRefusal::BadRounds;
	if (launch.roundSeconds != 30 && launch.roundSeconds != 60 && launch.roundSeconds != 99) return LaunchRefusal::BadRoundTime;
	return CheckCast<LaunchRefusal>(launch.teams, launch.stage, launch.floors);
}

void ForceSetting(std::uint8_t* data, const BattleLaunch& launch, std::span<const std::uint8_t, setting::kScreenDefaultsSize> defaults) {
	using namespace setting;
	constexpr int kCpuLevel = 3, kFramesPerSecond = 60;
	At<int>(data, 0x00) = 1;
	At<int>(data, 0x04) = kCpuLevel;
	At<int>(data, 0x08) = launch.rounds;
	At<int>(data, 0x0C) = launch.roundSeconds * kFramesPerSecond;
	At<int>(data, 0x18) = ShapeOf(launch.lineup).scramble;
	At<std::uint32_t>(data, 0x70) = launch.seed;
	At<int>(data, 0xB8) = 1;
	At<int>(data, 0xBC) = 1;
	std::memcpy(data + kScreenDefaults, defaults.data(), defaults.size());
	Each(data, kTeams, kTeamRecord, [](std::uint8_t* side, int) {
		ClearEmptyName(side);
		At<std::uint32_t>(side, 0x18) = 0;
		std::memset(side + 0x34, 0, 0x80 - 0x34);
		At<std::uint32_t>(side, 0x2F0) = 0;
		At<std::uint32_t>(side, 0x300) = 0;
	});
	Each(data, kCharas, kCharaRecord, [&launch](std::uint8_t* chara, int index) {
		const LaunchTeam& team = launch.teams[static_cast<std::size_t>(index / 2) % launch.teams.size()];
		const Gems& gems = (index & 1 ? team.partner : team.point).gems; // the slots' order, as Fill sets them
		std::memcpy(chara + 0x50, gems.data(), sizeof gems);
		At<std::uint16_t>(chara, 0x5A) = 0;
		At<std::uint32_t>(chara, 0x68) = 0;
	});
	Each(data, kPlayers, kPlayerRecord, [](std::uint8_t* player, int index) {
		ClearEmptyName(player);
		At<std::uint32_t>(player, 0x18) = 0;
		At<std::uint32_t>(player, 0x5C) = 0;
		At<int>(player, kPlayerKind) = kKindPad;
		At<int>(player, kPlayerDevice) = index;
		At<int>(player, 0x24) = -1;
	});
}

int PlayerRecords(const std::uint8_t* data) {
	return setting::RecordsAt(data, setting::kPlayers, setting::kPlayerRecord).count;
}

std::vector<std::string> DescribeSetting(const std::uint8_t* data) {
	auto hex = [](const char* what, const std::uint8_t* p, std::size_t n) {
		std::string line = what;
		line += ' ';
		char b[3];
		for (std::size_t i = 0; i < n; ++i) line += (std::snprintf(b, sizeof b, "%02x", p[i]), b);
		return line;
	};
	std::vector<std::string> lines;
	for (const setting::Range& range : setting::kComparedRanges) {
		char what[12];
		std::snprintf(what, sizeof what, "+0x%02zx", range.offset);
		lines.push_back(hex(what, data + range.offset, range.size));
	}
	for (const std::size_t v : {setting::kTeams, setting::kPlayers, setting::kCharas}) {
		const std::uint8_t* begin = *reinterpret_cast<const std::uint8_t* const*>(data + v);
		const std::uint8_t* end = *reinterpret_cast<const std::uint8_t* const*>(data + v + 4);
		char what[8];
		std::snprintf(what, sizeof what, "v%zx", v);
		if (begin && end > begin && end - begin < 0x2000) lines.push_back(hex(what, begin, static_cast<std::size_t>(end - begin)));
	}
	return lines;
}

namespace {

// The save manager's game options (+0x08) and their Versus team mode index (+0x40).
constexpr std::size_t kSaveOptions = 0x08, kOptionTeamMode = 0x40;

struct Launcher {
	// The functions only a Versus launch calls (VAs resolved in the image) and the two detoured ones' trampolines.
	std::uintptr_t requestCreate = 0;
	const std::uint8_t* settingDefaults = nullptr;
	void* created = nullptr;
	void* started = nullptr;
	bool installed = false;          // every function a launch calls is in place
	const HookSet* hooks = nullptr;  // committed: launches can be armed
	struct Pending {
		BattleLaunch launch;
		BattleUse use;
	};
	std::optional<Pending> armed;
	std::optional<BattleLaunch> battle; // the launch the running (or last) launched battle was built from
	bool filled = false;                // the armed launch's Request is built (VersusEvent::Created)
	bool startedPending = false;        // TakeLaunchedBattle
};
Launcher s_launcher;

using RequestCreateFn = void(__stdcall*)(void* mode);
using EventFn = void(__thiscall*)(void* mode, void* message);

// create-request with this machine's inputs replaced by the launch's shape: the device list (fill::ForcedDevices) and the
// team mode option (written and put back around the call; the save is not marked changed).
void CreateRequest(void* mode, const LaunchShape& shape) {
	const std::optional<std::uintptr_t> part = SavePart(kSaveOptions);
	auto* options = part ? reinterpret_cast<std::uint8_t*>(*part) : nullptr;
	const int teamMode = options ? At<int>(options, kOptionTeamMode) : 0;
	if (options) At<int>(options, kOptionTeamMode) = shape.scramble; // the option's index 1 is Scramble
	else GameLog("match: no game options to read the team mode from");
	{
		const fill::ForcedDevices devices(shape.devices);
		reinterpret_cast<RequestCreateFn>(s_launcher.requestCreate)(mode);
	}
	if (options) At<int>(options, kOptionTeamMode) = teamMode;
}

std::span<const std::uint8_t, setting::kScreenDefaultsSize> Defaults() {
	return std::span<const std::uint8_t, setting::kScreenDefaultsSize>(s_launcher.settingDefaults, setting::kScreenDefaultsSize);
}

} // namespace

namespace {

// ReplayChannel's GetBattleSetting (S 0xA366E0 / C 0xA31F70). Start the
// playback director locally, without LIVE or changing the player's collection.
void ApplyLaunch(std::uint8_t* data, const Launcher::Pending& pending) {
	ForceSetting(data, pending.launch, Defaults());
	if (pending.use == BattleUse::Watch) {
		At<int>(data, setting::kReplayMode) = 2; // Ready starts native playback
		At<int>(data, setting::kReplayAnalysis) = 0; // Watch, not Analyze
		At<int>(data, setting::kReplayStart) = 0; // first round
	}
}

// What the select screens' Finished handlers would have written: the Request from create-request, the cast (the four
// fighters, the stage and its BGM), then every machine-local field forced, and the VS screen's list.
void Fill(std::uint8_t* mode, const Launcher::Pending& pending) {
	const BattleLaunch& launch = pending.launch;
	CreateRequest(mode, ShapeOf(launch.lineup));
	const std::optional<fill::ModeRequest> made = fill::RequestMade(mode);
	if (!made) {
		GameLog("match: Versus's create-request made no Request: the game's own Versus follows");
		return;
	}
	const fill::CharaInfos info = fill::WriteCast(*made, launch.teams, launch.stage, launch.floors);
	fill::Begin(fill::kRules, made->request);
	ApplyLaunch(made->setting, pending);
	fill::Commit(fill::kRules, made->request);
	fill::Commit(fill::kScreen, made->request); // create-request leaves the screen group open
	fill::WriteVersusCharas(mode, info, launch.teams);
	GameLog("match: request filled from the launch (%s/%s vs %s/%s on %s floor %d%s, %d round(s) of %d s, seed %08x, %d player records, %s)",
		launch.teams[0].point.code.data(), launch.teams[0].partner.code.data(), launch.teams[1].point.code.data(),
		launch.teams[1].partner.code.data(), launch.stage.data(), launch.floors.StartingFloor(), launch.floors.Change() ? " (floors change)" : "",
		launch.rounds, launch.roundSeconds, launch.seed, PlayerRecords(made->setting), Name(launch.lineup));
}

// ---- the detours ----

void __fastcall CreatedDetour(void* mode, void*, void* message) {
	if (s_launcher.armed && !s_launcher.filled) {
		Fill(static_cast<std::uint8_t*>(mode), *s_launcher.armed);
		s_launcher.filled = true;
	}
	reinterpret_cast<EventFn>(s_launcher.created)(mode, message);
}

void __fastcall StartedDetour(void* mode, void*, void* message) {
	if (s_launcher.armed && s_launcher.filled) {
		std::uint8_t* data = fill::SettingOf(mode);
		ApplyLaunch(data, *s_launcher.armed);
		for (const std::string& line : DescribeSetting(data)) GameLog("setting: %s", line.c_str());
		const LineupSpec* spec = SpecOf(s_launcher.armed->launch.lineup);
		const int players = PlayerRecords(data);
		const int expected = spec ? spec->nativePlayers : 0;
		s_launcher.battle = s_launcher.armed->launch;
		s_launcher.armed.reset();
		s_launcher.filled = false;
		s_launcher.startedPending = true;
		LaunchedBattleStarting();
		const int left = spec ? spec->leftPlayers : 0;
		GameLog("match: players per side %d/%d", left, players - left);
		if (players != expected) {
			GameLog("match: %d player records, not %d: the battle leaves", players, expected);
			RequestLeaveBattle(LeaveReason::LaunchFault);
		}
	}
	reinterpret_cast<EventFn>(s_launcher.started)(mode, message);
}
// VersusMode's first step goes to the stage select's Next row: the VS screen.
std::optional<FlowRowName> SkipSelectScreens(const FlowRowName& asked) {
	if (!s_launcher.armed || asked.state != "VersusMode" || asked.message != "Init") return std::nullopt;
	GameLog("match: VersusMode Init skips the select screens");
	return FlowRowName{"Next", "VersusStageSelect", "Transit"};
}

} // namespace

void InstallVersusLaunch(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	const auto& v = addresses.versus;
	// The called functions must be what the table says; the detoured ones HookSet checks itself. The save data manager's
	// getter is SaveManager's check.
	if (!v.requestCreate.Present() || !PatternMatchesAt(v.requestCreate.prologue, Resolve(v.requestCreate.va, image))) {
		GameLog("match: a function Versus launches call is not in place (%08zx): no launches", static_cast<std::size_t>(v.requestCreate.va));
		return;
	}
	if (!fill::Install(hooks, addresses, image)) return;
	auto at = [image](const Code& code) { return reinterpret_cast<std::uintptr_t>(Resolve(code.va, image)); };
	s_launcher.requestCreate = at(v.requestCreate);
	s_launcher.settingDefaults = Resolve(v.settingDefaults.va, image);
	s_launcher.created = Resolve(v.created.va, image);
	s_launcher.started = Resolve(v.started.va, image);
	s_launcher.hooks = &hooks;
	hooks.Attach(&s_launcher.created, reinterpret_cast<void*>(&CreatedDetour), "versus.created", v.created.prologue);
	hooks.Attach(&s_launcher.started, reinterpret_cast<void*>(&StartedDetour), "versus.started", v.started.prologue);
	s_launcher.installed = AddFlowRedirect({&SkipSelectScreens});
}

bool VersusLaunchAvailable() {
	return s_launcher.installed && s_launcher.hooks && s_launcher.hooks->Committed();
}

std::optional<LaunchRefusal> ArmLaunch(const BattleLaunch& launch, BattleUse use) {
	if (!VersusLaunchAvailable()) return LaunchRefusal::NotInstalled;
	if (s_launcher.armed) return LaunchRefusal::AlreadyArmed;
	if (const std::optional<LaunchRefusal> refusal = CheckLaunch(launch)) return refusal;
	s_launcher.armed = Launcher::Pending{launch, use};
	s_launcher.filled = false;
	return std::nullopt;
}

void DisarmLaunch() {
	s_launcher.armed.reset();
	s_launcher.filled = false;
}

bool LaunchArmed() {
	return s_launcher.armed.has_value();
}

bool TakeLaunchedBattle() {
	const bool started = s_launcher.startedPending;
	s_launcher.startedPending = false;
	return started;
}

const BattleLaunch* LaunchedBattle() {
	return s_launcher.battle ? &*s_launcher.battle : nullptr;
}

} // namespace sfxt::game
