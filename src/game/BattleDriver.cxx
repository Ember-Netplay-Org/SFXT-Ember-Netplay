#include "BattleDriver.hxx"

#include "FramePart.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {

// The two hooks' only state: where the driver is, and the functions the trampolines run. Each target starts as the
// function's address and becomes its trampoline when HookSet commits.
BattleDriver* s_driver;
UpdateWatch s_watch;
void* s_updateTarget;
void* s_destructorTarget;

using UpdateFn = int(__thiscall*)(void* system);
using DestructorFn = void*(__thiscall*)(void* system, unsigned flags);

void* __fastcall DestructorDetour(void* system, void*, unsigned flags) {
	void* result = reinterpret_cast<DestructorFn>(s_destructorTarget)(system, flags);
	if (s_driver) s_driver->BattleGone(system);
	return result;
}

} // namespace

int BattleUpdate::RunOriginal() {
	return reinterpret_cast<UpdateFn>(s_updateTarget)(system_);
}

namespace {

int Update(void* system) {
	const InPart inside(FramePart::BattleUpdate);
	if (!s_driver) return reinterpret_cast<UpdateFn>(s_updateTarget)(system);
	BattleUpdate update(system);
	return s_driver->Update(update);
}

int __fastcall UpdateDetour(void* system, void*) {
	UpdateBegun();
	const int result = Update(system);
	if (s_watch) s_watch(system);
	return result;
}

} // namespace

void SetBattleDriver(BattleDriver* driver) {
	s_driver = driver;
}

void SetUpdateWatch(UpdateWatch watch) {
	s_watch = watch;
}

void InstallBattleDriver(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	const Code& update = addresses.system.update;
	const Code& destructor = addresses.system.destructor;
	s_updateTarget = Resolve(update.va, image);
	s_destructorTarget = Resolve(destructor.va, image);
	hooks.Attach(&s_updateTarget, reinterpret_cast<void*>(&UpdateDetour), "system.update", update.prologue);
	hooks.Attach(&s_destructorTarget, reinterpret_cast<void*>(&DestructorDetour), "system.destructor", destructor.prologue);
}

} // namespace sfxt::game
