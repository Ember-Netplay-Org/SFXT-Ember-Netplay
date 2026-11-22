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

#include "MenuPad.hxx"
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

// 2V2: OnlineBattle::LobbyEvent's IListener (+0x84; vf10 Form Team), its team request's dialog handle (+0xB0, which
// Form Team's NOB_0207, the request's NOB_0209 and a refusal's NOB_0208 each take) and the player it is with (+0xB8,
// -1 none: the target on the asking machine (0xAA8F30 `this[13] = a2`), the asker on the asked one (0xAACA40)), and its
// matchup u32[4] (+0x8E0: ctor 0xAE1380 at +0x8E0, the ch05 msg 12 copy; 0xAA8380 and Form Team read it). The lobby
// model's queue (+0x7F0, a vector of 24-byte records: 0xBAD270, 0xAA8500, 0xADDAC0).
constexpr size_t kLobbyListener = 0x84, kLobbyRequestBox = 0xB0, kLobbyRequestWith = 0xB8, kLobbyMatchup = 0x8E0;
constexpr size_t kModelQueue = 0x7F0, kQueueRecordBytes = 24;
constexpr int kListenerFormTeam = 10;
constexpr size_t kPlayerId = 0x04; // Player_XLive vf0 (0x5873C0) returns this + 4: the id the matchup holds
constexpr size_t kWindowState = 0x48;
constexpr uint32_t kStepShown = 2, kWindowIdle = 3;
constexpr int kBoxConfirm = 2; // 0x9DFBC0: the pad's 0x40 is button 2
// 2V2-FIX (fix2v2-fix11.i64, D/A): MessageBoxWindow +0x54 the answer a button set (-1 none yet; the button handler
// 0x9DF930 sets 0 for the Yes element (id 7), 1 for any other; ctor 0x9DDA20 and setup 0x9DFD90 -1), copied to +0x50
// when the close is done (vf10 0x9DF800, state 5), which the request's waiter 0xAA9EC0 reads (0 Yes: msg 9 with this
// player; else a refusal). +0x58 the box's type (bit 1: the Yes/No pair ID_DLG_ANS_0000/0001, setup 0x9DDB00), +0x60
// its default button (0x9E03A0's third argument; 0x9DDB00 focuses ANS_0000 for 0, ANS_0001 for 1; NOB_0209 has 1).
constexpr size_t kWindowAnswer = 0x54, kWindowType = 0x58, kWindowDefault = 0x60;
// The pad a box reads (+0x5C, 0x9E03A0's fourth argument): its poll 0x9DFBC0 reads that pad's entry (0xB8EB90), or for
// -1 every input device's own state (0xB8EE80 -> 0x7A5AA0, the devices' vf9), not a pad entry (NRC_0105, Battle Log's
// "save to My Collection?", has -1).
constexpr size_t kWindowPad = 0x5C;
constexpr int kAnyPad = -1;
constexpr uint32_t kBoxYesNo = 0x1, kNoAnswer = 0xFFFFFFFFu, kAnswerYes = 0;
constexpr size_t kMaxQueue = 32;

// A copy that cannot fault (a layout not as expected is a false, not a crash).
bool PeekBytes(const void* at, void* out, size_t n) {
	__try {
		memcpy(out, at, n);
		return true;
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// The queue vector at `vector` ({begin, end}, 24-byte records).
bool ReadQueue(const BYTE* vector, std::vector<QueueRecord>& out) {
	uintptr_t begin = 0, end = 0;
	if (!Peek(vector, begin) || !Peek(vector + 4, end)) return false;
	if (end < begin || (end - begin) % kQueueRecordBytes || (end - begin) / kQueueRecordBytes > kMaxQueue) return false;
	const size_t n = (end - begin) / kQueueRecordBytes;
	uint32_t raw[kMaxQueue * kQueueRecordBytes / 4];
	if (n && !PeekBytes(reinterpret_cast<const void*>(begin), raw, n * kQueueRecordBytes)) return false;
	out.clear();
	for (size_t i = 0; i < n; ++i) {
		const uint32_t* r = raw + i * kQueueRecordBytes / 4;
		out.push_back({r[0], r[1], r[2], r[3], r[4], r[5]});
	}
	return true;
}

// The lobby model, from the event's weak pointer as the game takes it (0x42A400, thiscall event, the out pushed): a
// shared_ptr the caller releases.
BYTE* LobbyModel(BYTE* lobby, uintptr_t (&shared)[2]) {
	using ModelFn = uintptr_t*(__fastcall*)(BYTE* event, void* edx, uintptr_t* out);
	shared[0] = shared[1] = 0;
	reinterpret_cast<ModelFn>(Rebase(g_b->lobbyModel))(lobby, nullptr, shared);
	return reinterpret_cast<BYTE*>(shared[0]);
}

// The host's queue fill (C 0xBAD270): ecx the queue, the matchup pushed, cdecl. The game's own fill runs, then
// QueueFillAfter may put the room's matchup in its place.
uintptr_t g_queueFill;
QueueFillOverride g_override;

int __stdcall QueueFillAfter(const BYTE* queue, uint32_t* matchup, int result) {
	if (!g_override || !queue || !matchup) return result;
	std::vector<QueueRecord> records;
	Matchup m{};
	if (!ReadQueue(queue, records) || !PeekBytes(matchup, m.data(), sizeof m)) return result;
	if (!g_override(records, m)) return result;
	const bool changed = memcmp(matchup, m.data(), sizeof m) != 0;
	memcpy(matchup, m.data(), sizeof m);
	return result || changed ? 1 : 0;
}

__declspec(naked) void QueueFillHook() {
	__asm {
		mov eax, [esp + 4]           ; the matchup
		push ecx                     ; the queue, kept
		push eax
		call dword ptr [g_queueFill] ; the game's fill: ecx the queue, as its callers set it
		add esp, 4
		pop ecx
		push eax                     ; its result
		push dword ptr [esp + 8]     ; the matchup again
		push ecx                     ; the queue
		call QueueFillAfter          ; stdcall: its three arguments go with it
		ret                          ; cdecl: the caller takes its own argument off
	}
}

} // namespace

bool Ported(const OnlineBuild* b) {
	return b && b->sessionSystem && b->saveDataManager && b->dialogManager && b->flowManager && b->rootVftable && b->rootAbort &&
	       b->rootLaunch && b->sharedRelease && b->flowEmptyRow && b->gameXliveVftable && b->gameXliveCreate && b->partnerXliveVftable &&
	       b->sessionVftable && b->sessionReady && b->playerVftable && b->charaCodes;
}

bool PairingPorted(const OnlineBuild* b) {
	return Ported(b) && b->lobbyModel && b->queueFill && b->requeue && b->formTeam && b->messageBoxPress && b->messageBoxVftable &&
	       b->messageBoxDecide && b->lobbyListenerVftable;
}

void SetQueueFillOverride(QueueFillOverride override) { g_override = override; }

void Attach(const OnlineBuild& online) {
	g_b = &online;
	if (PairingPorted(&online) && g_override) {
		g_queueFill = Rebase(online.queueFill);
		DetourAttach(reinterpret_cast<PVOID*>(&g_queueFill), reinterpret_cast<PVOID>(QueueFillHook));
		Log("lobby: pairing: the lobby's queue fill (C 0x%X) takes the room's matchup on the room's host", static_cast<unsigned>(online.queueFill));
	}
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
	std::array<uint32_t, kCriteriaDwords> c = EndlessCriteria(CreateSettingsOf(raw, chara), team);
	if (const std::string rules = ApplyTestRules(c, getenv("SFXT_TEST_ROUNDS"), getenv("SFXT_TEST_TIMER")); !rules.empty())
		Log("%s", rules.c_str());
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

bool ReadPairing(void* lobbyEvent, PairingView& view, std::string& why) {
	auto* lobby = static_cast<BYTE*>(lobbyEvent);
	view = {};
	if (!g_b || !PairingPorted(g_b) || !lobby) return Refuse(why, "not ported");
	if (!IsA(lobby + kLobbyListener, g_b->lobbyListenerVftable)) return Refuse(why, "the lobby's listener is not the expected one (vftable)");
	view.running = *reinterpret_cast<const int*>(lobby + kLobbyStep) == kLobbyRunning && *reinterpret_cast<const uint32_t*>(lobby + kLobbyReceive) == 1;
	memcpy(view.matchup.data(), lobby + kLobbyMatchup, sizeof view.matchup);
	view.requestBox = *reinterpret_cast<const uint32_t*>(lobby + kLobbyRequestBox);
	view.requestWith = *reinterpret_cast<const uint32_t*>(lobby + kLobbyRequestWith);
	if (BYTE* game = GameXlive())
		if (BYTE* session = SessionOf(game))
			if (BYTE* player = ThisCall<BYTE*>(session, kSessionPlayer); player && IsA(player, g_b->playerVftable))
				view.self = *reinterpret_cast<const uint32_t*>(player + kPlayerId);
	if (BYTE* dialogs = DialogManager()) {
		const BYTE* window = *reinterpret_cast<BYTE* const*>(dialogs + kDialogWindow);
		if (window && *reinterpret_cast<const uint32_t*>(dialogs + kDialogStep) == kStepShown) {
			view.boxTakesInput = *reinterpret_cast<const uint32_t*>(window + kWindowState) == kWindowIdle;
			view.boxHandle = *reinterpret_cast<const uint32_t*>(window + kWindowHandle);
			if (IsA(window, g_b->messageBoxVftable)) view.boxDefault = *reinterpret_cast<const int*>(window + kWindowDefault);
		}
	}
	uintptr_t shared[2];
	BYTE* model = LobbyModel(lobby, shared);
	const bool queued = model && ReadQueue(model + kModelQueue, view.queue);
	if (shared[0] || shared[1]) Release(shared);
	if (!queued) return Refuse(why, model ? "the lobby model's queue is not as expected" : "no lobby model");
	return true;
}

bool FormTeam(void* lobbyEvent, uint32_t partner, std::string& why) {
	auto* lobby = static_cast<BYTE*>(lobbyEvent);
	if (!g_b || !PairingPorted(g_b) || !lobby) return Refuse(why, "not ported");
	void* listener = lobby + kLobbyListener;
	if (!IsA(listener, g_b->lobbyListenerVftable)) return Refuse(why, "the lobby's listener is not the expected one (vftable)");
	if (Slot(listener, kListenerFormTeam) != Rebase(g_b->formTeam)) return Refuse(why, "the lobby listener's vf10 is not C 0xAA8F30");
	using FormTeamFn = int(__thiscall*)(void* listener, uint32_t partner);
	const int result = reinterpret_cast<FormTeamFn>(Slot(listener, kListenerFormTeam))(listener, partner);
	Log("lobby: pairing: Form Team (LobbyEvent IListener vf10, C 0x%X, partner %08x) -> %d (request with %08x)",
	    static_cast<unsigned>(g_b->formTeam), partner, result, *reinterpret_cast<const uint32_t*>(lobby + kLobbyRequestWith));
	if (!result) return Refuse(why, "Form Team sent nothing (its checks refused)");
	return true;
}

bool ConfirmBox(uint32_t handle, std::string& why) {
	if (!g_b || !PairingPorted(g_b)) return Refuse(why, "not ported");
	BYTE* dialogs = DialogManager();
	if (!dialogs || *reinterpret_cast<const uint32_t*>(dialogs + kDialogStep) != kStepShown) return Refuse(why, "no box shown");
	BYTE* window = *reinterpret_cast<BYTE**>(dialogs + kDialogWindow);
	if (!IsA(window, g_b->messageBoxVftable)) return Refuse(why, "the shown box is not a MessageBoxWindow (vftable)");
	if (*reinterpret_cast<const uint32_t*>(window + kWindowHandle) != handle) return Refuse(why, "another box is shown");
	if (*reinterpret_cast<const uint32_t*>(window + kWindowState) != kWindowIdle) return Refuse(why, "the box does not read the pads yet");
	using PressFn = void(__stdcall*)(void* window, int button);
	reinterpret_cast<PressFn>(Rebase(g_b->messageBoxPress))(window, kBoxConfirm);
	return true;
}

bool AnswerYes(uint32_t handle, std::string& why) {
	if (!g_b || !PairingPorted(g_b)) return Refuse(why, "not ported");
	BYTE* dialogs = DialogManager();
	if (!dialogs || *reinterpret_cast<const uint32_t*>(dialogs + kDialogStep) != kStepShown) return Refuse(why, "no box shown");
	BYTE* window = *reinterpret_cast<BYTE**>(dialogs + kDialogWindow);
	if (!IsA(window, g_b->messageBoxVftable)) return Refuse(why, "the shown box is not a MessageBoxWindow (vftable)");
	if (*reinterpret_cast<const uint32_t*>(window + kWindowHandle) != handle) return Refuse(why, "another box is shown");
	if (*reinterpret_cast<const uint32_t*>(window + kWindowState) != kWindowIdle) return Refuse(why, "the box does not read the pads yet");
	const uint32_t type = *reinterpret_cast<const uint32_t*>(window + kWindowType);
	if (!(type & kBoxYesNo)) return Refuse(why, "the shown box is not a Yes/No box (type bit 1)");
	auto* answer = reinterpret_cast<uint32_t*>(window + kWindowAnswer);
	if (*answer != kNoAnswer) return Refuse(why, "the box has its answer already");
	// As the box's button handler (0x9DF930) does for its Yes element: the answer, then its close (0x9DF830), which the
	// request's waiter (0xAA9EC0) takes as Yes once the box is gone. Not the pad's Confirm: NOB_0209's default is No.
	*answer = kAnswerYes;
	using DecideFn = void(__stdcall*)(void* window);
	reinterpret_cast<DecideFn>(Rebase(g_b->messageBoxDecide))(window);
	Log("lobby: pairing: Yes on the box (handle 0x%x, type 0x%x, default button %d): answer +0x54 = 0, close C 0x%X (state %u)", handle, type,
	    *reinterpret_cast<const int*>(window + kWindowDefault), static_cast<unsigned>(g_b->messageBoxDecide),
	    *reinterpret_cast<const uint32_t*>(window + kWindowState));
	return true;
}

bool PressAnyPadBox(uint32_t mask, std::string& why) {
	if (!g_b || !g_b->messageBoxPress || !g_b->messageBoxVftable) return Refuse(why, "not ported");
	BYTE* dialogs = DialogManager();
	if (!dialogs || *reinterpret_cast<const uint32_t*>(dialogs + kDialogStep) != kStepShown) return Refuse(why, "no box shown");
	BYTE* window = *reinterpret_cast<BYTE**>(dialogs + kDialogWindow);
	if (!IsA(window, g_b->messageBoxVftable)) return Refuse(why, "the shown box is not a MessageBoxWindow (vftable)");
	if (*reinterpret_cast<const int*>(window + kWindowPad) != kAnyPad) return Refuse(why, "the box reads a pad entry");
	if (*reinterpret_cast<const uint32_t*>(window + kWindowState) != kWindowIdle) return Refuse(why, "the box does not read the pads yet");
	using PressFn = void(__stdcall*)(void* window, int button);
	bool pressed = false;
	for (uint32_t bit = 1; bit; bit <<= 1)
		if (const int button = menupad::BoxButton(bit); (mask & bit) && button >= 0) {
			reinterpret_cast<PressFn>(Rebase(g_b->messageBoxPress))(window, button);
			pressed = true;
		}
	return pressed || Refuse(why, "no box button in the press");
}

bool Requeue(void* lobbyEvent, uint32_t player, std::string& why) {
	auto* lobby = static_cast<BYTE*>(lobbyEvent);
	if (!g_b || !PairingPorted(g_b) || !lobby) return Refuse(why, "not ported");
	if (!IsA(lobby + kLobbyListener, g_b->lobbyListenerVftable)) return Refuse(why, "the lobby's listener is not the expected one (vftable)");
	uintptr_t shared[2];
	BYTE* model = LobbyModel(lobby, shared);
	if (model) {
		uint32_t id = player;
		uint32_t* idAt = &id;
		const uintptr_t requeue = Rebase(g_b->requeue); // usercall: edi the model, &id pushed; retn 4
		__asm {
			push edi
			mov edi, model
			push idAt
			call dword ptr [requeue]
			pop edi
		}
		Log("lobby: pairing: requeue (C 0x%X, model %p) player %08x", static_cast<unsigned>(g_b->requeue), model, player);
	}
	if (shared[0] || shared[1]) Release(shared);
	if (!model) return Refuse(why, "no lobby model");
	return true;
}

} // namespace sfxt::lobby::calls
