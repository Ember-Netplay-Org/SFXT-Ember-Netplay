#pragma once

// Who runs a battle update (docs/design/EMBER_ROLLBACK_CORE.md sections 4.4 and 5.2): the one detour of
// Battle::Detail::System::Update and the one on the System's deleting destructor. While a driver is registered, the
// game's update goes to it instead of running: it decides when and how often the game's own update (the trampoline) runs.
// With none registered, both hooks pass straight through. Everything runs on the game thread. Includes: Windows and
// Detours through HookSet, nothing else.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"

namespace sfxt::game {

// The game's own update of one System: what a call of the update detour hands its driver, and what a rollback replays
// from outside one (GGPO also replays frames inside ggpo_idle, which the frame end's poll calls).
class BattleUpdate {
public:
	explicit BattleUpdate(void* system) : system_(system) {}
	void* System() const { return system_; }
	// The game's own System::Update (the trampoline) on this System: as often as the driver needs, once per simulated
	// frame. Returns the game's result.
	int RunOriginal();

private:
	void* system_;
};

class BattleDriver {
public:
	virtual ~BattleDriver() = default;
	// Instead of the original, while registered.
	virtual int Update(BattleUpdate& update) = 0;
	// A System's deleting destructor (vtable slot 20) has run. The pointer is a name and nothing more: its memory is gone.
	virtual void BattleGone(void* system) = 0;
};

// Null: the game's own update.
void SetBattleDriver(BattleDriver* driver);

// Told after each call of the update detour has returned, whoever ran it (the game's own update, or the driver's step):
// the battle as the frame it presents left it. One watch; it reads the battle and changes nothing (Ember's Training
// battle, src/ember/SfxtTrainingBattle). Null: none.
using UpdateWatch = void (*)(void* system);
void SetUpdateWatch(UpdateWatch watch);

// The update detour beats the game thread's heartbeat (game/FramePart: UpdateBegun, and FramePart::BattleUpdate while
// one runs), driver or not, for the hang watchdog (src/sfxt/HangWatch).

// Adds the two hooks to `hooks`, for the exe image loaded at `image`. One installation per process: the hooks keep their
// trampolines in this file's statics (a detour has no context argument).
void InstallBattleDriver(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

} // namespace sfxt::game
