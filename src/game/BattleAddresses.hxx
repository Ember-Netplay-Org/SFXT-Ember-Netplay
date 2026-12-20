#pragma once

// The typed address table of the SFxT battle, one per exe build (docs/design/EMBER_ROLLBACK_CORE.md section 4.11). The
// values are in BattleAddresses.inc, the one file tools/check_addresses.py checks against the exes; no literal address
// appears outside it and the two memento tables. VAs are at the preferred base 0x400000: Resolve them against the
// loaded image. Includes: the standard library only; no Windows types.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>

namespace sfxt::game {

constexpr std::uintptr_t kPreferredBase = 0x400000;

enum class ExeBuild { Steam, Community };
const char* Name(ExeBuild build);

// Why an exe is not one of the two: not a PE image at all, a PE image of no build we know, or a known build whose code is
// not there to read (SteamStub keeps it encrypted until it runs).
enum class DetectError { NotAnImage, UnknownBuild, Packed };
const char* Describe(DetectError error);
using DetectResult = std::variant<ExeBuild, DetectError>;

// The build of the PE image loaded at `image` (the module's base): its link time, then the first bytes of
// System::Update, which only an unpacked exe has in place.
DetectResult Detect(const void* image);
// The running exe's image.
const void* MainImage();
// Detect over the running exe, once: the one answer to "which exe is this" for the whole process. Its first call must come
// before any hook goes into System::Update, whose first bytes detection reads (the sidecar's DllMain asks first).
const DetectResult& RunningExe();

struct Code { // a function, with the first bytes it must start with (-1: any byte); va 0 = absent in this build
	std::uintptr_t va = 0;
	std::span<const short> prologue;
	bool Present() const { return va != 0; }
};
struct Vtable { // a primary vftable
	std::uintptr_t va = 0;
	bool Present() const { return va != 0; }
};
struct Global { // a data address
	std::uintptr_t va = 0;
	bool Present() const { return va != 0; }
};

// The memento classes of the game (MementoTable*.inc): a primary vftable and the offset of its IMementoable subobject.
struct MementoEntry {
	std::uintptr_t vftable;
	std::size_t offset;
};

// A class that records into a memento ring of its own (a RING row of BattleAddresses.inc): its primary vftable and the
// offset of its GameMementoKey in the object.
struct MementoRing {
	Vtable vtable;
	std::uint32_t key = 0;
};

// A class whose objects embed an XG::Eva::EmRandom (a SEED row of BattleAddresses.inc): its primary vftable and the
// offset of the EmRandom in the object, its vftable word; the 32-bit seed (E9 of the gap list) is the word after it.
struct EmbeddedRandom {
	Vtable vtable;
	std::uint32_t at = 0;
	constexpr std::uint32_t Seed() const { return at + 4; }
};

// The rows of one row kind of BattleAddresses.inc that name a class and one offset in it (RING, SEED), in the file's order.
template <class Row, std::size_t N> struct RowList {
	static constexpr std::size_t kCapacity = N;
	std::array<Row, N> items{};
	std::size_t count = 0;
	constexpr void Add(Vtable vtable, std::uint32_t offset) { items[count++] = Row{vtable, offset}; }
	std::span<const Row> All() const { return {items.data(), count}; }
};

struct BattleAddresses {
	struct { Code update, destructor; Vtable vtable; } system;     // destructor: the deleting one, vtable slot 20
	struct { Code readPads; Vtable director, detailDirector; } input;
	struct {
		Vtable timeDirector, matchDirector, replayDirector, rankDirector, trainingDirector, viewDirector, blackOutDirector;
		Vtable charaActor, charaVisual, projectileActor, soundActor, decorActor, decorFxActor, fieldActor, cameraActor,
			vfxParticleVisual, decorFxParticle, vfxTraceVisual;
		Vtable charaCoordinator, projectileCoordinator, projectileManager, vfxActor, vfxContainer, postEffectActor, teamActor,
			teamStatus, aiActor, itemActor, itemBlrMask, itemBlrClaw, itemCdyKnife, hudCockpit, systemMessage;
		const MementoEntry* mementos = nullptr;
		std::size_t mementoCount = 0;
	} objects;
	struct { Code findById, initialize, inputRecord; } mementoKey; // checks and audit only, never called by netplay
	using MementoRings = RowList<MementoRing, 24>;
	MementoRings rings;                                            // the RING rows
	RowList<EmbeddedRandom, 4> seeds;                              // the SEED rows: E9's classes
	struct {
		Code sceneExit, sceneEnter;
		Vtable fightScene;
		Code introSkip, floorSkip, roundResultSkip, matchResultSkip, outroSkip, outroStart;
	} flow;
	struct { Code actionComponent, voiceComponent; } components;
	struct { Global emRandomSingleton, emEffectSeed; Vtable emRandom; } rng;
	struct { Global scheduler; } jobs;
	struct { Code frameEnd, wait; } limiter;
	struct { Code play, stop, playing, cue, setCallback, setPosition, stopCategories, actorDtor; Global cueSheets; } sound;
	// What a stub keeps for Sync to run on its real sound, and the voice chain's calls (Community only).
	struct {
		Code binderInvoke, voiceChain, voice, effect, effectTracked;
		bool Complete() const {
			return binderInvoke.Present() && voiceChain.Present() && voice.Present() && effect.Present() && effectTracked.Present();
		}
	} soundCallbacks;
	struct {
		Code event, owner, partner, sharedRelease;
		bool Complete() const { return event.Present() && owner.Present() && partner.Present() && sharedRelease.Present(); }
	} voiceChain;
	struct { std::size_t startMs = 0; } criPlayer;                // an offset in the CRI player, 0: not verified
	struct { Code cancelSwaps, cancelEvents, advanceAnnounce; Global announceMovie; } hud;
	struct { Code itemActorCtor, saveRequest, suspendStateUpdate, matchSeed, attackHolderCtor; } patches;
	// The Eva effect manager, the Vfx container's reclaim and a Vfx object's alive getter (slots 14 and 15 of
	// objects.vfxContainer and objects.vfxActor), the update every actor shares, the two calls that make or free a stage
	// effect, and the stage script's update, signal post and message handler.
	struct {
		Global manager, traceEngine;
		Vtable managerVtable, traceEngineVtable;
		Code containerReclaim, actorAlive, actorUpdate, luaEffectCreate, decorFxDeleter, fieldUpdate, fieldSignal, fieldMessage;
	} effects;
	struct { Global io; Vtable ioVtable; Code padsPlayback; } replay;
	struct {                                                       // VersusLaunch: a Versus Request without menus
		Code requestCreate, charaInit, charaCode, setChara, begin, commit, stageLookup, stageBgm, created, started;
		Code malloc, charaListInit, sharedReset, charaListAdd, slotNode, slotInsert, deviceSlots, saveDataManager;
		Global settingDefaults;
	} versus;
	struct {                                                       // MenuFlow: the main menu, entering and leaving Versus
		Code flowRow, sceneMgrCtor, sceneMgrDtor, sceneMgrOnMenu, mainMenuReady, battleUpdateTask, pauseOpen;
		Vtable pauseMenu;
	} menu;
	struct {                                                       // FighterReader: the state machine's states
		Vtable stand, crouch, standToCrouch, crouchToStand, takeoff, jump, landing, turnStand, turnCrouch, turnWalk, forward, backward,
			dash, backdash, guardStand, guardCrouch, guard, skill, hit, blow, bound, down, riseNeutral, riseForward, riseBack, sequence,
			assault, ringIn, ringOut;
	} fighterStates;
	struct {                                                       // TrainingMode: the game's Training without menus
		Code requestCreate, modeCtor, pauseTask;
		Vtable pauseMenu, modeEvent;
	} training;
	struct {                                                       // CustomizeData, CustomizeEditor: the custom colours
		Code commit, editorFrame, modeStart;
		Global paletteRgba;
	} costume;
	struct {                                                       // GemUnits: the player's saved gem units
		Code fighterPlace;
	} gems;
};

const BattleAddresses* BattleAddressesFor(ExeBuild build);

// The address of a table entry in the image loaded at `image`.
inline std::uint8_t* Resolve(std::uintptr_t va, const void* image) {
	return const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(image)) + (va - kPreferredBase);
}

} // namespace sfxt::game
