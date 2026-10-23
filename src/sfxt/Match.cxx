// Match setup: the room's picks become the Versus match.
//
// VersusMode's CharaSelectEvent::Finished handler builds the Battle::Request from
// the four select slots (point/partner per side), asking the select event for each
// slot's decided pick (vf37). While that handler runs, the slot info it reads is
// replaced by the forced pick, so the game's own code builds the Request (gems,
// costume customisation and all) from it.
//
// SFXT_FORCE_PICKS="RYU/1/1,KEN,KAZ,JIN": slots 0..3 = side 1 point, partner, side 2
// point, partner; "/costume/colour" optional. Test hook until the room supplies picks.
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

using SlotInfoFn = BYTE*(__thiscall*)(void* event, int slot);
using FinishedFn = void(__thiscall*)(void* mode, void* message);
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

} // namespace

void AttachMatchHooks() {
	const char* force = getenv("SFXT_FORCE_PICKS");
	if (!force) return;
	char list[128];
	strncpy_s(list, force, _TRUNCATE);
	char* next = nullptr;
	int slot = 0;
	for (char* item = strtok_s(list, ",", &next); item && slot < 4; item = strtok_s(nullptr, ",", &next), ++slot) {
		Pick& p = g_force[slot];
		sscanf_s(item, "%7[^/]/%d/%d", p.code, static_cast<unsigned>(sizeof(p.code)), &p.costume, &p.colour);
	}
	g_forcing = true;
	g_slotInfo = reinterpret_cast<SlotInfoFn>(Rebase(g_build->charaSlotInfo));
	g_finished = reinterpret_cast<FinishedFn>(Rebase(g_build->versusCharaFinished));
	DetourAttach(reinterpret_cast<PVOID*>(&g_slotInfo), reinterpret_cast<PVOID>(SlotInfoHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_finished), reinterpret_cast<PVOID>(FinishedHook));
	Log("match: forcing picks %s", force);
}

} // namespace sfxt
