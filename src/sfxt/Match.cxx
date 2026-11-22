// Match setup: the room's picks become the Versus match.
//
// VersusMode's CharaSelectEvent::Finished handler builds the Battle::Request from
// the four select slots (point/partner per side), asking the select event for each
// slot's decided pick (vf37). While that handler runs, the slot info it reads is
// replaced by the forced pick, so the game's own code builds the Request (gems,
// costume customisation and all) from it.
//
// A forced match skips the select screens: the mode flow goes from Versus (or the result
// screen's Change Character) straight to the VS screen, and VersusEvent::Started first
// fills the Request itself, as the title demo does. Should a select screen still run, its
// cursors start on the forced characters (CharaSelectSetting::GetLastChara) and confirm
// is pressed on the first pad until the battle starts.
//
// SFXT_FORCE_PICKS="RYU/1/1,KEN,KAZ,JIN": slots 0..3 = side 1 point, partner, side 2
// point, partner; "/costume/colour" optional. Test hook until the room supplies picks.
// SFXT_FORCE_STAGE="ELV/0": stage code and floor (const.lua fields), replaced when
// the stage select finishes, so a random pick on one PC cannot differ from the other.
// SFXT_ALL_HUMAN=1: every player in the Request is human (netplay: GGPO feeds both
// sides' pads, so a CPU player there would run its AI on one PC only).
// SFXT_PAD_LOG=1 logs menu pad changes; SFXT_CONFIRM=<hex mask> overrides the confirm bit.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <detours/detours.h>

#include "EmberNetClient.hxx"
#include "FastBoot.hxx"
#include "Guests.hxx"
#include "net/FighterLoadout.hxx"
#include "Instance.hxx"
#include "MenuNotices.hxx"
#include "MenuPad.hxx"
#include "OnlineLobby.hxx"
#include "Room.hxx"
#include "RoomLink.hxx"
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
bool g_driving, g_padLog, g_holdPads, g_releasePads;
unsigned g_menuPadHeld;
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

// MSVC std::string as the game passes it by value (28 bytes on the stack): chars inline
// below 16, else a pointer (only read: never passed by value then, the callee frees it).
struct GameString {
	char chars[16];
	size_t size, capacity, pad;
	explicit GameString(const char* s) : chars(), size(strlen(s)), capacity(size < 16 ? 15 : size), pad() {
		if (size < 16) memcpy(chars, s, size + 1);
		else *reinterpret_cast<const char**>(chars) = s;
	}
};

using FlowRowFn = const void*(__fastcall*)(const BYTE* message, void* map, const BYTE* state, const BYTE* kind);
FlowRowFn g_flowRow;

bool Is(const BYTE* s, const char* text) { return !strcmp(Code(s), text); }

// I10 "flow: <state> <kind> <message>" (D17): every mode-flow step the game takes, so the e2e verdict sees where the
// native online flow is without new RE. A screen that asks again for the same row logs once.
void LogFlow(const BYTE* message, const BYTE* state, const BYTE* kind) {
	static std::string last;
	std::string line = std::string(Code(state)) + " " + Code(kind) + " " + Code(message);
	if (line == last) return;
	Log("flow: %s", line.c_str());
	last = std::move(line);
}

// Fast boot (FastBoot.hxx, FAST_BOOT.md §6). g_fastBootPress is done from the start when fast boot is off.
bool g_fastBoot, g_countdownFrozen;
fastboot::Press g_fastBootPress;

// Seconds since this process was created (the player's wait from the launcher's start).
double SecondsSinceStart() {
	FILETIME created, exited, kernel, user, now;
	if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
	GetSystemTimeAsFileTime(&now);
	auto ticks = [](const FILETIME& t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
	return static_cast<double>(ticks(now) - ticks(created)) / 1e7;
}

// H1: AutoSave's Next takes Opening's Next row (to Title, with its fades): no logos, no opening movie. Advertise
// leaving ends the boot's press.
const void* FastBootRow(const BYTE* message, void* map, const BYTE* state, const BYTE* kind) {
	if (fastboot::SkipsIntro(Code(state), Code(kind), Code(message))) {
		static const GameString next(fastboot::kIntroSkip.message), opening(fastboot::kIntroSkip.state), transit(fastboot::kIntroSkip.kind);
		const void* row = g_flowRow(reinterpret_cast<const BYTE*>(&next), map, reinterpret_cast<const BYTE*>(&opening),
		                            reinterpret_cast<const BYTE*>(&transit));
		if (static bool logged; !logged) {
			logged = true;
			Log(row ? "fastboot: AutoSave Next -> Title (logos, opening skipped)" : "fastboot: no Opening Next row, the logos run");
		}
		return row; // null: the stock row
	}
	if (g_fastBootPress.Pending()) switch (fastboot::LeavesAdvertise(Code(state), Code(kind), Code(message))) {
		case fastboot::Leave::MainMenu:
			Log("fastboot: main menu after %.1f s (%d Start press%s)", SecondsSinceStart(), g_fastBootPress.Presses(),
			    g_fastBootPress.Presses() == 1 ? "" : "es");
			g_fastBootPress.Done();
			break;
		case fastboot::Leave::Invitation:
			Log("fastboot: invitation after %.1f s", SecondsSinceStart());
			g_fastBootPress.Done();
			break;
		case fastboot::Leave::No: break;
		}
	return nullptr;
}

// The flow table the last lookup used (FlowRowExists) and its empty row (OnlineBuild::flowEmptyRow: a miss, rebased).
std::atomic<void*> g_flowMap{nullptr};
uintptr_t g_flowEmptyRow;

bool IsMiss(const void* row) { return !row || (g_flowEmptyRow && reinterpret_cast<uintptr_t>(row) == g_flowEmptyRow); }

// Versus Launch (main menu) and Change Character (result screen) take the stage select's
// Next row instead: on to the VS screen.
const void* __fastcall FlowRowHook(const BYTE* message, void* map, const BYTE* state, const BYTE* kind) {
	LogFlow(message, state, kind);
	g_flowMap.store(map);
	if (g_fastBoot)
		if (const void* row = FastBootRow(message, map, state, kind)) return row;
	// FLOW: on the way to the lobby, NetworkMode's Init takes the invitation entry's row (LobbyFlow.hxx); HOOKS: the
	// root's Launch Invitation takes the invitation's Transit EndlessBattle (LobbyHooks.hxx).
	if (const lobby::Row* swap = lobby::SwapRow(Code(state), Code(kind), Code(message))) {
		// As the game's strings; the lookup copies its keys (C 0xBD2900), so they may live on the stack.
		const GameString swapMessage(swap->message), swapState(swap->state), swapKind(swap->kind);
		if (const void* row = g_flowRow(reinterpret_cast<const BYTE*>(&swapMessage), map, reinterpret_cast<const BYTE*>(&swapState),
		                                reinterpret_cast<const BYTE*>(&swapKind));
		    !IsMiss(row))
			return row;
		Log("lobby: no %s %s %s row: the game's own", swap->state, swap->kind, swap->message);
	}
	if (g_forcing && ((Is(state, "VersusMode") && Is(message, "Init")) || (Is(state, "VersusBattle") && Is(message, "CharaSelect")))) {
		static const GameString next("Next"), stageSelect("VersusStageSelect"), transit("Transit");
		Log("match: %s %s skips the select screens", Code(state), Code(message));
		return g_flowRow(reinterpret_cast<const BYTE*>(&next), map, reinterpret_cast<const BYTE*>(&stageSelect), reinterpret_cast<const BYTE*>(&transit));
	}
	return g_flowRow(message, map, state, kind);
}

using RequestCreateFn = void(__stdcall*)(void* mode);
using CharaInitFn = void(__thiscall*)(BYTE* info);
using CodeFn = void(__stdcall*)(void* out, GameString code);
RequestCreateFn g_requestCreate;
CharaInitFn g_charaInit;
CodeFn g_charaCode, g_stageBgm;
uintptr_t g_setChara, g_begin, g_commit;

void SetChara(int slot, void* request, BYTE* info) {
	uintptr_t fn = g_setChara;
	__asm {
		push info
		push request
		mov eax, slot
		call dword ptr [fn]
	}
}

// Request data groups are written between a begin and a commit (0 rules, 3 players,
// 4 characters, 5 stage, 6 BGM).
void Begin(int group, void* request) {
	uintptr_t fn = g_begin;
	__asm {
		push request
		mov eax, group
		call dword ptr [fn]
	}
}

void Commit(int group, void* request) {
	uintptr_t fn = g_commit;
	__asm {
		push request
		mov ecx, group
		call dword ptr [fn]
	}
}

// The VS screen shows the characters the select screen preloaded (ModeEvent+0xD8). A
// replay builds that list without a select (empty preload), so does this.
constexpr size_t kCharaInfo = 0x100, kCharaList = 0xD8;
using MallocFn = void*(__cdecl*)(size_t size);
using ListInitFn = void(__stdcall*)(BYTE* list);
MallocFn g_gameMalloc;
ListInitFn g_charaListInit;
uintptr_t g_sharedReset, g_charaListAdd, g_slotNode, g_slotInsert;

void SetVersusCharas(BYTE* mode, BYTE (*info)[kCharaInfo]) {
	auto* list = static_cast<BYTE*>(g_gameMalloc(0x40));
	BYTE pad = static_cast<BYTE>(16 - (reinterpret_cast<uintptr_t>(list) & 15)); // the game's aligned new
	list += pad;
	list[-1] = pad;
	g_charaListInit(list);
	void* shared = mode + kCharaList;
	uintptr_t resetFn = g_sharedReset, addFn = g_charaListAdd, nodeFn = g_slotNode, insertFn = g_slotInsert;
	__asm {
		push shared
		mov eax, list
		call dword ptr [resetFn]
	}
	for (int slot = 0; slot < 4; ++slot) {
		GameString code(g_force[slot].code);
		auto* field = reinterpret_cast<int*>(info[slot]);
		int costume = field[1], colour = field[2];
		BYTE* custom = info[slot] + 0x28;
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

// What the select screens' Finished handlers would have written: a new Request (rules and
// players from the options and pads), the forced characters, stage and its BGM.
// ponytail: no gems, voice 0 (the game's own fallback); fill them if a room sets them.
void FillRequest(BYTE* mode) {
	g_requestCreate(mode);
	void* request = *reinterpret_cast<void**>(mode + kRequest);
	BYTE info[4][kCharaInfo] = {}; // the ctor leaves +0x5A.. and +0x68..: stack bytes differ per peer
	for (int slot = 0; slot < 4; ++slot) {
		const Pick& p = g_force[slot];
		g_charaInit(info[slot]);
		auto* field = reinterpret_cast<int*>(info[slot]);
		field[1] = p.costume ? p.costume : 1;
		field[2] = p.colour ? p.colour : 1;
		field[3] = 1;
		g_charaCode(info[slot], GameString(p.code));
		field[7] = slot & 1; // partner
		SetChara(slot, request, info[slot]);
	}
	Commit(4, request);
	GameString stageCode(*g_stage ? g_stage : "UWZ");
	DWORD stage[4] = {};
	g_stageLookup(stage, reinterpret_cast<BYTE*>(&stageCode));
	stage[1] = g_floor;
	BYTE* data = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(request) + 4);
	Begin(5, request);
	memcpy(data + 0xA4, stage, sizeof stage);
	Commit(5, request);
	DWORD bgm = 0;
	g_stageBgm(&bgm, stageCode);
	Begin(6, request);
	*reinterpret_cast<DWORD*>(data + 0xB4) = bgm;
	Commit(6, request);
	Commit(7, request);
	SetVersusCharas(mode, info);
	Log("match: request filled without the select screens");
}

FinishedFn g_versusCreated;

void __fastcall VersusCreatedHook(void* mode, void* /*edx*/, void* message) {
	if (g_forcing) FillRequest(static_cast<BYTE*>(mode));
	g_versusCreated(mode, message);
}

// Lab: the Request's Battle::Setting as hex, to diff the peers' logs. Plain ranges, then
// the raw elements of its three vectors (+0x74, +0x84, +0x94: begin, end).
void LogSetting(const BYTE* data) {
	auto hex = [](const char* what, const BYTE* p, size_t n) {
		std::string line;
		char b[3];
		for (size_t i = 0; i < n; ++i) line += (sprintf_s(b, "%02x", p[i]), b);
		Log("setting: %s %s", what, line.c_str());
	};
	hex("+0x00", data, 0x74);
	hex("+0xa4", data + 0xA4, 0x14);
	hex("+0xb8", data + 0xB8, 0x1C);
	hex("+0x104", data + 0x104, 0x80);
	for (size_t v : {0x74, 0x84, 0x94}) {
		const BYTE* begin = *reinterpret_cast<BYTE* const*>(data + v);
		const BYTE* end = *reinterpret_cast<BYTE* const*>(data + v + 4);
		char what[16];
		sprintf_s(what, "v%zx", v);
		if (begin && end > begin && end - begin < 0x2000) hex(what, begin, end - begin);
	}
}

// As the native online StartLoad (host 0x7C0AD0, guest 0x7B3B60): the host's Battle::Setting
// is the match's, so both peers build the same battle whatever their saves and options
// hold. The host assigns its Setting into a StartLoad message and serializes that; the guest
// deserializes into a fresh StartLoad and assigns its Setting (message +0xC) over its own.
// The match's P1 player has the host's part here (the room's host may not be playing).
// Stream: +0xC 0 write / 1 read, +0x10 cursor, +0x14 bytes written, +0x18 the buffer (the
// string reader 0xB44230 bounds the cursor against it, so it must be inline).
constexpr DWORD kStreamMax = 0x7D0;
struct SettingStream {
	DWORD unused[3];
	DWORD reading;
	BYTE* cursor;
	DWORD size;
	BYTE data[kStreamMax];
};
constexpr size_t kStartLoadSetting = 0xC;

struct StartLoad {
	alignas(8) BYTE bytes[0x400]; // the game's message is 0x1B8 bytes
	StartLoad() { reinterpret_cast<void(__stdcall*)(BYTE*)>(Rebase(g_build->startLoadCtor))(bytes); }
	~StartLoad() { reinterpret_cast<void(__stdcall*)(BYTE*)>(Rebase(g_build->settingDtor))(Setting()); }
	BYTE* Setting() { return bytes + kStartLoadSetting; }
};

void AssignSetting(BYTE* to, const BYTE* from) {
	reinterpret_cast<void(__stdcall*)(BYTE*, const BYTE*)>(Rebase(g_build->settingAssign))(to, from);
}

void SyncSetting(BYTE* data) {
	using SerializeFn = void(__thiscall*)(BYTE* message, SettingStream* stream);
	if (RoomLeads()) {
		StartLoad message;
		AssignSetting(message.Setting(), data);
		SettingStream stream{};
		stream.cursor = stream.data;
		reinterpret_cast<SerializeFn>(Rebase(g_build->startLoadWrite))(message.bytes, &stream);
		std::string hex;
		char b[3];
		for (DWORD i = 0; i < stream.size; ++i) hex += (sprintf_s(b, "%02x", stream.data[i]), b);
		RoomSendSetting(hex);
		Log("match: sent the Battle::Setting (%lu bytes)", stream.size);
		return;
	}
	std::string hex;
	const DWORD start = GetTickCount();
	while (!RoomTakeSetting(hex)) {
		if (GetTickCount() - start > 20000) {
			Log("match: no Battle::Setting from P1 in 20 s, keeping the local one");
			return;
		}
		Sleep(5);
	}
	SettingStream stream{}; // the reader has no bounds: a short message reads zeros
	stream.reading = 1;
	stream.cursor = stream.data;
	for (size_t i = 0; i < hex.size() / 2 && i < kStreamMax; ++i) stream.data[i] = static_cast<BYTE>(strtoul(hex.substr(i * 2, 2).c_str(), nullptr, 16));
	StartLoad message;
	reinterpret_cast<SerializeFn>(Rebase(g_build->startLoadRead))(message.bytes, &stream);
	const long read = static_cast<long>(stream.cursor - stream.data);
	if (read != static_cast<long>(hex.size() / 2)) {
		Log("match: P1's Battle::Setting read back %ld of %zu bytes: keeping the local one", read, hex.size() / 2);
		return;
	}
	AssignSetting(data, message.Setting());
	Log("match: took P1's Battle::Setting (%ld bytes)", read);
}

void __fastcall StartedHook(void* mode, void* /*edx*/, void* message) {
	g_forcedStarted = g_forcing;
	if (g_forcing) {
		// Fields the select screens would write that a forced Request leaves as heap bytes
		// (zero on the Deck, junk on Windows): each character's +0x5A and +0x68, each
		// player's +0x18 and +0x300. Zero on both peers, as a fresh Deck heap has them.
		BYTE* data = *reinterpret_cast<BYTE**>(*reinterpret_cast<BYTE**>(static_cast<BYTE*>(mode) + kRequest) + 4);
		auto each = [&](size_t vector, size_t size, auto&& f) {
			BYTE* end = *reinterpret_cast<BYTE**>(data + vector + 4);
			for (BYTE* e = *reinterpret_cast<BYTE**>(data + vector); e && e < end; e += size) f(e);
		};
		each(0x94, 0xB0, [](BYTE* chara) {
			*reinterpret_cast<WORD*>(chara + 0x5A) = 0;
			*reinterpret_cast<DWORD*>(chara + 0x68) = 0;
		});
		each(0x74, 0x304, [](BYTE* player) {
			*reinterpret_cast<DWORD*>(player + 0x18) = 0;
			*reinterpret_cast<DWORD*>(player + 0x300) = 0;
		});
		SyncSetting(data);
		LogSetting(data);
	}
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
constexpr DWORD kConfirm = menupad::kConfirm;
constexpr DWORD kStart = fastboot::kStartButton; // pause (pad log: pressed, then the battle froze)

void EnterVersusNow(DWORD* entry);
void LobbyPressNow(DWORD* entry);
void NoticePressNow(DWORD* entry);
void Press(DWORD* entry, DWORD mask);

// The pad manager's input devices (OnlineBuild::padDevices / padAssign): a getter of the static device list, and the
// assign PadPressed uses when an unassigned device presses (eax manager, ecx menu pad, stack device; ret 4).
// The getter returns a fixed address (C 0x7C9A40 `mov eax,11CB7FCh`, S 0x7CE650 `mov eax,11D1A24h`). The layout below
// is as mapped at that returned address: first, last, end of the Device* array. It is not asserted to be a stock VC9
// std::vector (that one can carry an allocator word ahead of _Myfirst); the fields start at the returned pointer.
struct GameDeviceList {
	void** first;
	void** last;
	void** end;
};
using PadDevicesFn = const GameDeviceList*(__cdecl*)();
PadDevicesFn g_padDevices;
uintptr_t g_padAssign;

void AssignPad(BYTE* manager, int pad, int device) {
	uintptr_t fn = g_padAssign;
	__asm {
		push device
		mov eax, manager
		mov ecx, pad
		call dword ptr [fn]
	}
}

// A device's own status, its vtable slot 7 (thiscall, no arguments): 0 when it can be read, -1 when not. PadDevice
// (an XInput slot) and DirectInputDevice ask the input manager for their slot (C 0x52E070 / 0x52EA10:
// `-(mgr->vf9(index) != 1)`, 1 = the last XInputGetState succeeded, C 0x580A00); the keyboards answer 0 (C 0x4BF1F0).
// Hex-Rays on the RTTI-named vtables of both builds (FAST_BOOT_CHECK.md): Steam S 0x52D7E0 / 0x52E130, keyboards S 0x511580.
bool DeviceConnected(void* device) {
	using StatusFn = int(__thiscall*)(void*);
	return reinterpret_cast<StatusFn>((*reinterpret_cast<void***>(device))[7])(device) == 0;
}

// Menu pad 0 gets the device the player most likely holds (fastboot::PickDevice); -1 when there is none. Called on
// every armed title frame, so only the device count is read each frame: the names, the log line and the assign happen
// once per new count (DirectInput can enumerate after the first title frame; an assign that left pad 0 without a
// device waits for the count to change rather than retrying every frame).
int GiveFirstPadADevice(BYTE* manager) {
	if (!g_padDevices || !g_padAssign) return -1;
	const GameDeviceList* list = g_padDevices();
	void* const* begin = list->first;
	void* const* end = list->last;
	const size_t count = begin && end > begin ? static_cast<size_t>(end - begin) : 0;
	static size_t triedCount = SIZE_MAX;
	if (count == triedCount) return -1;
	triedCount = count;
	std::vector<fastboot::Device> devices;
	for (size_t i = 0; i < count; ++i)
		devices.push_back({begin[i] ? ClassName(begin[i]) : "", begin[i] && DeviceConnected(begin[i])});
	const int device = fastboot::PickDevice(devices);
	std::string all;
	for (size_t i = 0; i < devices.size(); ++i)
		all += (i ? ", " : "") + std::to_string(i) + " " + devices[i].className + (devices[i].connected ? "" : " (not connected)");
	Log("fastboot: no menu pad has a device; pad 0 gets device %d of [%s]", device, all.c_str());
	if (device >= 0) AssignPad(manager, 0, device);
	return device;
}

// H2: the boot's Start, on the first pad with a device, for one frame (held, pressed, repeat), the way a player's
// press reaches the title. The title's own code then makes that pad the controller and starts the save load. At the
// first title no pad has a device (the game gives one to the pad a device's Start reaches), so pad 0 gets one first.
void FastBootPress(BYTE* manager) {
	if (!g_fastBootPress.Armed()) return;
	auto* entry = reinterpret_cast<DWORD*>(manager);
	int devices[4];
	for (int i = 0; i < 4; ++i) devices[i] = static_cast<int>(entry[i * kPadEntry / 4]);
	int pad = fastboot::PickPad(devices);
	if (pad < 0 && GiveFirstPadADevice(manager) >= 0 && static_cast<int>(entry[0]) >= 0) pad = 0;
	if (pad < 0) return; // no device yet: armed until one shows
	Press(entry + pad * kPadEntry / 4, fastboot::kStartButton);
	g_fastBootPress.Taken();
	Log("fastboot: Start at the title (pad %d, device %d, press %d)", pad, static_cast<int>(entry[pad * kPadEntry / 4]), g_fastBootPress.Presses());
}

// SFXT_PRESS=1 (unattended tests): <data dir>\press.txt holds a hex button mask (each e2e instance has its own
// SFXT_DATA_DIR); it is pressed on pad 0 for 6 frames and the file removed. No window focus needed. The file is looked
// for by a thread of its own, four times a second (HITCH): the pad hook runs on the game thread in battles too, and a
// file open there can stall. A press read waits until the game thread takes it; the file is read again only then.
constexpr uint64_t kTestPressPending = 1ull << 32;
bool TakeTestPress(DWORD& mask) {
	static std::atomic<uint64_t> pending{0}; // kTestPressPending | mask, 0 when none
	static const bool polling = [] {
		const std::wstring path = getenv("SFXT_PRESS") ? instance::DataPath(L"press.txt") : std::wstring();
		if (path.empty()) return false;
		CloseHandle(CreateThread(nullptr, 0, [](void* arg) -> DWORD {
			const std::wstring path = *static_cast<const std::wstring*>(arg);
			delete static_cast<const std::wstring*>(arg);
			for (;; Sleep(250)) {
				if (pending.load()) continue;
				FILE* f = _wfopen(path.c_str(), L"r");
				if (!f) continue;
				DWORD read = 0;
				const bool ok = fscanf_s(f, "%lx", &read) == 1;
				fclose(f);
				DeleteFileW(path.c_str());
				Log(ok ? "match: test press %08lx" : "match: test press file unreadable (%lx)", read);
				if (ok) pending = kTestPressPending | read;
			}
		}, new std::wstring(path), 0, nullptr));
		return true;
	}();
	if (!polling) return false;
	const uint64_t taken = pending.exchange(0);
	if (!taken) return false;
	mask = static_cast<DWORD>(taken);
	return true;
}

void SelectWaitNow();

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
	// An overlay has the controls: the game's menus see no buttons (device kept). After it
	// closes they stay held until every button is up, so the Back that closed it is not
	// also the menu's Back.
	g_menuPadHeld = 0;
	for (int i = 0; i < 4; ++i) g_menuPadHeld |= entry[i * kPadEntry / 4 + 1];
	if (g_releasePads) {
		bool up = true;
		for (int i = 0; i < 4; ++i) up = up && !entry[i * kPadEntry / 4 + 1];
		if (up) g_holdPads = g_releasePads = false;
	}
	if (g_holdPads)
		for (int i = 0; i < 4; ++i) memset(entry + i * kPadEntry / 4 + 1, 0, kPadEntry - 4);
	FastBootPress(manager); // after the hold: the boot's press goes ahead while an early room (SFXT_ROOM) is open
	static DWORD pressMask, pressFrames;
	if (!pressFrames && TakeTestPress(pressMask)) pressFrames = 6; // SFXT_PRESS (TakeTestPress)
	PollOnlineSeat();
	LobbyPressNow(entry); // before the room's and the test's presses: it reads the player's own moves first
	NoticePressNow(entry); // after it: the notice's Confirm or Back is no cursor move of the player's
	SelectWaitNow();
	EnterVersusNow(entry);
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
	// Start pauses Versus on this machine alone: in a netplay battle the other kept playing
	// and the two never matched again (a frozen checksum in a player's log).
	if (NetplayBattle())
		for (int i = 0; i < 4; ++i)
			for (int word : {1, 2, 4}) entry[i * kPadEntry / 4 + word] &= ~kStart;
}

// Main menu: its SceneMgr exists while it runs (all 8 MainMenuEvent variants construct it).
// The room's start walks it like a player: cursor to Versus, then confirm through the
// Versus screens until the select screens drive themselves. (Sending "Versus" through
// SceneMgr::OnMenu as the Versus window does left a black screen.)
using SceneMgrCtorFn = void*(__stdcall*)(void* self, void* a2);
using SceneMgrDtorFn = void*(__thiscall*)(void* self, unsigned flags);
SceneMgrCtorFn g_sceneMgrCtor;
SceneMgrDtorFn g_sceneMgrDtor;
void* g_sceneMgr;
int g_sceneMgrFrames; // menu frames since it was built
bool g_enterVersus;
bool g_cursorOnOnline; // the online item opened the room: the cursor is two below Arcade
void* g_resultMenu;    // the result screen's menu while it runs
// Where the main menu's cursor is, for FLOW's press (lobby::Cursor): main menus built so far (the first one starts on
// Arcade; a later one is put back on the last item), the build the online item opened the room from, and whether
// the player moved the cursor since the menu was built and since that item was chosen.
int g_menuBuilds, g_onlineItemBuild;
bool g_movedSinceBuild, g_movedSinceOnlineItem;

// The game's notices (MenuNotices.hxx, NOTICES.md): every dialog DialogOpen opens, and whether the main menu takes
// input (its notice chain ended in OnlineBuild::mainMenuReady since the main menu's SceneMgr was built; its dtor
// clears it). DialogOpen and mainMenuReady may run on another thread than the pad update, so the answerer is behind
// a lock and the flag is atomic.
std::mutex g_noticeLock;
notices::Answerer g_notices;
std::atomic<bool> g_mainMenuTakesInput{false};
using DialogManagerFn = BYTE*(__cdecl*)();
DialogManagerFn g_dialogManager;
std::atomic<uint32_t> g_selectWaitHandle{0}; // the newest ID_DLG_NOB_0405's handle (DialogOpenHook)
std::atomic<bool> g_selectWaitShown{false};

// The dialog manager's and its MessageBoxWindow's fields (both builds; OnlineBuild.cxx, NOTICES.md §2): the shown
// window, the manager's step (0 idle, 2 shown), the window's state (3 idle, reading the pads) and its handle.
constexpr size_t kManagerWindow = 0x0C, kManagerStep = 0x14, kWindowState = 0x48, kWindowHandle = 0x64;
constexpr uint32_t kStepShown = 2, kWindowIdle = 3;

// The dialog manager as the game's own waits read it (OnlineBuild::dialogManager). The pad update's thread.
notices::DialogView ReadDialogs() {
	notices::DialogView view;
	BYTE* manager = g_dialogManager ? g_dialogManager() : nullptr;
	if (!manager) return view;
	const uint32_t step = *reinterpret_cast<const uint32_t*>(manager + kManagerStep);
	view.busy = step != 0;
	if (const BYTE* window = *reinterpret_cast<BYTE* const*>(manager + kManagerWindow)) {
		view.takesInput = step == kStepShown && *reinterpret_cast<const uint32_t*>(window + kWindowState) == kWindowIdle;
		view.handle = *reinterpret_cast<const uint32_t*>(window + kWindowHandle);
	}
	return view;
}

void LogNoticeNotes() {
	for (const std::string& note : g_notices.TakeNotes()) Log("%s", note.c_str());
}

void* __stdcall SceneMgrCtorHook(void* self, void* a2) {
	void* result = g_sceneMgrCtor(self, a2);
	g_sceneMgr = self;
	g_sceneMgrFrames = 0;
	g_resultMenu = nullptr;
	++g_menuBuilds;
	g_movedSinceBuild = false;
	// The main menu comes after the save has loaded (its rank included), and before the Online Battle item checks it.
	// The default rank only with Ember's native online (the online item's own test, less the seat): the game's own xlive
	// keeps a never benchmarked save as it is.
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name))
		instance::PreseedComputerRank(*online, NativeOnlineEnabled(getenv("SFXT_NATIVE_ONLINE"), EmberNetClient::Get().Version()));
	return result;
}

void* __fastcall SceneMgrDtorHook(void* self, void* /*edx*/, unsigned flags) {
	if (self == g_sceneMgr) {
		g_sceneMgr = nullptr;
		g_mainMenuTakesInput.store(false); // the next main menu runs its notice chain again
	}
	return g_sceneMgrDtor(self, flags);
}

// The main menu's online item (Games for Windows LIVE sign-in): its jump table case runs OnlineItemCase. With Ember's
// xlive and a seat in an Ember room it goes on to the game's own case (the native online menus, D15); otherwise the
// room opens instead (the stub xlive fails the sign-in) and the handler takes its normal exit.
DWORD g_topMenuBusy;
uintptr_t g_topMenuExit;
uintptr_t g_onlineItemNative; // the table's own case 2, read before it is replaced (C 0xB339AB)
bool __cdecl OnlineItemGoesNative() {
	EmberNetClient& net = EmberNetClient::Get();
	const int version = net.Version();
	EmberNetMember self{};
	const bool seated = version > 0 && net.Self(self);
	if (ChooseOnlineItem(getenv("SFXT_NATIVE_ONLINE"), version, seated) == OnlineItem::Native) {
		Log("online: native item (xlive Ember v%d)", version);
		return true;
	}
	Log("online: room overlay item");
	g_cursorOnOnline = true;
	g_onlineItemBuild = g_menuBuilds;
	g_movedSinceOnlineItem = false;
	OpenRoomOverlay();
	return false;
}
__declspec(naked) void OnlineItemCase() {
	__asm {
		pushad                       ; the game's case runs with the registers the switch left
		call OnlineItemGoesNative
		test al, al
		popad                        ; keeps the flags
		jnz native
		mov eax, g_topMenuBusy
		mov dword ptr [ebx + eax], 0 ; the window takes input again
		jmp dword ptr [g_topMenuExit]
	native:
		jmp dword ptr [g_onlineItemNative]
	}
}

// Result screen after a Versus match: Result::Menu at +0xA0 (windows +0x4/+0xC, choices
// +0x14/+0x18: -1 undecided, 0 Rematch, 1 Change Character, 2 Main Menu). A room match
// returns to the room there; the room's next start takes Change Character, whose select
// screens the forced picks then drive.
using BattleEventFn = void(__thiscall*)(void* self, void* a2);
BattleEventFn g_battleEvent;

bool g_matchOver; // the result screen was handed to the room (once per match)
// A room match's result menu is the game's own, outside GGPO: a Rematch picked there restarts
// the battle on that side only, a desync. Its pads stay held (MatchResultPending) until the room
// starts the next match (Change Character, below) or closes.
bool g_resultHeld;

void __fastcall BattleEventHook(void* self, void* /*edx*/, void* a2) {
	auto* menu = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(self) + 0xA0);
	if (menu && !g_matchOver && g_forcing) {
		g_matchOver = true;
		if (!g_resultHeld) Log("match: result screen, back to the room");
		g_resultHeld = true;
		RoomMatchOver();
	}
	g_resultMenu = menu;
	if (menu && g_enterVersus) {
		for (size_t window : {0x4, 0xC})
			if (*reinterpret_cast<void**>(menu + window)) *reinterpret_cast<int*>(menu + 0x14 + (window == 0xC ? 4 : 0)) = 1;
		g_enterVersus = false;
		Log("match: result screen, Change Character for the room's match");
	}
	g_battleEvent(self, a2);
}

constexpr DWORD kUp = menupad::kUp, kDown = menupad::kDown;

// Pad 0's menu entry gets one press of `mask` this frame.
void Press(DWORD* entry, DWORD mask) {
	entry[1] |= mask;
	entry[2] |= mask;
	entry[4] |= mask;
}

void EnterVersusNow(DWORD* entry) {
	// The main menu takes input once it has loaded and slid in: the Deck dropped a press
	// two seconds in. The cursor move is held 6 frames, like a test press.
	static DWORD move, moveFrames;
	if (moveFrames) {
		entry[1] |= move;
		if (--moveFrames == 0) {
			g_padFrame = 0;
			g_driving = true; // confirm every 20 frames until the battle starts
		}
		return;
	}
	if (!g_sceneMgr || ++g_sceneMgrFrames < 300) return;
	if (!g_enterVersus || g_resultMenu) return;
	g_enterVersus = false;
	Log("match: main menu, walking to Versus for the room's match");
	move = g_cursorOnOnline ? kUp : kDown;
	Press(entry, move);
	moveFrames = 6;
	g_cursorOnOnline = false;
}

// FLOW (LobbyFlow.hxx): the main menu's press that takes a player in a room on to LIVE Battle. The cursor is on that
// item when the room was opened from it and nothing moved it since in the same menu; on Arcade in the first main menu
// since boot (SFXT_ROOM) when nothing moved it; else not known, and the player picks the item.
void LobbyPressNow(DWORD* entry) {
	// HOOKS: the direct entry's calls and budgets run every pad frame (past its launch the main menu is gone).
	if (!g_sceneMgr) return lobby::DirectFrame(false);
	if (!g_holdPads) {
		DWORD pressed = 0;
		for (int i = 0; i < 4; ++i) pressed |= entry[i * kPadEntry / 4 + 2];
		if (pressed & menupad::kDpad) g_movedSinceBuild = g_movedSinceOnlineItem = true; // up, down, left, right
	}
	lobby::Cursor cursor = lobby::Cursor::Unknown;
	if (g_cursorOnOnline && g_onlineItemBuild == g_menuBuilds && !g_movedSinceOnlineItem) cursor = lobby::Cursor::OnlineItem;
	else if (g_menuBuilds == 1 && !g_movedSinceBuild) cursor = lobby::Cursor::Arcade;
	// The menu slides in for 300 frames (as EnterVersusNow waits) and takes no input while the room still holds it,
	// before its notices are done (an unlock took the presses: NOTICES.md) or while any dialog is up.
	bool ready = g_sceneMgrFrames >= 300 && !g_holdPads && !g_enterVersus && !g_resultMenu;
	if (ready && lobby::AnswersNotices()) ready = (!g_dialogManager || g_mainMenuTakesInput.load()) && !ReadDialogs().busy;
	if (const uint32_t press = lobby::MainMenuPress(ready, cursor)) {
		Press(entry, press);
		Log("lobby: main menu press %02x", static_cast<unsigned>(press));
	}
	lobby::DirectFrame(ready);
}

// Advertise::Title vf38 (a user is signed in): it waits for Start as titleWait does, without a countdown.
using TitleStateFn = void(__fastcall*)(void* title, void* edx, void* slot);
TitleStateFn g_titlePressWait;
void __fastcall TitlePressWaitHook(void* title, void* edx, void* slot) {
	FastBootAtTitle();
	g_titlePressWait(title, edx, slot);
}

// The notices on the way to the main menu (MenuNotices.hxx): while FLOW is on its way, the ones it knows are answered
// as a player would, one button when the box is idle. Nothing is read or pressed the rest of the time.
void NoticePressNow(DWORD* entry) {
	if (!g_dialogManager || !lobby::AnswersNotices()) return;
	const notices::DialogView view = ReadDialogs();
	uint32_t press = 0;
	{
		std::lock_guard<std::mutex> hold(g_noticeLock);
		press = g_notices.Frame(view);
		LogNoticeNotes();
	}
	if (press) {
		Press(entry, press);
		Log("notice: press %02x", static_cast<unsigned>(press));
	}
}

// H4: every dialog the game opens, by id (ID_DLG_SRG_0102 "create new save data?", ID_DLG_DLC_0000, ...), for the
// e2e harness, the first-start checks and the notices. Thiscall on the dialog manager with 12 stack arguments (ret
// 30h): the dialog's type (its buttons in the low byte), the id, ...; it returns the dialog's handle.
using DialogOpenFn = uint32_t(__fastcall*)(void* self, void* edx, uintptr_t type, const BYTE* id, uintptr_t a3, uintptr_t a4, uintptr_t a5,
                                           uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, uintptr_t a11, uintptr_t a12);
DialogOpenFn g_dialogOpen;
uint32_t __fastcall DialogOpenHook(void* self, void* edx, uintptr_t type, const BYTE* id, uintptr_t a3, uintptr_t a4, uintptr_t a5,
                                   uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, uintptr_t a11, uintptr_t a12) {
	if (id) Log("dialog: %s", Code(id));
	const uint32_t handle = g_dialogOpen(self, edx, type, id, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
	if (id) {
		if (!std::strcmp(Code(id), "ID_DLG_NOB_0405")) g_selectWaitHandle.store(handle);
		std::lock_guard<std::mutex> hold(g_noticeLock);
		g_notices.Opened(Code(id), static_cast<uint32_t>(type), handle);
	}
	return handle;
}

// BETA4: whether the select's wait box (the newest NOB_0405) is the one the dialog manager shows, once a pad frame
// (the game's thread), for the curtain's status line (Present's thread). Nothing is read before a NOB_0405 opened.
void SelectWaitNow() {
	const uint32_t handle = g_selectWaitHandle.load();
	bool shown = false;
	if (handle && g_dialogManager) {
		const notices::DialogView view = ReadDialogs();
		shown = view.busy && view.handle == handle;
	}
	if (g_selectWaitShown.exchange(shown) != shown) Log("select: ID_DLG_NOB_0405 %s", shown ? "shown (waiting for player(s))" : "gone");
}

// The main menu takes input (OnlineBuild::mainMenuReady, usercall: eax the main menu's event, kept for the game).
void __cdecl MainMenuTakesInput() {
	if (g_mainMenuTakesInput.exchange(true)) return;
	std::string seen;
	{
		std::lock_guard<std::mutex> hold(g_noticeLock);
		seen = g_notices.TakeSeen();
	}
	Log("menu: the main menu takes input, %.1f s after the start (dialogs since the last main menu: %s)", SecondsSinceStart(), seen.c_str());
}
uintptr_t g_mainMenuReady;
__declspec(naked) void MainMenuReadyHook() {
	__asm {
		pushad
		pushfd
		call MainMenuTakesInput
		popfd
		popad
		jmp dword ptr [g_mainMenuReady]
	}
}

// The dialog log and the notices: always (not only with fast boot), on a build with their addresses.
void AttachNotices() {
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!online || !online->dialogOpen) return;
	g_dialogOpen = reinterpret_cast<DialogOpenFn>(Rebase(online->dialogOpen));
	DetourAttach(reinterpret_cast<PVOID*>(&g_dialogOpen), reinterpret_cast<PVOID>(DialogOpenHook));
	if (!online->dialogManager || !online->mainMenuReady) return;
	g_dialogManager = reinterpret_cast<DialogManagerFn>(Rebase(online->dialogManager));
	g_mainMenuReady = Rebase(online->mainMenuReady);
	DetourAttach(reinterpret_cast<PVOID*>(&g_mainMenuReady), reinterpret_cast<PVOID>(MainMenuReadyHook));
}

// ROOM-BATTLE (EMBER-UI item 4): the online select sends this machine's picks from each slot's Info when it decides
// the slot (the player's confirm or the screen's timer; OnlineBuild::onlinePickDecide). BETA6: the players pick (Beta 5
// wrote the room's picks into the Info here); the hooks only log what each slot decided, for the problem report.
using OnlinePickFn = void(__fastcall*)(BYTE* listener, void* edx, int slot);
OnlinePickFn g_onlinePick;
constexpr size_t kPickEvent = 0x84, kPickSlots = 0x88, kPickSlotStride = 8, kPickSlotEntry = 0x70, kPickSlotInfo = 0x38;

bool LooksLikeCode(const BYTE* info) {
	const auto size = *reinterpret_cast<const size_t*>(info + kCodeSize);
	if (size < 1 || size > 7) return false;
	const char* code = Code(info);
	for (size_t i = 0; i < size; ++i)
		if (!((code[i] >= 'A' && code[i] <= 'Z') || (code[i] >= '0' && code[i] <= '9'))) return false;
	return true;
}

// A local slot's select info in the online select (event: the CharaSelectEvent), or null.
BYTE* SlotInfoOf(BYTE* event, int slot) {
	if (slot < 0 || slot >= 4) return nullptr;
	BYTE* slots = *reinterpret_cast<BYTE**>(event + kPickSlots);
	BYTE* entry = slots ? *reinterpret_cast<BYTE**>(slots + kPickSlotStride * slot + kPickSlotEntry) : nullptr;
	BYTE* info = entry ? entry + kPickSlotInfo : nullptr;
	return info && LooksLikeCode(info) ? info : nullptr;
}

// One local slot's pick in the online select, read only.
void LogPick(BYTE* event, int slot) {
	BYTE* info = SlotInfoOf(event, slot);
	if (info)
		Log("match: online select slot %d picked %s/%d/%d", slot, Code(info), *reinterpret_cast<int*>(info + kCostume), *reinterpret_cast<int*>(info + kColour));
}
void __fastcall OnlinePickHook(BYTE* listener, void* edx, int slot) {
	LogPick(listener - kPickEvent, slot);
	g_onlinePick(listener, edx, slot);
}

// The timer's decide (OnlineBuild::onlineSlotDecide, usercall: edi the slot, the event pushed): the same, from a thunk
// that keeps every register for the game's code.
uintptr_t g_slotDecide;
void __cdecl SlotDecided(BYTE* event, int slot) {
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!event || *reinterpret_cast<uintptr_t*>(event) != Rebase(online->charaSelectEventVftable)) {
		static bool logged;
		if (!logged) Log("match: online select decide: not the expected event (vftable), its pick is not logged");
		logged = true;
		return;
	}
	LogPick(event, slot);
}
__declspec(naked) void SlotDecideHook() {
	__asm {
		pushad
		pushfd
		push edi                  ; the slot
		push dword ptr [esp + 44] ; the event: past pushad (32), pushfd (4), the slot (4) and the return address (4)
		call SlotDecided
		add esp, 8
		popfd
		popad
		jmp dword ptr [g_slotDecide]
	}
}

// Info only (research sfxt-gems-colours-select 2026-11-22): the gem unit this machine's player chose in the online
// select's gem window (GemSettingWnd: the unit, never gem by gem, in the online mode 5). Its decide calls the online
// select's listener vf9 0xAAFEC0 (Community fc1d9604: thiscall listener = event + 0x84, slot; retn 4), which resolves
// the unit's 5 gem ids and sends them; the unit is the slot info's +0x50 (written by 0x9C7EE0 just before).
constexpr uintptr_t kGemUnitDecided = 0xAAFEC0;
constexpr size_t kSlotGemUnit = 0x50;
using GemUnitDecidedFn = void(__fastcall*)(BYTE* listener, void* edx, int slot);
GemUnitDecidedFn g_gemUnitDecided;
struct SentUnit { char code[8]; int unit; };
SentUnit g_sentUnit[4] = {{"", -1}, {"", -1}, {"", -1}, {"", -1}};
void __fastcall GemUnitDecidedHook(BYTE* listener, void* edx, int slot) {
	if (BYTE* info = SlotInfoOf(listener - kPickEvent, slot)) {
		SentUnit& sent = g_sentUnit[slot];
		strncpy_s(sent.code, Code(info), _TRUNCATE);
		sent.unit = info[kSlotGemUnit];
		Log("battle: select slot %d %s gem unit %d (this machine's player, sent)", slot, sent.code, sent.unit);
	}
	g_gemUnitDecided(listener, edx, slot);
}

void AttachOnlinePicks() {
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!online || !online->onlinePickDecide) return;
	if (online->guests) { // Community only (the guests' column marks it); the prologue checked
		static const BYTE kEntry[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
		if (!memcmp(reinterpret_cast<const void*>(Rebase(kGemUnitDecided)), kEntry, sizeof kEntry)) {
			g_gemUnitDecided = reinterpret_cast<GemUnitDecidedFn>(Rebase(kGemUnitDecided));
			DetourAttach(reinterpret_cast<PVOID*>(&g_gemUnitDecided), reinterpret_cast<PVOID>(GemUnitDecidedHook));
		} else Log("battle: gem unit probe off (0x%X holds other bytes)", static_cast<unsigned>(kGemUnitDecided));
	}
	g_onlinePick = reinterpret_cast<OnlinePickFn>(Rebase(online->onlinePickDecide));
	DetourAttach(reinterpret_cast<PVOID*>(&g_onlinePick), reinterpret_cast<PVOID>(OnlinePickHook));
	if (online->onlineSlotDecide && online->charaSelectEventVftable) {
		g_slotDecide = Rebase(online->onlineSlotDecide);
		DetourAttach(reinterpret_cast<PVOID*>(&g_slotDecide), reinterpret_cast<PVOID>(SlotDecideHook));
	}
}

void AttachFastBoot() {
	g_fastBoot = fastboot::Enabled(getenv("SFXT_FAST_BOOT"));
	Log("fastboot: %s", g_fastBoot ? "on" : "off");
	if (!g_fastBoot) g_fastBootPress.Done();
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!online) {
		if (g_fastBoot) Log("fastboot: no %s addresses: no signed-in title press, the attract demo stays", g_build->name);
		return;
	}
	if (!g_fastBoot) return;
	// The dialog log (FAST_BOOT.md H4) is AttachNotices', with or without fast boot.
	g_padDevices = reinterpret_cast<PadDevicesFn>(Rebase(online->padDevices));
	g_padAssign = Rebase(online->padAssign);
	g_titlePressWait = reinterpret_cast<TitleStateFn>(Rebase(online->titlePressWait));
	DetourAttach(reinterpret_cast<PVOID*>(&g_titlePressWait), reinterpret_cast<PVOID>(TitlePressWaitHook));
	switch (fastboot::FreezeCountdown(reinterpret_cast<uint8_t*>(Rebase(online->fastBootCountdown)))) {
	case fastboot::Countdown::Frozen:
	case fastboot::Countdown::AlreadyFrozen:
		g_countdownFrozen = true;
		Log("fastboot: title countdown frozen (no attract demo)");
		break;
	case fastboot::Countdown::Unknown: Log("fastboot: countdown bytes differ, demo not disabled"); break;
	case fastboot::Countdown::PatchFailed: Log("fastboot: countdown patch failed (error %lu), demo not disabled", GetLastError()); break;
	}
}

} // namespace

void LogBattleLoadouts(void* system) {
	// Battle::Detail::System +4: its Battle::Setting (the constructor 0x82C300 stores the shared copy 0x812F10 made of
	// the Request's); the chara records at +0x94 (0xB0 bytes): +0 the character definition, its code the std::string
	// at definition +4 (net/FighterLoadout.hxx for the rest). Community only, read only.
	const OnlineBuild* online = FindOnlineBuild(g_build->name);
	if (!online || !online->guests || !system) return;
	const BYTE* setting = *reinterpret_cast<BYTE* const*>(static_cast<BYTE*>(system) + 4);
	if (!setting) return;
	const BYTE* begin = *reinterpret_cast<BYTE* const*>(setting + 0x94);
	const BYTE* end = *reinterpret_cast<BYTE* const*>(setting + 0x98);
	if (!begin || end < begin || (end - begin) % 0xB0 || end - begin > 8 * 0xB0) return;
	int n = 0;
	for (const BYTE* record = begin; record < end; record += 0xB0, ++n) {
		const BYTE* definition = *reinterpret_cast<BYTE* const*>(record);
		const char* code = definition && LooksLikeCode(definition + 4) ? Code(definition + 4) : "";
		int unit = -1; // the unit this machine chose for that character, when one of its slots picked it
		for (const SentUnit& sent : g_sentUnit)
			if (*code && !strcmp(sent.code, code)) unit = sent.unit;
		Log("%s", net::LoadoutLine(n, code, net::ReadLoadout(record, unit)).c_str());
	}
	for (SentUnit& sent : g_sentUnit) sent = {"", -1}; // the next battle's select chooses again
}

bool FastBootAtTitle() {
	if (!g_fastBoot) return false;
	g_fastBootPress.AtTitle();
	return g_fastBootPress.Pending() && g_countdownFrozen;
}

void HoldMenuPads(bool hold) {
	if (hold) g_holdPads = true;
	g_releasePads = !hold && g_holdPads;
}

unsigned MenuPadHeld() { return g_menuPadHeld; }

bool MatchResultPending() { return g_resultHeld; }

void EnterVersus() { g_enterVersus = true; }

bool FlowRowExists(const char* state, const char* kind, const char* message) {
	void* map = g_flowMap.load();
	if (!map || !g_flowRow) return false;
	const GameString m(message), s(state), k(kind);
	return !IsMiss(g_flowRow(reinterpret_cast<const BYTE*>(&m), map, reinterpret_cast<const BYTE*>(&s), reinterpret_cast<const BYTE*>(&k)));
}

bool TakeForcedBattle() {
	const bool forced = g_forcedStarted;
	g_forcedStarted = false;
	if (forced) g_resultHeld = false;
	return forced;
}

void MatchBattleStarted() {
	if (g_driving) Log("match: battle started, select screens done");
	g_resultMenu = nullptr;
	g_matchOver = false;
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
		if (guests::IsGuest(p.code) && p.costume > 1) p.costume = 1; // their only costume
	}
	g_forcing = slot > 0;
	if (!g_forcing) g_resultHeld = false;
	*g_stage = 0;
	g_floor = 0;
	if (stage) sscanf_s(stage, "%7[^/]/%d", g_stage, static_cast<unsigned>(sizeof(g_stage)), &g_floor);
	g_allHuman = allHuman;
	Log("match: forcing picks %s, stage %s/%d%s", picks ? picks : "-", *g_stage ? g_stage : "-", g_floor, allHuman ? ", all human" : "");
}

const char* ForcedPickCode(int slot) {
	return slot >= 0 && slot < 4 ? g_force[slot].code : "";
}

bool SelectWaitShown() { return g_selectWaitShown.load(); }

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
	g_flowRow = reinterpret_cast<FlowRowFn>(Rebase(g_build->flowRow));
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name); online && online->flowEmptyRow) g_flowEmptyRow = Rebase(online->flowEmptyRow);
	DetourAttach(reinterpret_cast<PVOID*>(&g_flowRow), reinterpret_cast<PVOID>(FlowRowHook));
	AttachFastBoot();
	AttachNotices();
	AttachOnlinePicks();
	lobby::AttachHooks();
	g_requestCreate = reinterpret_cast<RequestCreateFn>(Rebase(g_build->versusRequestCreate));
	g_charaInit = reinterpret_cast<CharaInitFn>(Rebase(g_build->charaInit));
	g_charaCode = reinterpret_cast<CodeFn>(Rebase(g_build->charaCode));
	g_stageBgm = reinterpret_cast<CodeFn>(Rebase(g_build->stageBgm));
	g_setChara = Rebase(g_build->requestSetChara);
	g_begin = Rebase(g_build->requestBegin);
	g_commit = Rebase(g_build->requestCommit);
	g_gameMalloc = reinterpret_cast<MallocFn>(Rebase(g_build->gameMalloc));
	g_charaListInit = reinterpret_cast<ListInitFn>(Rebase(g_build->charaListInit));
	g_sharedReset = Rebase(g_build->sharedReset);
	g_charaListAdd = Rebase(g_build->charaListAdd);
	g_slotNode = Rebase(g_build->slotNode);
	g_slotInsert = Rebase(g_build->slotInsert);
	g_versusCreated = reinterpret_cast<FinishedFn>(Rebase(g_build->versusCreated));
	DetourAttach(reinterpret_cast<PVOID*>(&g_versusCreated), reinterpret_cast<PVOID>(VersusCreatedHook));
	g_sceneMgrCtor = reinterpret_cast<SceneMgrCtorFn>(Rebase(g_build->sceneMgrCtor));
	g_sceneMgrDtor = reinterpret_cast<SceneMgrDtorFn>(Rebase(g_build->sceneMgrDtor));
	g_battleEvent = reinterpret_cast<BattleEventFn>(Rebase(g_build->versusBattleEvent));
	DetourAttach(reinterpret_cast<PVOID*>(&g_sceneMgrCtor), reinterpret_cast<PVOID>(SceneMgrCtorHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_sceneMgrDtor), reinterpret_cast<PVOID>(SceneMgrDtorHook));
	DetourAttach(reinterpret_cast<PVOID*>(&g_battleEvent), reinterpret_cast<PVOID>(BattleEventHook));
	g_topMenuBusy = static_cast<DWORD>(g_build->topMenuBusy);
	g_topMenuExit = Rebase(g_build->topMenuExit);
	auto* onlineCase = reinterpret_cast<uintptr_t*>(Rebase(g_build->topMenuCases)) + 2;
	DWORD protect;
	if (VirtualProtect(onlineCase, sizeof *onlineCase, PAGE_EXECUTE_READWRITE, &protect)) {
		g_onlineItemNative = *onlineCase; // already relocated by the loader: an absolute address in this image
		*onlineCase = reinterpret_cast<uintptr_t>(OnlineItemCase);
		VirtualProtect(onlineCase, sizeof *onlineCase, protect, &protect);
	}
}

} // namespace sfxt
