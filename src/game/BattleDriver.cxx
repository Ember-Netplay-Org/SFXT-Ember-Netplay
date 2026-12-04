#include "BattleDriver.hxx"

#include "FramePart.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {

// The two hooks' only state: where the driver is, and the functions the trampolines run. Each target starts as the
// function's address and becomes its trampoline when HookSet commits.
BattleDriver* s_driver;
UpdateBeat s_beat;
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

// The game thread inside one update, for the heartbeat.
class Inside {
public:
	Inside() : part_(FramePart::BattleUpdate) {
		s_beat.thread = GetCurrentThreadId();
		++s_beat.begun;
		s_beat.inside = true;
	}
	~Inside() { s_beat.inside = false; }
	Inside(const Inside&) = delete;
	Inside& operator=(const Inside&) = delete;

private:
	InPart part_;
};

int __fastcall UpdateDetour(void* system, void*) {
	const Inside inside;
	if (!s_driver) return reinterpret_cast<UpdateFn>(s_updateTarget)(system);
	BattleUpdate update(system);
	return s_driver->Update(update);
}

} // namespace

void SetBattleDriver(BattleDriver* driver) {
	s_driver = driver;
}

const UpdateBeat& Beat() {
	return s_beat;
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
