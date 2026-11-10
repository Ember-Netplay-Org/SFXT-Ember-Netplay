// The direct lobby entry's game calls (BUILD_PLAN §3 HOOKS; LobbyCalls.hxx). Every address is an OnlineBuild HOOKS
// column (Community Fix v1.1; ADDRESSES.md "HOOKS"); the offsets below are from the same fix11.i64 copy
// (D:\sfxt-re\tmp\ida-online\hooks-fix11.i64, 2026-11-10), static only.
#include "LobbyCalls.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "OnlineBuild.hxx"
#include "Sfxt.hxx"

namespace sfxt::lobby::calls {
namespace {

const OnlineBuild* g_b;

// The flow manager (OnlineBuild::flowManager holds it): the running root event at +0xC (C 0xAF6310 moves +4 there; the
// getter 0xBC5560 copies it).
constexpr size_t kManagerRoot = 0x0C;
// SessionSystem_XLive (OnlineBuild::sessionSystem's getter, the static object C 0x1328938): Game_XLive embedded at
// +0x81C (the menu's `lea ecx, [eax+81Ch]`), Partner_XLive at +0x900 (0xA866A8).
constexpr size_t kGameXlive = 0x81C, kPartnerXlive = 0x900;
// Vftable slots: Game_XLive vf0 the current session (`this[6]`), vf2 create, vf6 busy; Partner_XLive vf10 a team of
// more than one; Session_XLive vf12 the local player, vf26 Ready; Player_XLive vf7 its ready bit.
constexpr int kGameSession = 0, kGameCreate = 2, kGameBusy = 6, kPartnerTeam = 10, kSessionPlayer = 12, kSessionReady = 26, kPlayerReady = 7;
constexpr size_t kSessionState = 0x18;
// The save data (manager+0x10) and its Endless create settings (+0x7C, FLOW's); the settings' +0x10 is an MSVC
// std::string (chars inline below 16, else a pointer; size +0x10, capacity +0x14 of it).
constexpr size_t kSaveData = 0x10, kEndlessCreate = 0x7C, kSettingsChara = 0x10, kStringSize = 0x10, kStringCapacity = 0x14;
constexpr int kCharaCodes = 55; // C 0xF84CD0 .. 0xF84DAC
// The dialog manager: its shown window (+0x0C, the window's handle at +0x64) and step (+0x14: 0 idle, 3 close asked,
// which its update C 0x9E06E0 takes to 4 and 0).
constexpr size_t kDialogWindow = 0x0C, kDialogStep = 0x14, kWindowHandle = 0x64;
constexpr uint32_t kDialogClose = 3;
// OnlineBattle::LobbyEvent: its step (+0xA8, 2 running: C 0xAAA500) and its LobbyNetwork's receive flag (+0x8C0, 1
// once running: 0xAAA500 `this[560] = 1`).
constexpr size_t kLobbyStep = 0xA8, kLobbyReceive = 0x8C0;
constexpr int kLobbyRunning = 2;

// MSVC std::string as the game reads it by pointer (28 bytes), its chars inline: only for a short constant (the launch's
// message, which the launch may keep a copy of, so never Match.cxx's borrowed pointer form).
struct InlineString {
	char chars[16];
	size_t size, capacity, pad;
	explicit InlineString(std::string_view s) : chars(), size((std::min)(s.size(), sizeof chars - 1)), capacity(15), pad() {
		memcpy(chars, s.data(), size);
	}
};
static_assert(kLaunchMessage.size() < 16, "the launch's message is an inline std::string");

// A pointer-sized read that cannot fault: an object found by a wrong layout is not there, not a crash.
bool Peek(const void* at, uintptr_t& out) {
	__try {
		out = *static_cast<const volatile uintptr_t*>(at);
		return true;
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool IsA(const void* object, uintptr_t vftable) {
	uintptr_t v = 0;
	return object && vftable && Peek(object, v) && v == Rebase(vftable);
}

uintptr_t Slot(const void* object, int slot) { return (*static_cast<const uintptr_t* const*>(object))[slot]; }

template <typename R>
R ThisCall(void* object, int slot) {
	using Fn = R(__thiscall*)(void*);
	return reinterpret_cast<Fn>(Slot(object, slot))(object);
}

BYTE* SessionSystem() {
	using GetterFn = BYTE*(__cdecl*)();
	return reinterpret_cast<GetterFn>(Rebase(g_b->sessionSystem))();
}

BYTE* Embedded(size_t offset, uintptr_t vftable) {
	BYTE* system = SessionSystem();
	return system && IsA(system + offset, vftable) ? system + offset : nullptr;
}

BYTE* GameXlive() { return Embedded(kGameXlive, g_b->gameXliveVftable); }
BYTE* PartnerXlive() { return Embedded(kPartnerXlive, g_b->partnerXliveVftable); }

BYTE* SessionOf(BYTE* game) {
	BYTE* session = ThisCall<BYTE*>(game, kGameSession);
	return IsA(session, g_b->sessionVftable) ? session : nullptr;
}

BYTE* Root() {
	uintptr_t manager = 0, root = 0;
	if (!Peek(reinterpret_cast<const void*>(Rebase(g_b->flowManager)), manager) || !manager) return nullptr;
	if (!Peek(reinterpret_cast<const BYTE*>(manager) + kManagerRoot, root)) return nullptr;
	return IsA(reinterpret_cast<void*>(root), g_b->rootVftable) ? reinterpret_cast<BYTE*>(root) : nullptr;
}

BYTE* DialogManager() {
	using GetterFn = BYTE*(__cdecl*)();
	return g_b->dialogManager ? reinterpret_cast<GetterFn>(Rebase(g_b->dialogManager))() : nullptr;
}

BYTE* SaveData() {
	using GetterFn = BYTE*(__cdecl*)();
	BYTE* manager = reinterpret_cast<GetterFn>(Rebase(g_b->saveDataManager))();
	return manager ? *reinterpret_cast<BYTE**>(manager + kSaveData) : nullptr;
}

// The settings' fighter code among the game's 55 (C 0x412EB0: same length, same bytes), -1 for an empty or unknown one.
int CharaIndex(const BYTE* text) {
	const size_t size = *reinterpret_cast<const size_t*>(text + kStringSize);
	const size_t capacity = *reinterpret_cast<const size_t*>(text + kStringCapacity);
	if (!size) return -1;
	const char* chars = capacity < 16 ? reinterpret_cast<const char*>(text) : *reinterpret_cast<const char* const*>(text);
	const auto* codes = reinterpret_cast<const char* const*>(Rebase(g_b->charaCodes));
	for (int i = 0; i < kCharaCodes; ++i)
		if (codes[i] && strlen(codes[i]) == size && !memcmp(codes[i], chars, size)) return i;
	return -1;
}

// The criteria handed to vf2 stay put: the menu's live in its event as long as its create runs (C 0xA827E0 copies them
// to MenuEvent+0xBC+0x18), and the session may read them after the call.
uint32_t g_criteria[kCriteriaDwords];

// SFXT_TRACE_CREATE: Game_XLive vf2 (C 0x7BC340: `mov eax, ecx; push 0; push [esp+8]; call 0x7BC1B0; retn 4`, a thiscall
// with one argument), whoever calls it.
using CreateFn = int(__fastcall*)(BYTE* game, void* edx, const uint32_t* criteria);
CreateFn g_create;
bool g_ourCreate;

int __fastcall CreateTraceHook(BYTE* game, void* edx, const uint32_t* criteria) {
	if (criteria) {
		uint32_t c[kCriteriaDwords];
		memcpy(c, criteria, sizeof c);
		Log("lobby: trace: Game_XLive vf2 create (%s, this %p): %s", g_ourCreate ? "hooks" : "the game's", game, DescribeCriteria(c).c_str());
	}
	const int result = g_create(game, edx, criteria);
	Log("lobby: trace: Game_XLive vf2 -> %d", result);
	return result;
}

bool Refuse(std::string& why, const char* text) {
	why = text;
	return false;
}

void Release(uintptr_t* shared) {
	const uintptr_t release = Rebase(g_b->sharedRelease); // usercall: eax the shared_ptr
	__asm {
		mov eax, shared
		call dword ptr [release]
	}
}

} // namespace

bool Ported(const OnlineBuild* b) {
	return b && b->sessionSystem && b->saveDataManager && b->dialogManager && b->flowManager && b->rootVftable && b->rootAbort &&
	       b->rootLaunch && b->sharedRelease && b->flowEmptyRow && b->gameXliveVftable && b->gameXliveCreate && b->partnerXliveVftable &&
	       b->sessionVftable && b->sessionReady && b->playerVftable && b->charaCodes;
}

void Attach(const OnlineBuild& online) {
	g_b = &online;
	const char* trace = getenv("SFXT_TRACE_CREATE");
	if (!trace || !*trace || !strcmp(trace, "0")) return;
	g_create = reinterpret_cast<CreateFn>(Rebase(online.gameXliveCreate));
	DetourAttach(reinterpret_cast<PVOID*>(&g_create), reinterpret_cast<PVOID>(CreateTraceHook));
	Log("lobby: trace: SFXT_TRACE_CREATE: every Game_XLive vf2 create's criteria are logged");
}

GameView Read(bool mainMenuReady) {
	GameView v;
	v.mainMenuReady = mainMenuReady;
	if (!g_b) return v;
	v.rootKnown = Root() != nullptr;
	BYTE* game = GameXlive();
	BYTE* session = game ? SessionOf(game) : nullptr;
	v.sessionSystem = game && session && PartnerXlive();
	if (game) v.busy = ThisCall<int>(game, kGameBusy) != 0;
	if (session) v.sessionState = *reinterpret_cast<const int*>(session + kSessionState);
	if (BYTE* dialogs = DialogManager()) v.dialogShown = *reinterpret_cast<const uint32_t*>(dialogs + kDialogStep) != 0;
	return v;
}

bool Create(std::string& why) {
	BYTE* game = g_b ? GameXlive() : nullptr;
	BYTE* partner = game ? PartnerXlive() : nullptr;
	if (!game || !partner) return Refuse(why, "Game_XLive or Partner_XLive is not the expected one (vftable)");
	if (Slot(game, kGameCreate) != Rebase(g_b->gameXliveCreate)) return Refuse(why, "Game_XLive vf2 is not C 0x7BC340");
	BYTE* save = SaveData();
	if (!save) return Refuse(why, "no save data for the create settings");
	const BYTE* settings = save + kEndlessCreate;
	uint8_t raw[kCreateSettingsSize];
	memcpy(raw, settings, sizeof raw);
	const int chara = CharaIndex(settings + kSettingsChara);
	const bool team = ThisCall<int>(partner, kPartnerTeam) != 0;
	const std::array<uint32_t, kCriteriaDwords> c = EndlessCriteria(CreateSettingsOf(raw, chara), team);
	std::copy(c.begin(), c.end(), g_criteria);
	Log("lobby: hooks: call Game_XLive vf2 create (C 0x%X, this %p, team %d): %s", static_cast<unsigned>(g_b->gameXliveCreate), game,
	    team ? 1 : 0, DescribeCriteria(g_criteria).c_str());
	g_ourCreate = true;
	const int result = reinterpret_cast<CreateFn>(Slot(game, kGameCreate))(game, nullptr, g_criteria);
	g_ourCreate = false;
	BYTE* session = SessionOf(game);
	Log("lobby: hooks: Game_XLive vf2 -> %d (busy %d, session state %d)", result, ThisCall<int>(game, kGameBusy) != 0 ? 1 : 0,
	    session ? *reinterpret_cast<const int*>(session + kSessionState) : -1);
	return true;
}

bool Launch(std::string& why) {
	BYTE* root = g_b ? Root() : nullptr;
	if (!root) return Refuse(why, "the game's root (ProdGameRoot) is not known");
	if (!FlowRowExists(kEndlessEntry.state, kEndlessEntry.kind, kEndlessEntry.message))
		return Refuse(why, "the flow table has no Invitation Transit EndlessBattle row (or no lookup was seen yet)");
	// As App_InviteAccepted: a box shown now is closed (its waiters go with the scene the launch tears down).
	if (BYTE* dialogs = DialogManager()) {
		auto* step = reinterpret_cast<uint32_t*>(dialogs + kDialogStep);
		if (*step) {
			const BYTE* window = *reinterpret_cast<BYTE* const*>(dialogs + kDialogWindow);
			Log("lobby: hooks: dialog step %u (window handle 0x%x) closed for the launch (step 3, as App_InviteAccepted does)", *step,
			    window ? *reinterpret_cast<const uint32_t*>(window + kWindowHandle) : 0u);
			*step = kDialogClose;
		}
	}
	using AbortFn = void(__thiscall*)(void* root);
	using LaunchFn = void*(__thiscall*)(void* root, uintptr_t* out, const InlineString* message, int a4);
	Log("lobby: hooks: call root abort (C 0x%X, root %p)", static_cast<unsigned>(g_b->rootAbort), root);
	reinterpret_cast<AbortFn>(Rebase(g_b->rootAbort))(root);
	const InlineString message(kLaunchMessage);
	uintptr_t out[2] = {}; // shared_ptr<Event>: the new child and its count
	Log("lobby: hooks: call root Launch %s (C 0x%X, root %p, 1)", message.chars, static_cast<unsigned>(g_b->rootLaunch), root);
	reinterpret_cast<LaunchFn>(Rebase(g_b->rootLaunch))(root, out, &message, 1);
	Log("lobby: hooks: root Launch -> child %p", reinterpret_cast<void*>(out[0]));
	Release(out);
	return true;
}

namespace {
Ready NotReady(std::string& why, const char* text) {
	why = text;
	return Ready::Failed;
}
} // namespace

Ready SessionReady(void* lobbyEvent, std::string& why) {
	auto* lobby = static_cast<BYTE*>(lobbyEvent);
	if (!g_b || !lobby) return NotReady(why, "not ported");
	if (*reinterpret_cast<const int*>(lobby + kLobbyStep) != kLobbyRunning || *reinterpret_cast<const uint32_t*>(lobby + kLobbyReceive) != 1)
		return Ready::NotRunning;
	BYTE* game = GameXlive();
	BYTE* session = game ? SessionOf(game) : nullptr;
	if (!session) return NotReady(why, "the session is not the expected one (vftable)");
	if (Slot(session, kSessionReady) != Rebase(g_b->sessionReady)) return NotReady(why, "Session_XLive vf26 is not C 0x7BFC60");
	BYTE* player = ThisCall<BYTE*>(session, kSessionPlayer);
	if (!player) return Ready::NotRunning; // vf26 itself would send nothing without it
	if (!IsA(player, g_b->playerVftable)) return NotReady(why, "the local player is not a Player_XLive (vftable)");
	if (ThisCall<int>(player, kPlayerReady) & 1) return Ready::Already;
	ThisCall<void*>(session, kSessionReady);
	return Ready::Sent;
}

} // namespace sfxt::lobby::calls
