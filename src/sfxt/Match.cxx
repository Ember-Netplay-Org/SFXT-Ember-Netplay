// Match setup: the room's picks become the Versus match.
//
// VersusMode's CharaSelectEvent::Finished handler builds the Battle::Request from
// the four select slots (point/partner per side), asking the select event for each
// slot's decided pick (vf37). While that handler runs, the slot info it reads is
// replaced by the forced pick, so the game's own code builds the Request (gems,
// costume customisation and all) from it.
//
// The select screens run as usual but drive themselves: every cursor starts on its
// forced character (CharaSelectSetting::GetLastChara) and confirm is pressed on the
// first pad until the battle starts, so the game loads the picks (VS screen too).
//
// SFXT_FORCE_PICKS="RYU/1/1,KEN,KAZ,JIN": slots 0..3 = side 1 point, partner, side 2
// point, partner; "/costume/colour" optional. Test hook until the room supplies picks.
// SFXT_FORCE_STAGE="ELV/0": stage code and floor (const.lua fields), replaced when
// the stage select finishes, so a random pick on one PC cannot differ from the other.
// SFXT_ALL_HUMAN=1: every player in the Request is human (netplay: GGPO feeds both
// sides' pads, so a CPU player there would run its AI on one PC only).
// SFXT_PAD_LOG=1 logs menu pad changes; SFXT_CONFIRM=<hex mask> overrides the confirm bit.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <detours/detours.h>

#include "Sfxt.hxx"

namespace sfxt {
namespace {

// Select slot info (CharacterSelect slot +0x38): MSVC std::string code at +0
// (buffer or pointer, size +0x10, capacity +0x14), costume +0x1C, colour +0x20.
constexpr size_t kCode = 0, kCodeSize = 0x10, kCodeCapacity = 0x14, kCostume = 0x1C, kColour = 0x20;

struct Pick {
	char code[8];
	int costume, colour; // 0 = keep the menu's
};
Pick g_force[4];
bool g_forcing;
char g_stage[8];
int g_floor;
bool g_inStageFinished;
constexpr size_t kStageFloor = 28;

using SlotInfoFn = BYTE*(__thiscall*)(void* event, int slot);
using GetLastCharaFn = void(__thiscall*)(void* setting, unsigned slot, BYTE* code);
using PadUpdateFn = void(__stdcall*)(BYTE* manager);
using StageLookupFn = void*(__stdcall*)(void* entry, BYTE* info);
using FinishedFn = void(__thiscall*)(void* mode, void* message);
StageLookupFn g_stageLookup;
FinishedFn g_stageFinished;
GetLastCharaFn g_getLastChara;
PadUpdateFn g_padUpdate;
bool g_driving, g_padLog, g_holdPads;
DWORD g_confirm, g_padFrame;
SlotInfoFn g_slotInfo;
FinishedFn g_finished;
bool g_inFinished;

void SetCode(BYTE* info, const char* code) {
	size_t n = strlen(code);
	auto capacity = *reinterpret_cast<size_t*>(info + kCodeCapacity);
	if (n > capacity) return; // codes are 3 letters; every string holds at least 15
	char* chars = capacity < 16 ? reinterpret_cast<char*>(info + kCode) : *reinterpret_cast<char**>(info + kCode);
	memcpy(chars, code, n + 1);
	*reinterpret_cast<size_t*>(info + kCodeSize) = n;
}

const char* Code(const BYTE* info) {
	auto capacity = *reinterpret_cast<const size_t*>(info + kCodeCapacity);
	return capacity < 16 ? reinterpret_cast<const char*>(info + kCode) : *reinterpret_cast<char* const*>(info + kCode);
}

BYTE* __fastcall SlotInfoHook(void* event, void* /*edx*/, int slot) {
	BYTE* info = g_slotInfo(event, slot);
	if (!g_inFinished || !info || slot < 0 || slot >= 4 || !*g_force[slot].code) return info;
	const Pick& p = g_force[slot];
	Log("match: slot %d %s/%d/%d -> %s/%d/%d", slot, Code(info), *reinterpret_cast<int*>(info + kCostume),
	    *reinterpret_cast<int*>(info + kColour), p.code, p.costume, p.colour);
	SetCode(info, p.code);
	if (p.costume) *reinterpret_cast<int*>(info + kCostume) = p.costume;
	if (p.colour) *reinterpret_cast<int*>(info + kColour) = p.colour;
	return info;
}

void __fastcall FinishedHook(void* mode, void* /*edx*/, void* message) {
	g_inFinished = g_forcing;
	g_finished(mode, message);
	g_inFinished = false;
}

void* __stdcall StageLookupHook(void* entry, BYTE* info) {
	if (g_inStageFinished && *g_stage && info) {
		Log("match: stage %s/%d -> %s/%d", Code(info), *reinterpret_cast<int*>(info + kStageFloor), g_stage, g_floor);
		SetCode(info, g_stage);
		*reinterpret_cast<int*>(info + kStageFloor) = g_floor;
	}
	return g_stageLookup(entry, info);
}

void __fastcall StageFinishedHook(void* mode, void* /*edx*/, void* message) {
	g_inStageFinished = true;
	g_stageFinished(mode, message);
	g_inStageFinished = false;
}

// RequestData (Request+4): +0x84 vector<Player> begin/end, 96 B each: +0x1C type
// (0 human, 2 CPU), +0x20 device (-1 none). Started re-sets every human player.
constexpr size_t kRequest = 0xD0, kPlayers = 0x84, kPlayerSize = 96, kPlayerType = 0x1C, kPlayerDevice = 0x20;
bool g_allHuman;
FinishedFn g_started;

bool g_forcedStarted;

void __fastcall StartedHook(void* mode, void* /*edx*/, void* message) {
	g_forcedStarted = g_forcing;
	if (g_allHuman) {
		BYTE* data = *reinterpret_cast<BYTE**>(*reinterpret_cast<BYTE**>(static_cast<BYTE*>(mode) + kRequest) + 4);
		BYTE* begin = *reinterpret_cast<BYTE**>(data + kPlayers);
		BYTE* end = *reinterpret_cast<BYTE**>(data + kPlayers + 4);
		// A player without a device gets its own index (HUD "PLAYER2"); GGPO feeds its pad.
		for (BYTE* p = begin; p < end; p += kPlayerSize) {
			int index = static_cast<int>((p - begin) / kPlayerSize);
			int& type = *reinterpret_cast<int*>(p + kPlayerType);
			int& device = *reinterpret_cast<int*>(p + kPlayerDevice);
			if (type || device == -1) Log("match: player %d type %d -> human, device %d -> %d", index, type, device, device == -1 ? index : device);
			type = 0;
			if (device == -1) device = index;
		}
	}
	g_started(mode, message);
}

// The select cursors start on the forced characters.
void __fastcall GetLastCharaHook(void* setting, void* /*edx*/, unsigned slot, BYTE* code) {
	g_getLastChara(setting, slot, code);
	if (!g_forcing || slot >= 4 || !*g_force[slot].code) return;
	SetCode(code, g_force[slot].code);
	if (!g_driving) Log("match: select cursors start on the forced picks, pressing confirm");
	g_driving = true;
}

// Menu pad entries: 4 x 56 bytes, dword [0] device, [1] held, [2] pressed this
// frame, [3] released, [4] pressed with key repeat. Confirm (keyboard Enter, pad
// START/decide) is bit 0x40 (pad log, Community v1.1).
constexpr size_t kPadEntry = 56, kPadWords = 14;
constexpr DWORD kConfirm = 0x40;

void __stdcall PadUpdateHook(BYTE* manager) {
	g_padUpdate(manager);
	auto* entry = reinterpret_cast<DWORD*>(manager);
	if (g_padLog) {
		static DWORD last[4][kPadWords];
		for (int i = 0; i < 4; ++i) {
			DWORD* e = entry + i * kPadEntry / 4;
			if (!memcmp(e, last[i], sizeof last[i])) continue;
			memcpy(last[i], e, sizeof last[i]);
			Log("pad %d: dev %d held %08lx pressed %08lx released %08lx %08lx %08lx %08lx %08lx", i, e[0], e[1], e[2], e[3], e[4], e[5],
			    e[6], e[7]);
		}
	}
	// An overlay has the controls: the game's menus see no buttons (device kept).
	if (g_holdPads)
		for (int i = 0; i < 4; ++i) memset(entry + i * kPadEntry / 4 + 1, 0, kPadEntry - 4);
	// SFXT_PRESS=1 (unattended tests): %APPDATA%\sfxt\press.txt holds a hex button mask;
	// it is pressed on pad 0 for 6 frames and the file removed. No window focus needed.
	static const bool pressFile = getenv("SFXT_PRESS") != nullptr;
	static DWORD pressMask, pressFrames, pollFrame;
	if (pressFile && !pressFrames && ++pollFrame % 15 == 0) {
		char path[MAX_PATH];
		if (GetEnvironmentVariableA("APPDATA", path, MAX_PATH)) {
			strcat_s(path, "\\sfxt\\press.txt");
			if (FILE* f = fopen(path, "r")) {
				if (fscanf_s(f, "%lx", &pressMask) == 1) pressFrames = 6;
				fclose(f);
				DeleteFileA(path);
				Log("match: test press %08lx", pressMask);
			}
		}
	}
	if (pressFrames) {
		entry[1] |= pressMask;
		if (pressFrames == 6) entry[2] |= pressMask, entry[4] |= pressMask;
		--pressFrames;
	}
	// One press every 20 frames: enough for each panel to open before the next.
	if (g_driving && g_confirm && ++g_padFrame % 20 == 0) {
		entry[1] |= g_confirm;
		entry[2] |= g_confirm;
		entry[4] |= g_confirm;
	}
}

} // namespace

void HoldMenuPads(bool hold) { g_holdPads = hold; }

bool TakeForcedBattle() {
	const bool forced = g_forcedStarted;
	g_forcedStarted = false;
	return forced;
}

void MatchBattleStarted() {
	if (g_driving) Log("match: battle started, select screens done");
	g_driving = false;
}

void ForceMatch(const char* picks, const char* stage, bool allHuman) {
	char list[128];
	strncpy_s(list, picks ? picks : "", _TRUNCATE);
	char* next = nullptr;
	int slot = 0;
	for (Pick& p : g_force) p = {};
	for (char* item = strtok_s(list, ",", &next); item && slot < 4; item = strtok_s(nullptr, ",", &next), ++slot) {
		Pick& p = g_force[slot];
		sscanf_s(item, "%7[^/]/%d/%d", p.code, static_cast<unsigned>(sizeof(p.code)), &p.costume, &p.colour);
	}
	g_forcing = slot > 0;
	*g_stage = 0;
	g_floor = 0;
	if (stage) sscanf_s(stage, "%7[^/]/%d", g_stage, static_cast<unsigned>(sizeof(g_stage)), &g_floor);
	g_allHuman = allHuman;
	Log("match: forcing picks %s, stage %s/%d%s", picks ? picks : "-", *g_stage ? g_stage : "-", g_floor, allHuman ? ", all human" : "");
}

void AttachMatchHooks() {
	g_padLog = getenv("SFXT_PAD_LOG") != nullptr;
	const char* confirm = getenv("SFXT_CONFIRM");
	g_confirm = confirm ? strtoul(confirm, nullptr, 16) : kConfirm;
	if (const char* picks = getenv("SFXT_FORCE_PICKS")) ForceMatch(picks, getenv("SFXT_FORCE_STAGE"), getenv("SFXT_ALL_HUMAN") != nullptr);
	// Always hooked: each one does nothing until ForceMatch (env or the room) sets a match.
	g_stageLookup = reinterpret_cast<StageLookupFn>(Rebase(g_build->stageLookup));
	g_stageFinished = reinterpret_cast<FinishedFn>(Rebase(g_build->versusStageFinished));
	g_started = reinterpret_cast<FinishedFn>(Rebase(g_build->versusStarted));
	g_getLastChara = reinterpret_cast<GetLastCharaFn>(Rebase(g_build->getLastChara));
	g_padUpdate = reinterpret_cast<PadUpdateFn>(Rebase(g_build->padUpdate));
	g_slotInfo = reinterpret_cast<SlotInfoFn>(Rebase(g_build->charaSlotInfo));
	g_finished = reinterpret_cast<FinishedFn>(Rebase(g_build->versusCharaFinished));
	DetourAttach(reinterpret_cast<PVOID*>(&g_stageLookup), reinterpret_cast<PVOID>(StageLookupHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_stageFinished), reinterpret_cast<PVOID>(StageFinishedHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_started), reinterpret_cast<PVOID>(StartedHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_getLastChara), reinterpret_cast<PVOID>(GetLastCharaHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_padUpdate), reinterpret_cast<PVOID>(PadUpdateHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_slotInfo), reinterpret_cast<PVOID>(SlotInfoHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_finished), reinterpret_cast<PVOID>(FinishedHook));
}

} // namespace sfxt
