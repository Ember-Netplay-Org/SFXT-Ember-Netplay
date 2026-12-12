#include "HudUndo.hxx"
#include "MementoStore.hxx"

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
	frames_[Index(kept_++)] = frame;
}

bool HudUndo::HasPending(int frame) const {
	return count_ && kept_ && frames_[Index(kept_ - 1)] != frame;
}

void HudUndo::CommitPending(const BattleSystem& system, int frame) {
	if (!HasPending(frame)) return;
	if (void* cockpit = system.Find(system.Addresses().objects.hudCockpit)) {
		RecordObject(cockpit, FrameKeyAfterUpdate(static_cast<std::uint32_t>(frame), system.SpawnClock()));
		Saved(frame);
	}
}

int HudUndo::LastSave(int frame) const {
	for (int at = kept_ - 1; at >= 0; --at)
		if (frames_[Index(at)] == frame) return at;
	return -1;
}

bool HudUndo::CanRewind(int frame, int current) const {
	constexpr int kHistory = 30;
	const int at = LastSave(frame);
	const int pending = HasPending(current) ? 1 : 0;
	return at >= 0 && kept_ - at + pending <= kHistory;
}

HudUndo::Rewind::Rewind(HudUndo& hud, int frame) : hud_(hud) {
	if (!hud_.count_) return;
	const int at = hud_.LastSave(frame);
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
