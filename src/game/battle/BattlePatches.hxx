#pragma once

// The determinism fixes the battle's code itself needs under rollback (docs/design/EMBER_ROLLBACK_CORE.md sections 3.2,
// 3.3 and 5.2), each found the hard way by FRaccie, each tied to its requirement:
//
//   R22  ItemActor memory zeroed before its constructor (Cody's knife, Vega's claw and mask): their memento copies bytes
//        the constructor never sets. Always on: the items are built with the battle, before its first update, and fresh
//        memory that starts zeroed changes nothing a constructor reads.
//   C5   Action::AttackHolder's attack flags word (+0x98) set right after its constructor, which leaves it unwritten, to
//        the value the holder's own resets give it (0xC000): every fighter's memento copies it, so the state before the
//        battle's first update held each process's heap leftovers there (EMBER_DETERMINISM.md cause C5). Always on, for
//        the same reason as R22: the first update's reset writes the same value.
//   R25  the projectile camera clamp skipped (a CodePatch in Projectile SuspendState's update): a resim leaves the camera
//        a few ULP off, so a projectile at its bound died a frame apart on two machines. Applied for a netplay battle and
//        reverted after it, so offline battles keep the game's own rule. Without its site there is no netplay.
//   R39  the game's end-of-battle save held while frames can still be replayed (its save thread serialised records a
//        rollback was rewriting: SaveError, the battle torn down), started once the result is final or the battle's
//        netplay ends.
//   R19  the fighters' seed base (MatchStart's director +0x4C -> slot 0 -> +0x70, the Setting's +0x70): its one writer is
//        VersusLaunch (the room's seed, on both machines). Until 2026-12-04 this hook wrote it a second time; it now only
//        reads it at each netplay battle's MatchStart, for the battle's end line (both copies' lines show the same base).
//
// And every match's start, offline ones included, told to the composition's listener (the guests' caches, R63: the
// guests module lives with the port base, which game/ does not include; the sidecar's MatchSeedHook called it until the
// core took the hook).
//
// Not here: PatchEffectTick and PatchDecorResim (replaced by BattleEffects), the asset integrity hook (guests, R63: the
// offline path needs it too, so it is the port base's).
// Game thread only. Includes: Windows and Detours through HookSet and CodePatch.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (ItemActorCtorHook, PatchProjectileCamera, SaveRequestHook,
// MatchSeedHook; MIT, see LICENSE).

#include <cstdint>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/CodePatch.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

// What the patches did in one netplay battle, for its end line.
struct PatchesReport {
	bool cameraPatched = false;     // R25 took (false: the bytes at its site changed after install, or the write failed)
	unsigned itemsZeroed = 0;       // R22, since the battle began
	bool saveHeld = false;          // R39: the game asked to save while the result was open
	std::optional<std::uint32_t> seedBase; // R19: the fighters' seed base at MatchStart (none: no MatchStart in netplay)
};

class BattlePatches {
public:
	BattlePatches();
	~BattlePatches();
	BattlePatches(const BattlePatches&) = delete;
	BattlePatches& operator=(const BattlePatches&) = delete;

	// The four hooks (item and attack holder constructors, save request, match seed) and the camera site, for the exe image at `image`.
	// False when the camera site is not found once in its function: the caller then refuses netplay (battle/BattleStack),
	// since the game's clamp reads the camera, which the hash does not hold whole (HashMasks.cxx, the camera's aim). One
	// owner per process: the hooks reach it through one static.
	bool InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// Called after the game's MatchStart of every match, netplay or not (set once, before the first battle).
	using MatchStarted = void (*)();
	void SetMatchStarted(MatchStarted listener) { matchStarted_ = listener; }

	// A netplay battle starts: camera patched, saves held, the seed base read at its MatchStart.
	void BeginNetplayBattle();
	// Its result is final (nothing will be replayed): a held save starts, later ones pass.
	void ResultFinal();
	// Its netplay ends: the camera patch reverted, a held save started.
	PatchesReport EndNetplayBattle();

private:
	static BattlePatches* s_owner;
	static void* __stdcall ItemActorCtorDetour(void* item);
	static void* __stdcall AttackHolderCtorDetour(void* holder);
	static int __fastcall SaveRequestDetour(void* impl, void* edx, char flag);
	static void __stdcall MatchSeedDetour(std::uint8_t* director);
	void StartHeldSave();

	std::optional<CodePatch> camera_;
	void* itemActorCtor_ = nullptr; // the trampolines once HookSet commits
	void* attackHolderCtor_ = nullptr;
	void* saveRequest_ = nullptr;
	void* matchSeed_ = nullptr;
	MatchStarted matchStarted_ = nullptr;

	// The netplay battle in progress: whether its result is final (the game's saves then pass).
	struct Netplay {
		bool resultFinal = false;
	};
	std::optional<Netplay> netplay_;
	struct HeldSave {
		void* impl;
		char flag;
	};
	std::optional<HeldSave> held_;
	PatchesReport report_;
};

} // namespace sfxt::game
