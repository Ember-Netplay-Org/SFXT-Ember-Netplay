#include "HudUndo.hxx"

#include <cassert>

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
	count_ = 0;
	oldest_ = kept_ = 0;
}

void HudUndo::EndBattle() {
	count_.reset();
}

void HudUndo::Saved(int frame) {
	if (!count_) return;
	if (kept_ == kKept) {
		oldest_ = (oldest_ + 1) % kKept;
		--kept_;
	}
	frames_[static_cast<std::size_t>((oldest_ + kept_) % kKept)] = frame;
	++kept_;
}

HudUndo::Rewind::Rewind(HudUndo& hud, int frame) : hud_(hud) {
	if (!hud_.count_) return;
	int at = hud_.kept_ - 1;
	while (at >= 0 && hud_.frames_[static_cast<std::size_t>((hud_.oldest_ + at) % kKept)] != frame) --at;
	assert(at >= 0 && "HudUndo: a load of a frame the timeline does not hold");
	if (at < 0) return;
	hud_.count_ = hud_.kept_ - 1 - at;
	hud_.kept_ = at + 1;
}

HudUndo::Rewind::~Rewind() {
	if (hud_.count_) hud_.count_ = 0;
}

int HudUndo::UndoCount(int engineCount) const {
	return count_.value_or(engineCount);
}

} // namespace sfxt::game
