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
//   +0x18 two humans per side      Versus options +0x40 (team mode)                0                            1v1 of two-fighter teams
//   +0x70 fighters' seed base      UI EmRandom seeded by the clock (Setting ctor)  launch.seed                  the room's seed
//   +0x74 side records +0x00..0F   an empty name's unused inline bytes             0                            stack bytes differ per machine
//                                                                                                               (two copies' second match, 2026-12-03)
//   +0x74 side records +0x18       heap, never written                             0                            heap bytes differ per machine
//   +0x74 side records +0x34..7F   ModeEvent's carry-over (Rematch, Change Chara)  0                            every launch is a fresh VersusMode's first battle
//   +0x74 side records +0x2F0      the word before its second vector, never        0                            (the F9 pair's dumps, 2026-12-03)
//                                  written
//   +0x74 side records +0x300      heap, never written                             0                            heap bytes differ per machine
//   +0x84 player records: count    device-per-slot list + team mode option         2: the list reads            one player per side
//                                                                                  kLaunchDeviceSlots and the
//                                                                                  option kLaunchTeamModeIndex
//                                                                                  while create-request runs
//   +0x84 players +0x1C type       CPU (2) where a slot has no device              0, human                     netplay feeds both sides' pads
//   +0x84 players +0x20 device     the device-per-slot list                        the player's index           the same on both machines
//   +0x84 players +0x24 CPU level  Versus options +0x3C for a CPU player           -1, a human's                every player is human
//   +0x84 players +0x00..+0x0F,    the name string's unused inline bytes and its   0                            stack bytes differ per machine
//          +0x18, +0x5C            last word, the record's last word               (two copies' dumps, 2026-12-03:
//                                  (create-request's stack record)                  +0x5C 0x0F on one, 0 on the other)
//   +0x94 charas +0x18 voice       the game's select: local sound option           0                            local option
//   +0x94 charas +0x50..+0x59 gems the game's select: local gem set                the launch's (kNoGems:       gems off in rooms
//                                                                                  five 0xFFFF words)
//   +0x94 charas +0x5A, +0x68      chara info ctor leaves them (stack bytes)       0                            stack bytes differ per machine
//   +0xB8, +0xBC screen            ScreenSettings +0x18, +0x1C                     1, 1                         a default save's
//   +0xC0, +0xC4 screen            ScreenSettings +0x04, +0x08 less/more 100 when  NOT FORCED: this machine's   presentation only (the HUD's
//                                  the window is not wide (window aspect)          own (setting::kOwnScreen)    bars; no simulation reader)
//   +0x104..+0x183                 the game's table; [16] = 1 by ScreenSettings    the table (settingDefaults)  a local option
//                                  +0x0C
// The fighters (+0x94: code, costume + 1, colour + 1, partner flag), the stage and floor (+0xA4) and the stage's BGM
// (+0xB4) are written by the game's own functions from the launch (Fill), as FRaccie's FillRequest did.
#include "VersusLaunch.hxx"


#include <windows.h>

#include <cstdio>
#include <cstring>

#include "CodePatch.hxx"
#include "GameLog.hxx"
#include "GameString.hxx"
#include "MenuFlow.hxx"

namespace sfxt::game {

const char* Describe(LaunchRefusal refusal) {
	switch (refusal) {
	case LaunchRefusal::NotInstalled: return "Versus launches are not installed in this build";
	case LaunchRefusal::AlreadyArmed: return "a launch is already armed";
	case LaunchRefusal::BadRounds: return "rounds are not 1, 3, 5 or 7";
	case LaunchRefusal::BadRoundTime: return "the round time is not 30, 60 or 99 s";
	case LaunchRefusal::BadFighter: return "a fighter is not one the game names";
	case LaunchRefusal::BadStage: return "the stage is not one the game names";
	}
	return "?";
}

namespace {

bool ThreeLetters(const std::array<char, 4>& code) {
	return code[0] && code[1] && code[2] && !code[3];
}
bool ValidFighter(const LaunchFighter& f) {
	return ThreeLetters(f.code) && f.costume >= 0 && f.colour >= 0 && ValidPalette(f.palette);
}

template <class T> T& At(std::uint8_t* p, std::size_t offset) {
	return *reinterpret_cast<T*>(p + offset);
}
// A vector's elements in a Setting (begin, end at `vector`), `size` bytes each.
template <class F> void Each(std::uint8_t* data, std::size_t vector, std::size_t size, F&& f) {
	std::uint8_t* begin = At<std::uint8_t*>(data, vector);
	std::uint8_t* end = At<std::uint8_t*>(data, vector + 4);
	int index = 0;
	for (std::uint8_t* e = begin; e && e + size <= end; e += size) f(e, index++);
}

// A side or player record starts with its name, an MSVC std::string (size +0x10, capacity +0x14): an empty inline one
// keeps whatever bytes the stack record it was copied from held.
void ClearEmptyName(std::uint8_t* record) {
	if (At<std::uint32_t>(record, 0x10) == 0 && At<std::uint32_t>(record, 0x14) < 16) std::memset(record, 0, 16);
}

} // namespace

std::optional<LaunchRefusal> CheckLaunch(const BattleLaunch& launch) {
	if (launch.rounds != 1 && launch.rounds != 3 && launch.rounds != 5 && launch.rounds != 7) return LaunchRefusal::BadRounds;
	if (launch.roundSeconds != 30 && launch.roundSeconds != 60 && launch.roundSeconds != 99) return LaunchRefusal::BadRoundTime;
	for (const LaunchTeam& team : launch.teams)
		if (!ValidFighter(team.point) || !ValidFighter(team.partner)) return LaunchRefusal::BadFighter;
	if (!ThreeLetters(launch.stage) || launch.floors.StartingFloor() < 0) return LaunchRefusal::BadStage;
	return std::nullopt;
}

void ForceSetting(std::uint8_t* data, const BattleLaunch& launch, std::span<const std::uint8_t, setting::kScreenDefaultsSize> defaults) {
	using namespace setting;
	constexpr int kCpuLevel = 3, kFramesPerSecond = 60;
	At<int>(data, 0x00) = 1;
	At<int>(data, 0x04) = kCpuLevel;
	At<int>(data, 0x08) = launch.rounds;
	At<int>(data, 0x0C) = launch.roundSeconds * kFramesPerSecond;
	At<int>(data, 0x18) = 0;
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
		At<std::uint32_t>(chara, 0x18) = 0;
		std::memcpy(chara + 0x50, gems.data(), sizeof gems);
		At<std::uint16_t>(chara, 0x5A) = 0;
		At<std::uint32_t>(chara, 0x68) = 0;
	});
	Each(data, kPlayers, kPlayerRecord, [](std::uint8_t* player, int index) {
		ClearEmptyName(player);
		At<std::uint32_t>(player, 0x18) = 0;
		At<std::uint32_t>(player, 0x5C) = 0;
		At<int>(player, 0x1C) = 0;
		At<int>(player, 0x20) = index;
		At<int>(player, 0x24) = -1;
	});
}

int PlayerRecords(const std::uint8_t* data) {
	const std::uint8_t* begin = *reinterpret_cast<const std::uint8_t* const*>(data + setting::kPlayers);
	const std::uint8_t* end = *reinterpret_cast<const std::uint8_t* const*>(data + setting::kPlayers + 4);
	return begin && end >= begin ? static_cast<int>((end - begin) / setting::kPlayerRecord) : 0;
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

// VersusMode::ModeEvent: its Request (shared_ptr), the VS screen's character list.
constexpr std::size_t kModeRequest = 0xD0, kModeCharaList = 0xD8;
// Chara info (0xB0, as the Request's chara group takes it): costume, colour, +0x0C, the partner flag; the costume
// customisation block the VS screen's list takes (+0x28).
constexpr std::size_t kCharaInfo = 0x100, kCharaCustom = 0x28;
// The save manager's game options (+0x08) and their Versus team mode index (+0x40).
constexpr std::size_t kSaveOptions = 0x08, kOptionTeamMode = 0x40;
// The Request's data groups, written between a begin and a commit: 0 rules, 4 characters, 5 stage, 6 BGM, 7 screen.
enum Group : int { kRules = 0, kCharas = 4, kStageGroup = 5, kBgmGroup = 6, kScreen = 7 };

GameString CodeOf(const std::array<char, 4>& code) {
	return GameString(std::string_view(code.data()));
}

// What create-request's device-per-slot getter returns: a std::vector<int>'s first and last.
struct DeviceList {
	const int* first;
	const int* last;
	const int* end;
};
const DeviceList kForcedDevices = {kLaunchDeviceSlots.data(), kLaunchDeviceSlots.data() + kLaunchDeviceSlots.size(),
	kLaunchDeviceSlots.data() + kLaunchDeviceSlots.size()};

struct Launcher {
	// The functions a launch calls (VAs resolved in the image) and the two detoured ones' trampolines.
	std::uintptr_t requestCreate = 0, charaInit = 0, charaCode = 0, setChara = 0, begin = 0, commit = 0, stageLookup = 0,
		stageBgm = 0, malloc = 0, charaListInit = 0, sharedReset = 0, charaListAdd = 0, slotNode = 0, slotInsert = 0,
		saveDataManager = 0;
	const std::uint8_t* settingDefaults = nullptr;
	void* created = nullptr;
	void* started = nullptr;
	void* deviceSlots = nullptr;
	bool installed = false;          // every function a launch calls is in place
	const HookSet* hooks = nullptr;  // committed: launches can be armed
	std::optional<BattleLaunch> armed;
	std::optional<BattleLaunch> battle; // the launch the running (or last) launched battle was built from
	bool filled = false;                // the armed launch's Request is built (VersusEvent::Created)
	bool forcingMachine = false;        // create-request runs: the device list answers kForcedDevices
	bool startedPending = false;        // TakeLaunchedBattle
};
Launcher s_launcher;

// ---- the game's functions, as they are called ----

using RequestCreateFn = void(__stdcall*)(void* mode);
using CharaInitFn = void(__thiscall*)(std::uint8_t* info);
using CodeFn = void(__stdcall*)(void* out, GameString code);
using StageLookupFn = void*(__stdcall*)(void* out, const GameString* code);
using MallocFn = void*(__cdecl*)(std::size_t size);
using ListInitFn = void(__stdcall*)(std::uint8_t* list);
using SaveManagerFn = std::uint8_t*(__cdecl*)();
using EventFn = void(__thiscall*)(void* mode, void* message);
using DeviceSlotsFn = const DeviceList*(__cdecl*)();

void SetChara(int slot, void* request, std::uint8_t* info) {
	std::uintptr_t fn = s_launcher.setChara;
	__asm {
		push info
		push request
		mov eax, slot
		call dword ptr [fn]
	}
}

void Begin(int group, void* request) {
	std::uintptr_t fn = s_launcher.begin;
	__asm {
		push request
		mov eax, group
		call dword ptr [fn]
	}
}

void Commit(int group, void* request) {
	std::uintptr_t fn = s_launcher.commit;
	__asm {
		push request
		mov ecx, group
		call dword ptr [fn]
	}
}

const std::array<char, 4>& FighterCode(const BattleLaunch& launch, int slot) {
	const LaunchTeam& team = launch.teams[static_cast<std::size_t>(slot / 2)];
	return (slot & 1 ? team.partner : team.point).code;
}

// The VS screen shows the characters a select screen preloaded (ModeEvent +0xD8); a replay builds that list without a
// select, and so does a launch.
void SetVersusCharas(std::uint8_t* mode, std::uint8_t (*info)[kCharaInfo], const BattleLaunch& launch) {
	auto* list = static_cast<std::uint8_t*>(reinterpret_cast<MallocFn>(s_launcher.malloc)(0x40));
	const auto pad = static_cast<std::uint8_t>(16 - (reinterpret_cast<std::uintptr_t>(list) & 15)); // the game's aligned new
	list += pad;
	list[-1] = pad;
	reinterpret_cast<ListInitFn>(s_launcher.charaListInit)(list);
	void* shared = mode + kModeCharaList;
	std::uintptr_t resetFn = s_launcher.sharedReset, addFn = s_launcher.charaListAdd, nodeFn = s_launcher.slotNode,
		insertFn = s_launcher.slotInsert;
	__asm {
		push shared
		mov eax, list
		call dword ptr [resetFn]
	}
	for (int slot = 0; slot < 4; ++slot) {
		GameString code = CodeOf(FighterCode(launch, slot));
		auto* field = reinterpret_cast<int*>(info[slot]);
		int costume = field[1], colour = field[2];
		std::uint8_t* custom = info[slot] + kCharaCustom;
		DWORD value[2] = {static_cast<DWORD>(slot), static_cast<DWORD>(slot)}, inserted[2];
		__asm {
			push colour
			push costume
			lea eax, code
			push eax
			push slot
			push list
			mov ecx, custom
			call dword ptr [addFn]
			mov esi, list
			add esi, 0x20
			lea edi, value
			call dword ptr [nodeFn]
			push eax
			push esi
			lea esi, inserted
			call dword ptr [insertFn]
		}
	}
}

// create-request with this machine's inputs replaced: the device list (the detour, while forcingMachine) and the team
// mode option (written and put back around the call; the save is not marked changed).
void CreateRequest(void* mode) {
	std::uint8_t* manager = reinterpret_cast<SaveManagerFn>(s_launcher.saveDataManager)();
	std::uint8_t* options = manager ? *reinterpret_cast<std::uint8_t**>(manager + kSaveOptions) : nullptr;
	const int teamMode = options ? At<int>(options, kOptionTeamMode) : 0;
	if (options) At<int>(options, kOptionTeamMode) = kLaunchTeamModeIndex;
	else GameLog("match: no game options to read the team mode from");
	s_launcher.forcingMachine = true;
	reinterpret_cast<RequestCreateFn>(s_launcher.requestCreate)(mode);
	s_launcher.forcingMachine = false;
	if (options) At<int>(options, kOptionTeamMode) = teamMode;
}

std::uint8_t* SettingOf(void* mode) {
	void* request = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(mode) + kModeRequest);
	return request ? *reinterpret_cast<std::uint8_t**>(static_cast<std::uint8_t*>(request) + 4) : nullptr;
}

std::span<const std::uint8_t, setting::kScreenDefaultsSize> Defaults() {
	return std::span<const std::uint8_t, setting::kScreenDefaultsSize>(s_launcher.settingDefaults, setting::kScreenDefaultsSize);
}

} // namespace

std::array<std::uint32_t, 4> StageGroup(std::uint32_t descriptor, const BattleLaunch& launch) {
	return {descriptor, static_cast<std::uint32_t>(launch.floors.StartingFloor()), 0, launch.floors.Change() ? 1u : 0u};
}

namespace {

// What the select screens' Finished handlers would have written: the Request from create-request, the four fighters,
// the stage and its BGM, then every machine-local field forced.
void Fill(std::uint8_t* mode, const BattleLaunch& launch) {
	CreateRequest(mode);
	void* request = *reinterpret_cast<void**>(mode + kModeRequest);
	std::uint8_t* data = SettingOf(mode);
	std::uint8_t info[4][kCharaInfo] = {}; // the ctor leaves +0x5A.. and +0x68..: stack bytes differ per machine
	for (int slot = 0; slot < 4; ++slot) {
		const LaunchTeam& team = launch.teams[static_cast<std::size_t>(slot / 2)];
		const LaunchFighter& fighter = slot & 1 ? team.partner : team.point;
		reinterpret_cast<CharaInitFn>(s_launcher.charaInit)(info[slot]);
		auto* field = reinterpret_cast<int*>(info[slot]);
		field[1] = fighter.costume + 1; // the game counts costumes and colours from 1
		field[2] = fighter.colour + 1;
		for (std::size_t cluster = 0; cluster < kPaletteClusters; ++cluster) field[kCharaCustom / sizeof(int) + cluster] = fighter.palette[cluster];
		field[3] = 1;
		reinterpret_cast<CodeFn>(s_launcher.charaCode)(info[slot], CodeOf(fighter.code));
		field[7] = slot & 1; // the partner
		SetChara(slot, request, info[slot]);
	}
	Commit(kCharas, request);
	const GameString stageCode = CodeOf(launch.stage);
	DWORD stage[4] = {};
	reinterpret_cast<StageLookupFn>(s_launcher.stageLookup)(stage, &stageCode); // writes the descriptor only
	const std::array<std::uint32_t, 4> group = StageGroup(stage[0], launch);
	Begin(kStageGroup, request);
	std::memcpy(data + setting::kStage, group.data(), sizeof group);
	Commit(kStageGroup, request);
	DWORD bgm = 0;
	reinterpret_cast<CodeFn>(s_launcher.stageBgm)(&bgm, stageCode);
	Begin(kBgmGroup, request);
	At<DWORD>(data, setting::kBgm) = bgm;
	Commit(kBgmGroup, request);
	Begin(kRules, request);
	ForceSetting(data, launch, Defaults());
	Commit(kRules, request);
	Commit(kScreen, request); // create-request leaves the screen group open
	SetVersusCharas(mode, info, launch);
	GameLog("match: request filled from the launch (%s/%s vs %s/%s on %s floor %d%s, %d round(s) of %d s, seed %08x, %d player records)",
		launch.teams[0].point.code.data(), launch.teams[0].partner.code.data(), launch.teams[1].point.code.data(),
		launch.teams[1].partner.code.data(), launch.stage.data(), launch.floors.StartingFloor(), launch.floors.Change() ? " (floors change)" : "",
		launch.rounds, launch.roundSeconds, launch.seed, PlayerRecords(data));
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
		std::uint8_t* data = SettingOf(mode);
		ForceSetting(data, *s_launcher.armed, Defaults());
		for (const std::string& line : DescribeSetting(data)) GameLog("setting: %s", line.c_str());
		const int players = PlayerRecords(data);
		s_launcher.battle = s_launcher.armed;
		s_launcher.armed.reset();
		s_launcher.filled = false;
		s_launcher.startedPending = true;
		LaunchedBattleStarting();
		GameLog("match: players per side %d/%d", players / 2, players - players / 2);
		if (players != kLaunchPlayers) {
			GameLog("match: %d player records, not %d: the battle leaves", players, kLaunchPlayers);
			RequestLeaveBattle(LeaveReason::LaunchFault);
		}
	}
	reinterpret_cast<EventFn>(s_launcher.started)(mode, message);
}

const DeviceList* __cdecl DeviceSlotsDetour() {
	if (s_launcher.forcingMachine) return &kForcedDevices;
	return reinterpret_cast<DeviceSlotsFn>(s_launcher.deviceSlots)();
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
	// The called functions must be what the table says; the detoured ones HookSet checks itself.
	const Code* called[] = {&v.requestCreate, &v.charaInit, &v.charaCode, &v.setChara, &v.begin, &v.commit, &v.stageLookup,
		&v.stageBgm, &v.malloc, &v.charaListInit, &v.sharedReset, &v.charaListAdd, &v.slotNode, &v.slotInsert, &v.saveDataManager};
	for (const Code* code : called) {
		if (!code->Present() || !PatternMatchesAt(code->prologue, Resolve(code->va, image))) {
			GameLog("match: a function Versus launches call is not in place (%08zx): no launches", static_cast<std::size_t>(code->va));
			return;
		}
	}
	auto at = [image](const Code& code) { return reinterpret_cast<std::uintptr_t>(Resolve(code.va, image)); };
	s_launcher.requestCreate = at(v.requestCreate);
	s_launcher.charaInit = at(v.charaInit);
	s_launcher.charaCode = at(v.charaCode);
	s_launcher.setChara = at(v.setChara);
	s_launcher.begin = at(v.begin);
	s_launcher.commit = at(v.commit);
	s_launcher.stageLookup = at(v.stageLookup);
	s_launcher.stageBgm = at(v.stageBgm);
	s_launcher.malloc = at(v.malloc);
	s_launcher.charaListInit = at(v.charaListInit);
	s_launcher.sharedReset = at(v.sharedReset);
	s_launcher.charaListAdd = at(v.charaListAdd);
	s_launcher.slotNode = at(v.slotNode);
	s_launcher.slotInsert = at(v.slotInsert);
	s_launcher.saveDataManager = at(v.saveDataManager);
	s_launcher.settingDefaults = Resolve(v.settingDefaults.va, image);
	s_launcher.created = Resolve(v.created.va, image);
	s_launcher.started = Resolve(v.started.va, image);
	s_launcher.deviceSlots = Resolve(v.deviceSlots.va, image);
	s_launcher.hooks = &hooks;
	hooks.Attach(&s_launcher.created, reinterpret_cast<void*>(&CreatedDetour), "versus.created", v.created.prologue);
	hooks.Attach(&s_launcher.started, reinterpret_cast<void*>(&StartedDetour), "versus.started", v.started.prologue);
	hooks.Attach(&s_launcher.deviceSlots, reinterpret_cast<void*>(&DeviceSlotsDetour), "versus.deviceSlots", v.deviceSlots.prologue);
	s_launcher.installed = AddFlowRedirect(&SkipSelectScreens);
}

bool VersusLaunchAvailable() {
	return s_launcher.installed && s_launcher.hooks && s_launcher.hooks->Committed();
}

std::optional<LaunchRefusal> ArmLaunch(const BattleLaunch& launch) {
	if (!VersusLaunchAvailable()) return LaunchRefusal::NotInstalled;
	if (s_launcher.armed) return LaunchRefusal::AlreadyArmed;
	if (const std::optional<LaunchRefusal> refusal = CheckLaunch(launch)) return refusal;
	s_launcher.armed = launch;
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
