#include "HudResync.hxx"

#include <windows.h>

#include <algorithm>
#include <cassert>
#include <cstddef>

namespace sfxt::game {
namespace {

// The hooks' only state (a detour has no context argument): the owner, and the functions the trampolines and the game's
// own refresh run. Each hooked target starts as the function's address and becomes its trampoline when HookSet commits.
HudResync* s_owner;
void* s_changeTarget;
void* s_cancelSwapsTarget;
void* s_cancelEventsTarget;
void* s_refresh;
void* s_announceTarget;
void* s_clearAnnouncer;

constexpr std::ptrdiff_t kLockBehindCockpit = 0x44; // the cockpit data starts with its critical section
constexpr std::ptrdiff_t kRefreshObject = 0x100;    // the bars' object, from the start of the cockpit data

using ChangeFn = void(__fastcall*)(std::uint32_t index, std::uint8_t* data, int side);
using CancelSwapsFn = void(__stdcall*)(std::uint8_t* data, int n);
using CancelEventsFn = void(__fastcall*)(std::uint8_t* data, void* edx, int n);
using RefreshFn = void(__thiscall*)(std::uint8_t* bars, int side);
using AnnounceFn = void(__thiscall*)(void* announcer, int id);
using ClearAnnouncerFn = void(__thiscall*)(void* announcer);

// The game's life bars, over the trampoline of its change function, and its announcer, over the trampoline of its request.
class GameHud final : public HudEngine {
public:
	void Show(std::uint8_t* cockpit, int side, std::uint32_t from, std::uint32_t to) override {
		auto* lock = reinterpret_cast<CRITICAL_SECTION*>(cockpit - kLockBehindCockpit);
		EnterCriticalSection(lock);
		reinterpret_cast<std::uint32_t*>(cockpit + 8)[2 * side] = from; // the swap then records it as prev
		reinterpret_cast<ChangeFn>(s_changeTarget)(to, cockpit, side);
		reinterpret_cast<RefreshFn>(s_refresh)(cockpit - kLockBehindCockpit + kRefreshObject, side);
		LeaveCriticalSection(lock);
	}
	void Announce(void* announcer, int id) override { reinterpret_cast<AnnounceFn>(s_announceTarget)(announcer, id); }
	void ClearAnnouncer(void* announcer) override { reinterpret_cast<ClearAnnouncerFn>(s_clearAnnouncer)(announcer); }
};

GameHud s_gameHud;

void __fastcall ChangeDetour(std::uint32_t index, std::uint8_t* data, int side) {
	if (!s_owner || s_owner->OnChange(data, side, index) == HudChange::RunGame)
		reinterpret_cast<ChangeFn>(s_changeTarget)(index, data, side);
}

void __fastcall AnnounceDetour(void* announcer, void*, int id) {
	if (!s_owner || s_owner->OnAnnounce(announcer, id) == HudChange::RunGame)
		reinterpret_cast<AnnounceFn>(s_announceTarget)(announcer, id);
}

// n = 0 inside a netplay battle: rollback restores the bars itself.
void __stdcall CancelSwapsDetour(std::uint8_t* data, int n) {
	reinterpret_cast<CancelSwapsFn>(s_cancelSwapsTarget)(data, s_owner && s_owner->Active() ? 0 : n);
}
void __fastcall CancelEventsDetour(std::uint8_t* data, void* edx, int n) {
	reinterpret_cast<CancelEventsFn>(s_cancelEventsTarget)(data, edx, s_owner && s_owner->Active() ? 0 : n);
}

} // namespace

HudResync::HudResync() : HudResync(s_gameHud) {}

HudResync::HudResync(HudEngine& engine) : engine_(&engine) {}

HudResync::~HudResync() {
	if (s_owner == this) s_owner = nullptr;
}

void HudResync::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	s_owner = this;
	s_changeTarget = Resolve(a.hud.change.va, image);
	s_cancelSwapsTarget = Resolve(a.hud.cancelSwaps.va, image);
	s_cancelEventsTarget = Resolve(a.hud.cancelEvents.va, image);
	s_refresh = Resolve(a.hud.refresh.va, image);
	s_announceTarget = Resolve(a.hud.announce.va, image);
	s_clearAnnouncer = Resolve(a.hud.clearAnnouncer.va, image);
	hooks.Attach(&s_changeTarget, reinterpret_cast<void*>(&ChangeDetour), "hud.change", a.hud.change.prologue);
	hooks.Attach(&s_cancelSwapsTarget, reinterpret_cast<void*>(&CancelSwapsDetour), "hud.cancelSwaps", a.hud.cancelSwaps.prologue);
	hooks.Attach(&s_cancelEventsTarget, reinterpret_cast<void*>(&CancelEventsDetour), "hud.cancelEvents", a.hud.cancelEvents.prologue);
	hooks.Attach(&s_announceTarget, reinterpret_cast<void*>(&AnnounceDetour), "hud.announce", a.hud.announce.prologue);
}

void HudResync::BeginBattle() {
	EndBattle();
	active_ = true;
	announced_ = played_ = Announced{};
	tally_ = AnnouncerTally{};
	slots_.fill(Slot{});
}

void HudResync::EndBattle() {
	active_ = false;
	cockpit_ = nullptr;
	announcer_ = nullptr;
	dirty_ = false;
}

void HudResync::Save(int slot) {
	assert(slot >= 0 && slot < kSlots);
	Slot& s = slots_[slot];
	s.saved = cockpit_ != nullptr;
	if (s.saved) std::copy_n(CacheWords(), s.words.size(), s.words.begin());
	s.announced = announced_;
}

void HudResync::Restore(int slot) {
	assert(slot >= 0 && slot < kSlots);
	const Slot& s = slots_[slot];
	announced_ = s.announced;
	dirty_ = true;
	if (!cockpit_) return;
	const Cache& words = s.saved ? s.words : base_;
	std::copy(words.begin(), words.end(), CacheWords());
}

HudChange HudResync::OnChange(std::uint8_t* cockpit, int side, std::uint32_t index) {
	if (!active_) return HudChange::RunGame;
	if (!cockpit_) {
		cockpit_ = cockpit;
		std::copy_n(CacheWords(), base_.size(), base_.begin());
		shown_ = {CacheWords()[0], CacheWords()[2]};
	} else if (cockpit != cockpit_) {
		return HudChange::RunGame;
	}
	if (side < 0 || side > 1) return HudChange::RunGame;
	if (replaying_) {
		std::uint32_t* cache = CacheWords();
		cache[2 * side + 1] = cache[2 * side];
		cache[2 * side] = index;
		return HudChange::Absorb;
	}
	shown_[side] = index;
	return HudChange::RunGame;
}

HudChange HudResync::OnAnnounce(void* announcer, int id) {
	if (!active_) return HudChange::RunGame;
	if (!announcer_) announcer_ = announcer;
	else if (announcer != announcer_) return HudChange::RunGame;
	announced_ = Announced{announced_.count + 1, id};
	if (replaying_) {
		++tally_.absorbed;
		return HudChange::Absorb;
	}
	played_ = announced_;
	++tally_.played;
	return HudChange::RunGame;
}

void HudResync::AfterFrame() {
	if (!dirty_) { // the game's own requests keep each movie and its cache together
		if (cockpit_) shown_ = {CacheWords()[0], CacheWords()[2]};
		return;
	}
	dirty_ = false;
	FollowCockpit();
	FollowAnnouncer();
}

void HudResync::FollowCockpit() {
	if (!cockpit_) return;
	const std::uint32_t* cache = CacheWords();
	for (int side = 0; side < 2; ++side) {
		const std::uint32_t index = cache[2 * side];
		if (index == shown_[side]) continue;
		engine_->Show(cockpit_, side, shown_[side], index);
		shown_[side] = index;
	}
}

// The movie to the simulation's newest request: the one showing stays; one the shown frames did not have plays now; one
// the simulation took back is cleared.
void HudResync::FollowAnnouncer() {
	if (!announcer_ || announced_ == played_) return;
	if (announced_.count < played_.count) {
		engine_->ClearAnnouncer(announcer_);
		++tally_.cleared;
	} else {
		engine_->Announce(announcer_, announced_.id);
		++tally_.late;
	}
	played_ = announced_;
}

} // namespace sfxt::game
