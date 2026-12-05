#include "HudUndo.hxx"

namespace sfxt::game {
namespace {

// The hooks' only state (a detour has no context argument): the owner, and each hooked target, which starts as the
// function's address and becomes its trampoline when HookSet commits.
HudUndo* s_owner;
void* s_cancelSwapsTarget;
void* s_cancelEventsTarget;

using CancelSwapsFn = void(__stdcall*)(void* cockpit, int n);
using CancelEventsFn = void(__fastcall*)(void* bars, void* edx, int n);

int CountFor(int engineCount) {
	return s_owner ? s_owner->UndoCount(engineCount) : engineCount;
}

void __stdcall CancelSwapsDetour(void* cockpit, int n) {
	reinterpret_cast<CancelSwapsFn>(s_cancelSwapsTarget)(cockpit, CountFor(n));
}
void __fastcall CancelEventsDetour(void* bars, void* edx, int n) {
	reinterpret_cast<CancelEventsFn>(s_cancelEventsTarget)(bars, edx, CountFor(n));
}

} // namespace

HudUndo::~HudUndo() {
	if (s_owner == this) s_owner = nullptr;
}

void HudUndo::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	s_owner = this;
	s_cancelSwapsTarget = Resolve(a.hud.cancelSwaps.va, image);
	s_cancelEventsTarget = Resolve(a.hud.cancelEvents.va, image);
	hooks.Attach(&s_cancelSwapsTarget, reinterpret_cast<void*>(&CancelSwapsDetour), "hud.cancelSwaps", a.hud.cancelSwaps.prologue);
	hooks.Attach(&s_cancelEventsTarget, reinterpret_cast<void*>(&CancelEventsDetour), "hud.cancelEvents", a.hud.cancelEvents.prologue);
}

void HudUndo::BeginBattle() {
	active_ = true;
	rewind_.reset();
}

void HudUndo::EndBattle() {
	active_ = false;
	rewind_.reset();
}

HudUndo::Rewind::Rewind(HudUndo& hud, int records) : hud_(hud) {
	if (hud_.active_) hud_.rewind_ = records;
}

HudUndo::Rewind::~Rewind() {
	hud_.rewind_.reset();
}

int HudUndo::UndoCount(int engineCount) const {
	if (!active_) return engineCount;
	return rewind_.value_or(0);
}

} // namespace sfxt::game
