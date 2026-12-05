#include "HudResync.hxx"

#include <cstring>

namespace sfxt::game {
namespace {

// The hooks' only state (a detour has no context argument): the owner, and each hooked target, which starts as the
// function's address and becomes its trampoline when HookSet commits.
HudResync* s_owner;
void* s_cancelSwapsTarget;
void* s_cancelEventsTarget;

using CancelSwapsFn = void(__stdcall*)(std::uint8_t* data, int n);
using CancelEventsFn = void(__fastcall*)(std::uint8_t* data, void* edx, int n);

int CountFor(std::uint8_t* cockpit, int engineCount) {
	return s_owner ? s_owner->UndoCount(cockpit, engineCount) : engineCount;
}

void __stdcall CancelSwapsDetour(std::uint8_t* data, int n) {
	reinterpret_cast<CancelSwapsFn>(s_cancelSwapsTarget)(data, CountFor(data, n));
}
void __fastcall CancelEventsDetour(std::uint8_t* data, void* edx, int n) {
	reinterpret_cast<CancelEventsFn>(s_cancelEventsTarget)(data, edx, CountFor(nullptr, n));
}

} // namespace

HudResync::~HudResync() {
	if (s_owner == this) s_owner = nullptr;
}

void HudResync::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	s_owner = this;
	s_cancelSwapsTarget = Resolve(a.hud.cancelSwaps.va, image);
	s_cancelEventsTarget = Resolve(a.hud.cancelEvents.va, image);
	hooks.Attach(&s_cancelSwapsTarget, reinterpret_cast<void*>(&CancelSwapsDetour), "hud.cancelSwaps", a.hud.cancelSwaps.prologue);
	hooks.Attach(&s_cancelEventsTarget, reinterpret_cast<void*>(&CancelEventsDetour), "hud.cancelEvents", a.hud.cancelEvents.prologue);
}

void HudResync::BeginBattle() {
	EndBattle();
	active_ = true;
}

void HudResync::EndBattle() {
	active_ = false;
	rewind_.reset();
	cockpit_ = nullptr;
}

HudResync::Rewind::Rewind(HudResync& hud, int records) : hud_(hud) {
	if (hud_.active_) hud_.rewind_ = records;
}

HudResync::Rewind::~Rewind() {
	hud_.rewind_.reset();
}

int HudResync::UndoCount(std::uint8_t* cockpit, int engineCount) {
	if (!active_) return engineCount;
	if (!rewind_) return 0;
	if (cockpit && !cockpit_) cockpit_ = cockpit;
	return *rewind_;
}

std::optional<std::array<std::uint32_t, 2>> HudResync::PointIndices() const {
	if (!cockpit_) return std::nullopt;
	std::array<std::uint32_t, 4> cache{}; // current and previous point index of side 0, then side 1, at +8
	std::memcpy(cache.data(), cockpit_ + 8, sizeof cache);
	return std::array<std::uint32_t, 2>{cache[0], cache[2]};
}

} // namespace sfxt::game
