#pragma once

#include <windows.h>

#include <cstdint>
#include <array>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// Addresses are VAs at the preferred base 0x400000; Rebase() moves them to the
// loaded image.
namespace sfxt {

inline uintptr_t Rebase(uintptr_t va) {
	return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + va - 0x400000;
}

struct MementoEntry {
	uintptr_t vftable; // primary vftable of a class deriving IMementoable<GameMementoKey>
	size_t offset;     // of that subobject
};

// Addresses that differ between builds of SFTK.exe 2013-04-05. The builds share code
// and struct layouts and were linked separately, so only addresses move (ported with
// sfxt-re tools/port_addresses.py, each checked instruction by instruction).
struct Build {
	const char* name;
	DWORD linkTime; // PE header TimeDateStamp
	// Battle::Detail::System::Update: one battle step, called by the mode's BattleEvent.
	uintptr_t systemUpdate;
	// Battle input: reads every slot's pad buttons for one frame into this+0x2c
	// (4 slots x 32-bit button mask), from the global pad manager.
	uintptr_t readPads;
	// Sound::Detail::Actor (thiscall), which every battle voice and sound effect goes
	// through: Play(category, a, b, cue, e) -> handle (category | player << 8 | serial << 16,
	// 0 on failure), Stop(handle), IsPlaying(handle), Cue(handle) (the cue, or -1 once stopped),
	// and its destructor.
	uintptr_t soundPlay, soundStop, soundPlaying, soundCue, soundActorDtor;
	// VersusMode::ModeEvent's CharaSelectEvent::Finished handler: copies the four
	// select slots into the Battle::Request (characters, costume, colour, gems).
	uintptr_t versusCharaFinished;
	// CharaSelectEvent vf37: the decided pick of select slot i (Info*, see Match.cxx).
	uintptr_t charaSlotInfo;
	// CharaSelectSetting::GetLastChara (thiscall slot, std::string* out): the saved
	// character each select cursor starts on.
	uintptr_t getLastChara;
	// VersusMode::ModeEvent's StageSelectEvent::Finished handler (thiscall message):
	// writes the stage select's info (std::string code +0, floor +28) to the Request.
	uintptr_t versusStageFinished;
	// Stage record lookup (stdcall entry*, info*): the handler's first read of the info.
	uintptr_t stageLookup;
	// VersusMode::ModeEvent's VersusEvent::Started handler (thiscall message): builds
	// the battle from the Request at ModeEvent+0xD0.
	uintptr_t versusStarted;
	// Pad manager update (stdcall manager): per frame, refreshes the 4 menu pad
	// entries (56 B: +0 device, +4 held, +8 pressed this frame, +12 released, ...).
	uintptr_t padUpdate;
	// Asset integrity check (usercall: eax path, edi extension, esi character; 0 =
	// failed): reads the file in one call and fails when the read comes back short.
	uintptr_t integrityCheck;
	// Fighter ActionComponent getter (stdcall getter(shared_ptr* out, actor)).
	uintptr_t actionComponent;
	// Battle Flow scene machine: exit the current scene (esi = machine), enter the
	// requested one (thiscall).
	uintptr_t sceneExit, sceneEnter;
	// HUD cockpit: swap a team's life bars to a new point character (fastcall: index,
	// cockpit data +0x44, side), then refresh that side (thiscall on cockpit data +0x100, side).
	uintptr_t hudChange, hudRefresh;
	// The cockpit's own rewind of its newest n swap / other events (stdcall: cockpit data
	// +0x44, n; thiscall on cockpit data +0x100, n).
	uintptr_t hudCancelSwaps, hudCancelEvents;
	// Main menu: SceneMgr constructor (stdcall this, a2) and deleting destructor (thiscall),
	// the top window's item jump table (11 cases, case 2 = the online item), the selection
	// handler's exit, and its busy flag offset.
	uintptr_t sceneMgrCtor, sceneMgrDtor, topMenuCases, topMenuExit, topMenuBusy;
	// VersusMode::BattleEvent (thiscall, a2): runs the result screen menu after a match.
	uintptr_t versusBattleEvent;
	// Mode flow row lookup (fastcall msg, map; stdcall state, kind; all std::string*): the
	// boot flow.emz row a Launch/Transit message takes (Match.cxx skips the select screens).
	uintptr_t flowRow;
	// Filling a Battle::Request without menus, as the title demo does: create the Versus
	// Request (stdcall ModeEvent), chara info ctor (thiscall) and code setter (stdcall info,
	// std::string by value), Request set chara (eax slot; info, request), begin / commit a
	// data group (eax / ecx group; request), and the stage BGM lookup (stdcall out, std::string).
	uintptr_t versusRequestCreate, charaInit, charaCode, requestSetChara, requestBegin, requestCommit, stageBgm;
	// VersusMode::ModeEvent's VersusEvent::Created handler (thiscall message): hands the VS
	// screen the select's preloaded character list (ModeEvent+0xD8). The replay channel
	// builds that list without a select: game malloc (cdecl), list ctor (stdcall), shared_ptr
	// reset (eax raw; shared_ptr*), add a slot (ecx custom data; list, slot, code*, costume,
	// colour), and the list's slot set: new node (esi set, edi value), insert (esi out; set, node).
	uintptr_t versusCreated, gameMalloc, charaListInit, sharedReset, charaListAdd, slotNode, slotInsert;
	// MatchStart fighter seeding (stdcall director, see Sidecar.cxx).
	uintptr_t matchSeed;
	// The native online StartLoad message (Battle::Setting at +0xC): ctor (stdcall msg),
	// serialize / deserialize (thiscall msg; stream), and Battle::Setting assign (stdcall to,
	// from) and dtor (stdcall setting).
	uintptr_t startLoadCtor, startLoadWrite, startLoadRead, settingAssign, settingDtor;
	// The CRT's encoded _purecall handler (R6025): set to log the caller before the game quits.
	uintptr_t purecallHandler;
	// Advertise::Title's two waiting states (thiscall title, slot): each counts down to the
	// attract demo (180 + 420 frames) unless Start or confirm is pressed.
	uintptr_t titleWait, titleDemoWait;
	// Primary vftables: Battle::Time::Director (memento key at +0x58),
	// Battle::Chara::Detail::Actor (one per fighter, two per team), Eva::EmRandom.
	uintptr_t timeDirectorVftable, charaActorVftable, emRandomVftable;
	// The battle-global EmRandom seeds (see System.cxx): [0] the EmRandom singleton's, [1] EmEffect's (not swapped).
	uintptr_t globalRngSeeds[2];
	const MementoEntry* mementos;
	size_t mementoCount;
	// The frame's end (thiscall, a float): Present, then MT Framework's limiter on this - 0x5D8,
	// which spins until its period (+0x5F8, float seconds) after its last exit (+0x5F0, QPC).
	uintptr_t frameEnd;
	// SaveDataControllerImplWin32's save request (thiscall impl, flag): the device select and write.
	uintptr_t saveRequest;
	// Battle::ItemActor's constructor (stdcall, the malloc'd object), under Cody's knife, Vega's claw and mask.
	uintptr_t itemActorCtor;
};

// <data dir>\\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\\sfxt: instance::DataDir), one line per call (Log.cxx). The
// line is queued; the log's own thread writes it (HITCH), so a call never waits on the disk.
void Log(const char* fmt, ...);
// Writes what is queued now on the calling thread: before a crash or an exit, whose lines must be on disk. jobs: the
// PostLogJob jobs queued among them run here too (GGPO's assertion: its report before the exit). wait false gives up
// when the log's thread is writing just then (a process going down: that thread may be gone).
void FlushLog(bool jobs = false, bool wait = true);
// Runs job on the log's thread once every line logged before it is written: file work that must not hold the game
// thread (a report reads the log, a state dump writes a file).
void PostLogJob(std::function<void()> job);
// Opens the log (Log.cxx): the last run's moves to sfxt.prev.log. DllMain calls it once, before any other thread of
// the sidecar runs; without a data dir the lines go nowhere.
void OpenLog();

// Match setup hooks (Match.cxx); call inside the sidecar's Detours transaction. The fast boot ones too (SFXT_FAST_BOOT,
// docs/design/online/FAST_BOOT.md).
void AttachMatchHooks();
// BETA4: the game's select shows "Waiting for player(s)" (ID_DLG_NOB_0405, CharaSelectEvent C 0xAB1BC0) now: the dialog
// manager's shown box is the newest one with that id (Match.cxx, read on the pad update's thread).
bool SelectWaitShown();
// The title waits for Start this frame (its titleWait or vf38 state runs): fast boot arms its press. True while that
// press is still to come and the attract countdown is frozen; the title then runs although an early room pauses it.
bool FastBootAtTitle();
// Netplay over the Iroh bridge (Sidecar.cxx). Host prints a ticket, Join takes one.
void NetHost();
void NetJoin(const char* ticket);
// Ends the session and the bridge (the room is left).
void NetLeave();
// A join that failed: NetLeave, keeping the status that says why (the Join screen shows it).
void NetEndFailedJoin();
// The room is the native one (BUILD_PLAN I5, D15): Ember's xlive.dll is loaded, SFXT_NATIVE_ONLINE allows it and the
// bridge is on (the F9 menu's Portable). NetHost and NetJoin then start the native bridge and the overlay draws the
// native room (RoomOverlay DrawNative); otherwise the forced room.
bool NativeRoom();
// The host's short room code once the code service has it, else its ticket.
const char* NetTicket();
// Host: why NetTicket is the long ticket and not a code (the code service refused or did not answer); "" otherwise.
const char* NetCodeNote();
// Host: "<version> <name>" lists the room publicly while it has an open seat; empty unlists it.
void NetPublic(const std::string& about);
// The public room list: List starts a fetch, RoomList copies the last one's
// "<code> <players>/<capacity> <age> <version> <name>" lines (false while one runs).
void NetListRooms();
bool NetRoomList(std::vector<std::string>& rooms);
const char* NetStatus();
bool NetConnected();
// The peer's final checksum of a battle frame ("sum" room line): compared with this side's.
void NetPeerChecksum(int battle, int frame, unsigned sum);
// Room lines over the bridge's reliable streams. A host's line goes to every guest, or with
// "@<id> " to that one; a guest's to the host. Received lines carry who sent them: a guest's id
// (1..3) on the host, 0 (the host) on a guest. "!joined"/"!left" are the bridge's: a guest came
// or went, or (from 0) the bridge itself ended.
void PeerSend(const std::string& line);
bool PeerReceive(int& from, std::string& line);
// Host: GGPO goes between members a and b of the room (0 is the host), or no one (-1).
void NetPair(int a, int b);
// This player's side in the room's next match (P1 or P2): a fresh session for it if it changed.
void NetSetSide(bool p1);
// The room's match number, which tags the desync check's sums (both players of a match share it).
void NetSetBattle(int match);
// At a room match's result screen: the side that won it (0 P1, 1 P2), -1 when unknown.
int NetMatchWinner();
// The room match whose battle runs now (its session's), -1 when none.
int NetBattleMatch();

// The next Versus match: picks "RYU/1/1,KEN,KAZ,JIN" (slots 0..3), stage "ELV/0",
// and whether every player is human (netplay). Null picks clears it.
void ForceMatch(const char* picks, const char* stage, bool allHuman);
// The forced pick's code of a slot (0..3), "" when none is forced (the lab's names for its fighters).
const char* ForcedPickCode(int slot);
// Info only, at an online battle's start: one `battle: fighter N ...` line per fighter of the battle's Setting (gem
// ids, custom colour words; the gem unit where this machine's select chose it). Community only.
void LogBattleLoadouts(void* system);
// While an overlay (the room) has the controls, the game's menus read no buttons.
void HoldMenuPads(bool hold);
// The game's four menu pads' held buttons this frame, read before HoldMenuPads blanks them
// (up 1, down 2, left 4, right 8, confirm 0x40, back 0x80): the room's menus read these.
unsigned MenuPadHeld();
// A room match is on its result screen, whose menu must not take this player's input (a
// Rematch there restarts the battle on one side only): the menu pads stay held for it.
bool MatchResultPending();
// Enter Versus from the main menu, or take Change Character on the result screen (room start).
void EnterVersus();
// HOOKS (LobbyCalls.cxx): the mode flow has a row for (state, kind, message), looked up as the game does in the flow
// table its last lookup used (Match.cxx FlowRowHook); false for a miss (null or the table's empty row) or before any
// lookup. The game thread.
bool FlowRowExists(const char* state, const char* kind, const char* message);
// The sidecar's room overlay opens (the main menu's online item, the result screen).
void OpenRoomOverlay();
void CloseRoomOverlay();
// The room overlay is open (it has the controls).
bool RoomOverlayOpen();
// A room match reached its result screen: the room takes over again (Room.cxx).
void RoomMatchOver();
// The opponent of room match match is gone (its session disconnected, or the peer never loaded it):
// that match ends, if it is this player's current one. True when the room goes on (its other members
// are still there), false when it closed and the caller ends the session (NetLeave).
bool RoomPeerLost(const char* why, int match);
// A line for this match's opponent (the host passes a guest's on to the other guest).
void RoomSendOpponent(const std::string& line);
// This battle is a netplay match in progress (Sidecar.cxx): Start does not pause it.
bool NetplayBattle();
// Battle input ran (a fight is on): stop driving the select screens.
void MatchBattleStarted();
// True once per Versus battle the room forced (VersusEvent::Started ran with forced
// picks): only that battle is a netplay match, never the title screen's demo.
bool TakeForcedBattle();

// A battle's time state (Battle::Time::Director +0x4C -> vf13), which holds the round history and each team's result
// counters. The sidecar keeps the one reference vf13 hands out, so the state outlives its System (Sidecar.cxx).
BYTE* TimeStateOf(void* timeDirector);
// Each team's counters in a time state: matches played (+0x44 of its counters) and rounds won (+0x50). False when
// the state has fewer than two teams.
struct TeamResults {
	int matchesPlayed[2];
	int roundsWon[2];
};
bool ReadTeamResults(const BYTE* timeState, TeamResults& out);

// The running SFTK.exe's build, or null for one not listed or still SteamStub-packed
// (its code is encrypted until it runs); then the sidecar hooks nothing.
const Build* DetectBuild();
extern const Build* g_build;

constexpr size_t kPadSlots = 4, kPadButtons = 0x2c;
constexpr size_t kTimeDirectorKey = 0x58;

// The System's actor and director managers each keep a std::map of their objects.
constexpr size_t kSystemActors = 0x14, kSystemDirectors = 0x1C;

// Frame id handed to the engine's per-object memento rings ({lo, hi}).
struct MementoId {
	DWORD lo, hi;
};

// Battle actors and directors: vf6 records the object into its own memento ring
// under an id, vf7 restores the newest memento with that id.
enum MementoSlot { RecordSlot = 6, RestoreSlot = 7 };

class System {
public:
	explicit System(void* system) : system_(static_cast<BYTE*>(system)) {}

	void RecordAll(DWORD id);
	void RestoreAll(DWORD id);
	// True when Time::Director's ring still holds id. Round transitions
	// re-initialize every ring; restoring a missing id hides the fighters.
	bool HasId(DWORD id) const;
	// Number of live ids in Time::Director's ring. Drops sharply when a round
	// transition wipes every ring, which is how the intro phase is detected.
	DWORD RingValidCount() const;

	struct ObjectState {
		void* object;
		std::vector<BYTE> bytes;
	};
	// State of every mementoable object, taken by recording it into a scratch
	// memento (so it covers exactly what a restore brings back). Words that
	// differ between two mementos recorded side by side are zeroed: they are
	// pointers to buffers each memento allocates.
	// ponytail: those buffers are not compared; follow them if a desync hides there.
	std::vector<ObjectState> SaveStates() const;

	// Save / restore every Eva::EmRandom seed embedded in the mementoable objects,
	// keyed by frame id. The game's mementos miss some of these (Vfx, the tag
	// coordinator), so without this their state diverges on rollback. Found by
	// scanning each object for the EmRandom vftable; offsets per type are cached.
	void SnapshotRng(DWORD id);
	void RestoreRng(DWORD id) const;
	// The process-wide battle RNG seed (globalRngSeeds[0]): netplay swaps its own sim
	// stream in around each sim update so per-render draws (HUD) never touch it.
	DWORD PeekGlobalRng() const;
	void PokeGlobalRng(DWORD seed) const;

	// FNV-1a over every mementoable object's gameplay state, for GGPO's checksum.
	// Skips the render state that the game's own netplay does not sync either:
	// the fighters' bone matrices, AI actors and the Training director.
	uint32_t GameplayChecksum() const;
	// SaveStates with everything the checksum skips cleared (zeroed bytes, empty objects).
	std::vector<ObjectState> GameplayStates() const;
	// GameplayChecksum of states GameplayStates took.
	static uint32_t Checksum(const std::vector<ObjectState>& states);

	template <class F> void ForEachObject(F&& f) const {
		Walk(*reinterpret_cast<BYTE**>(system_ + kSystemActors), f);
		Walk(*reinterpret_cast<BYTE**>(system_ + kSystemDirectors), f);
	}

private:
	// MSVC std::map: head node at manager+36; nodes {left, parent, right, key,
	// value*, ..., color @24, isnil @25}.
	template <class F> static void Walk(BYTE* manager, F& f) {
		if (!manager) return;
		BYTE* head = *reinterpret_cast<BYTE**>(manager + 36);
		auto next = [](BYTE* node) {
			auto at = [](BYTE* n, size_t o) { return *reinterpret_cast<BYTE**>(n + o); };
			auto nil = [](BYTE* n) { return n[25] != 0; };
			if (!nil(at(node, 8))) {
				node = at(node, 8);
				while (!nil(at(node, 0))) node = at(node, 0);
				return node;
			}
			BYTE* parent = at(node, 4);
			while (!nil(parent) && node == at(parent, 8)) {
				node = parent;
				parent = at(parent, 4);
			}
			return parent;
		};
		for (BYTE* node = *reinterpret_cast<BYTE**>(head); node != head; node = next(node)) {
			if (void* object = *reinterpret_cast<void**>(node + 16)) f(object);
		}
	}

	void CallAll(MementoSlot slot, DWORD id);

	BYTE* system_;
};

// RTTI class name of a polymorphic object (".?AV...").
const char* ClassName(const void* object);
// A vftable Ember made (a copy of a mementoable class's, GUESTS) with the offset of its IMementoable subobject, so the
// memento walkers treat its objects as the class it copies. DllMain only: the table is read once, at the first walk.
void AddMementoable(uintptr_t vftable, size_t offset);

// A fighter's (Chara::Detail::Actor) memento ends in its components' mementos, one after the other; the memento's
// dwords 1790..1795 (bytes 0x1BF8..0x1C0F) hold where each one starts. The construct (Steam vf1_o84 0x8D4060,
// Community 0x8CEE70 = [vftable 0xE30234 + 4], Hex-Rays) writes them in this order, by the component type keys of
// the getters (Steam 0x47E910 .. 0x47E850, keys named by the components' vf2): Action::Component,
// Command::Component, UniqueControlComponent, Chara::StatusComponent, GemControlComponent, ColorFadeComponent.
// The range is in GameplayStates' bytes (memento offset - 4), from a memento constructed for the call; false for
// another class or a component the fighter lacks. Seen in the lab (RYU, KEN, KAZ, JIN): Command::Component at
// +0x21bc..+0x25ac.
constexpr size_t kFighterComponentTable = 0x1BF8;
constexpr int kFighterComponents = 6, kFighterCommandComponent = 1;
bool FighterComponentRange(const void* fighter, int k, size_t& begin, size_t& end);

// SFXT_STATE_DUMP: states to <data dir>\<name>, one "class hexbytes" line per object, so two machines' dumps diff
// object by object. The text is made on the calling thread (the objects' class names), the file written on the log's.
void WriteStateDump(const wchar_t* name, const std::vector<System::ObjectState>& states);

} // namespace sfxt
