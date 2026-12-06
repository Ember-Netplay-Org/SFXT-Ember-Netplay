// The game's Request writers for Ember's launches (RequestFill.hxx). Derived from FRaccie's forced Versus
// (src/sfxt/Match.cxx: FillRequest, SetVersusCharas), MIT.
#include "RequestFill.hxx"

#include <windows.h>

#include <cstring>
#include <string_view>

#include "CodePatch.hxx"
#include "GameLog.hxx"
#include "GameString.hxx"
#include "Setting.hxx"

namespace sfxt::game {

bool ThreeLetters(const std::array<char, 4>& code) {
	return code[0] && code[1] && code[2] && !code[3];
}

bool ValidFighter(const LaunchFighter& f) {
	return ThreeLetters(f.code) && f.costume >= 0 && f.colour >= 0 && ValidPalette(f.palette);
}

bool ValidTeams(const LaunchTeams& teams) {
	for (const LaunchTeam& team : teams)
		if (!ValidFighter(team.point) || !ValidFighter(team.partner)) return false;
	return true;
}

bool ValidStage(const std::array<char, 4>& stage, const Floors& floors) {
	return ThreeLetters(stage) && floors.StartingFloor() >= 0;
}

namespace fill {

namespace {

// ModeEvent: its Request (shared_ptr), the VS screen's character list.
constexpr std::size_t kModeRequest = 0xD0, kModeCharaList = 0xD8;
// Chara info: the costume customisation block the VS screen's list takes (+0x28).
constexpr std::size_t kCharaCustom = 0x28;
// Chara info: the fighter's voice (Voice.hxx; the game's select writes the player's sound option here).
constexpr std::size_t kCharaVoice = 0x18;
// Chara info: the five gem slots (EMBER_VERSUS_RE.md Q2), which the game's select fills from the chosen unit after the
// ctor sets them empty; Versus's Setting keeps them (VersusLaunch ForceSetting), Training's takes them from here.
constexpr std::size_t kCharaGems = 0x50;

// What the device-per-slot getter returns: a std::vector<int>'s first, last and end.
struct DeviceList {
	const int* first;
	const int* last;
	const int* end;
};

struct Writers {
	std::uintptr_t charaInit = 0, charaCode = 0, setChara = 0, begin = 0, commit = 0, stageLookup = 0, stageBgm = 0, malloc = 0,
		charaListInit = 0, sharedReset = 0, charaListAdd = 0, slotNode = 0, slotInsert = 0;
	void* deviceSlots = nullptr; // the getter's trampoline once committed
	bool installed = false;
	const HookSet* hooks = nullptr;
	DeviceSlots forced{};
	DeviceList forcedList{};
	bool forcing = false;
};
Writers s_writers;

using CharaInitFn = void(__thiscall*)(std::uint8_t* info);
using CodeFn = void(__stdcall*)(void* out, GameString code);
using StageLookupFn = void*(__stdcall*)(void* out, const GameString* code);
using MallocFn = void*(__cdecl*)(std::size_t size);
using ListInitFn = void(__stdcall*)(std::uint8_t* list);
using DeviceSlotsFn = const DeviceList*(__cdecl*)();

GameString CodeOf(const std::array<char, 4>& code) {
	return GameString(std::string_view(code.data()));
}

const std::array<char, 4>& FighterCode(const LaunchTeams& teams, int slot) {
	const LaunchTeam& team = teams[static_cast<std::size_t>(slot / 2)];
	return (slot & 1 ? team.partner : team.point).code;
}

void SetChara(int slot, void* request, std::uint8_t* info) {
	std::uintptr_t fn = s_writers.setChara;
	__asm {
		push info
		push request
		mov eax, slot
		call dword ptr [fn]
	}
}

const DeviceList* __cdecl DeviceSlotsDetour() {
	if (s_writers.forcing) return &s_writers.forcedList;
	return reinterpret_cast<DeviceSlotsFn>(s_writers.deviceSlots)();
}

} // namespace

bool Install(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	if (s_writers.installed) return true; // the second launch to install
	const auto& v = addresses.versus;
	const Code* called[] = {&v.charaInit, &v.charaCode, &v.setChara, &v.begin, &v.commit, &v.stageLookup, &v.stageBgm, &v.malloc,
		&v.charaListInit, &v.sharedReset, &v.charaListAdd, &v.slotNode, &v.slotInsert};
	for (const Code* code : called) {
		if (!code->Present() || !PatternMatchesAt(code->prologue, Resolve(code->va, image))) {
			GameLog("match: a Request writer is not in place (%08zx): no launches", static_cast<std::size_t>(code->va));
			return false;
		}
	}
	auto at = [image](const Code& code) { return reinterpret_cast<std::uintptr_t>(Resolve(code.va, image)); };
	Writers& w = s_writers;
	w.charaInit = at(v.charaInit);
	w.charaCode = at(v.charaCode);
	w.setChara = at(v.setChara);
	w.begin = at(v.begin);
	w.commit = at(v.commit);
	w.stageLookup = at(v.stageLookup);
	w.stageBgm = at(v.stageBgm);
	w.malloc = at(v.malloc);
	w.charaListInit = at(v.charaListInit);
	w.sharedReset = at(v.sharedReset);
	w.charaListAdd = at(v.charaListAdd);
	w.slotNode = at(v.slotNode);
	w.slotInsert = at(v.slotInsert);
	w.deviceSlots = Resolve(v.deviceSlots.va, image);
	w.hooks = &hooks;
	hooks.Attach(&w.deviceSlots, reinterpret_cast<void*>(&DeviceSlotsDetour), "versus.deviceSlots", v.deviceSlots.prologue);
	w.installed = true;
	return true;
}

bool Available() {
	return s_writers.installed && s_writers.hooks && s_writers.hooks->Committed();
}

void* RequestOf(void* mode) {
	return *reinterpret_cast<void**>(static_cast<std::uint8_t*>(mode) + kModeRequest);
}

std::uint8_t* SettingOf(void* mode) {
	void* request = RequestOf(mode);
	return request ? *reinterpret_cast<std::uint8_t**>(static_cast<std::uint8_t*>(request) + 4) : nullptr;
}

std::optional<ModeRequest> RequestMade(void* mode) {
	const ModeRequest made{RequestOf(mode), SettingOf(mode)};
	if (!made.request || !made.setting) return std::nullopt;
	return made;
}

CharaInfos WriteCast(const ModeRequest& made, const LaunchTeams& teams, const std::array<char, 4>& stage, const Floors& floors) {
	CharaInfos info{}; // the ctor leaves +0x5A.. and +0x68..: stack bytes differ per machine
	WriteFighters(made.request, teams, info);
	WriteStage(made.request, made.setting, stage, floors);
	return info;
}

ForcedDevices::ForcedDevices(const DeviceSlots& slots) {
	Writers& w = s_writers;
	w.forced = slots;
	w.forcedList = {w.forced.data(), w.forced.data() + w.forced.size(), w.forced.data() + w.forced.size()};
	w.forcing = true;
}

ForcedDevices::~ForcedDevices() {
	s_writers.forcing = false;
}

void Begin(Group group, void* request) {
	std::uintptr_t fn = s_writers.begin;
	const int g = group;
	__asm {
		push request
		mov eax, g
		call dword ptr [fn]
	}
}

void Commit(Group group, void* request) {
	std::uintptr_t fn = s_writers.commit;
	const int g = group;
	__asm {
		push request
		mov ecx, g
		call dword ptr [fn]
	}
}

void WriteFighters(void* request, const LaunchTeams& teams, CharaInfos& info) {
	for (int slot = 0; slot < 4; ++slot) {
		const LaunchTeam& team = teams[static_cast<std::size_t>(slot / 2)];
		const LaunchFighter& fighter = slot & 1 ? team.partner : team.point;
		std::uint8_t* data = info[static_cast<std::size_t>(slot)].data();
		reinterpret_cast<CharaInitFn>(s_writers.charaInit)(data);
		auto* field = reinterpret_cast<int*>(data);
		field[1] = fighter.costume + 1; // the game counts costumes and colours from 1
		field[2] = fighter.colour + 1;
		field[kCharaVoice / sizeof(int)] = static_cast<int>(fighter.voice);
		for (std::size_t cluster = 0; cluster < kPaletteClusters; ++cluster) field[kCharaCustom / sizeof(int) + cluster] = fighter.palette[cluster];
		std::memcpy(data + kCharaGems, fighter.gems.data(), sizeof fighter.gems);
		field[3] = 1;
		reinterpret_cast<CodeFn>(s_writers.charaCode)(data, CodeOf(fighter.code));
		field[7] = slot & 1; // the partner
		SetChara(slot, request, data);
	}
	Commit(kCharas, request);
}

std::array<std::uint32_t, 4> StageGroup(std::uint32_t descriptor, const Floors& floors) {
	return {descriptor, static_cast<std::uint32_t>(floors.StartingFloor()), 0, floors.Change() ? 1u : 0u};
}

void WriteStage(void* request, std::uint8_t* setting, const std::array<char, 4>& stage, const Floors& floors) {
	const GameString stageCode = CodeOf(stage);
	DWORD place[4] = {};
	reinterpret_cast<StageLookupFn>(s_writers.stageLookup)(place, &stageCode); // writes the descriptor only
	const std::array<std::uint32_t, 4> group = StageGroup(place[0], floors);
	Begin(kStage, request);
	std::memcpy(setting + setting::kStage, group.data(), sizeof group);
	Commit(kStage, request);
	DWORD bgm = 0;
	reinterpret_cast<CodeFn>(s_writers.stageBgm)(&bgm, stageCode);
	Begin(kBgm, request);
	*reinterpret_cast<DWORD*>(setting + setting::kBgm) = bgm;
	Commit(kBgm, request);
}

void WriteVersusCharas(std::uint8_t* mode, const CharaInfos& info, const LaunchTeams& teams) {
	auto* list = static_cast<std::uint8_t*>(reinterpret_cast<MallocFn>(s_writers.malloc)(0x40));
	const auto pad = static_cast<std::uint8_t>(16 - (reinterpret_cast<std::uintptr_t>(list) & 15)); // the game's aligned new
	list += pad;
	list[-1] = pad;
	reinterpret_cast<ListInitFn>(s_writers.charaListInit)(list);
	void* shared = mode + kModeCharaList;
	std::uintptr_t resetFn = s_writers.sharedReset, addFn = s_writers.charaListAdd, nodeFn = s_writers.slotNode,
		insertFn = s_writers.slotInsert;
	__asm {
		push shared
		mov eax, list
		call dword ptr [resetFn]
	}
	for (int slot = 0; slot < 4; ++slot) {
		GameString code = CodeOf(FighterCode(teams, slot));
		const auto* field = reinterpret_cast<const int*>(info[static_cast<std::size_t>(slot)].data());
		int costume = field[1], colour = field[2];
		const std::uint8_t* custom = info[static_cast<std::size_t>(slot)].data() + kCharaCustom;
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

} // namespace fill

} // namespace sfxt::game
