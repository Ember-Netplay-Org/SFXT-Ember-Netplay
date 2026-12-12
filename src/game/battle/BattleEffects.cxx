#include "game/battle/BattleEffects.hxx"

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cassert>
#include <cstring>
#include <utility>

#include "game/battle/EvaLocks.hxx"
#include "game/battle/PresentationActors.hxx"
#include "game/battle/VfxActorSlots.hxx"

namespace sfxt::game {
namespace {

// The vftable slots VfxReclaim answers for (EMBER_EFFECTS_ROLLBACK.md 8.d): the container's reclaim, the "VfxDelete"
// task, and the object's alive getter, which the reclaim asks.
constexpr std::size_t kReclaimSlot = 14, kAliveSlot = 15;

using ReclaimFn = int(__thiscall*)(void* container);
using AliveFn = int(__thiscall*)(void* actor);
using ActorUpdateFn = int(__thiscall*)(void* actor, float dt);
using FieldUpdateFn = int(__thiscall*)(void* field);
using FieldPostFn = int(__thiscall*)(void* field, void* what);

// An owed kill per object of a container at most.
constexpr std::size_t kOwedKillsAtMost = vfx_container::kMaxCapacity;

// The two guarded calls' trampolines. Their conventions are not needed: the shims below save every register, note the
// call and jump on, so they need a place an indirect jump can name (a detour has no context argument).
void* s_luaEffectCreate;
void* s_decorFxDeleter;

EffectsOff OffBecause(OpenError error) {
	switch (error) {
	case OpenError::WrongVftable: return EffectsOff::WrongVftable;
	case OpenError::PoolsNotMade: return EffectsOff::PoolsNotMade;
	case OpenError::PoolLayout: return EffectsOff::PoolLayout;
	case OpenError::FreeStackCorrupt: return EffectsOff::FreeStackCorrupt;
	}
	return EffectsOff::WrongVftable;
}

} // namespace

void __cdecl NoteStageEffectMade() {
	if (BattleEffects::s_owner) BattleEffects::s_owner->OnStageEffect(StageEffectChange::Made);
}

void __cdecl NoteStageEffectFreed() {
	if (BattleEffects::s_owner) BattleEffects::s_owner->OnStageEffect(StageEffectChange::Freed);
}

namespace {

__declspec(naked) void LuaEffectCreateShim() {
	__asm {
		pushad
		pushfd
		call NoteStageEffectMade
		popfd
		popad
		jmp dword ptr [s_luaEffectCreate]
	}
}

__declspec(naked) void DecorFxDeleterShim() {
	__asm {
		pushad
		pushfd
		call NoteStageEffectFreed
		popfd
		popad
		jmp dword ptr [s_decorFxDeleter]
	}
}

} // namespace

const char* Describe(EffectsOff why) {
	switch (why) {
	case EffectsOff::NotInstalled: return "the effect hooks are not installed";
	case EffectsOff::WrongVftable: return "the Eva manager is not the build's EmEffect";
	case EffectsOff::PoolsNotMade: return "the Eva pools are not made";
	case EffectsOff::PoolLayout: return "an Eva pool is not laid out as the game's";
	case EffectsOff::FreeStackCorrupt: return "an Eva pool's free stack is corrupt";
	}
	return "";
}

BattleEffects* BattleEffects::s_owner = nullptr;

BattleEffects::~BattleEffects() {
	if (s_owner == this) s_owner = nullptr;
}

void BattleEffects::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	assert(!s_owner && "BattleEffects: one owner per process");
	s_owner = this;
	build_ = EffectBuildFor(a, image);
	const auto& e = a.effects;
	auto slot = [image](Vtable v, std::size_t index) { return reinterpret_cast<void**>(Resolve(v.va, image)) + index; };
	auto detour = [](auto fn) { return reinterpret_cast<void*>(fn); };
	hooks.AttachSlot(slot(a.objects.vfxContainer, kReclaimSlot), detour(&ReclaimShim), &reclaim_original_, "effects.containerReclaim",
	                 Resolve(e.containerReclaim.va, image));
	hooks.AttachSlot(slot(a.objects.vfxActor, kAliveSlot), detour(&AliveShim), &alive_original_, "effects.actorAlive",
	                 Resolve(e.actorAlive.va, image));
	actorUpdate_ = Resolve(e.actorUpdate.va, image);
	hooks.Attach(&actorUpdate_, detour(&ActorUpdateShim), "effects.actorUpdate", e.actorUpdate.prologue);
	s_luaEffectCreate = Resolve(e.luaEffectCreate.va, image);
	hooks.Attach(&s_luaEffectCreate, detour(&LuaEffectCreateShim), "effects.luaEffectCreate", e.luaEffectCreate.prologue);
	s_decorFxDeleter = Resolve(e.decorFxDeleter.va, image);
	hooks.Attach(&s_decorFxDeleter, detour(&DecorFxDeleterShim), "effects.decorFxDeleter", e.decorFxDeleter.prologue);
	fieldUpdate_ = Resolve(e.fieldUpdate.va, image);
	hooks.Attach(&fieldUpdate_, detour(&FieldUpdateShim), "effects.fieldUpdate", e.fieldUpdate.prologue);
	fieldSignal_ = Resolve(e.fieldSignal.va, image);
	hooks.Attach(&fieldSignal_, detour(&FieldSignalShim), "effects.fieldSignal", e.fieldSignal.prologue);
	fieldMessage_ = Resolve(e.fieldMessage.va, image);
	hooks.Attach(&fieldMessage_, detour(&FieldMessageShim), "effects.fieldMessage", e.fieldMessage.prologue);
}

std::optional<EffectsOff> BattleEffects::BeginBattle(std::uint32_t seed, GameMemory memory) {
	gameThread_ = GetCurrentThreadId();
	reclaim_.Clear();
	stageEffectCount_ = stageEffectsTaken_ = passesUnheld_ = 0;
	books_.Clear();
	booksTotal_ = {};
	links_.Clear();
	linksTotal_ = {};
	if (!build_) return EffectsOff::NotInstalled;
	memory_ = memory;
	if (pools_) {
		pools_->Reset();
	} else {
		std::variant<EffectState, OpenError> opened = EffectState::Open(memory, *build_);
		if (const OpenError* error = std::get_if<OpenError>(&opened)) return OffBecause(*error);
		pools_.emplace(std::move(std::get<EffectState>(opened)));
	}
	OpenTraces();
	const EvaLockGuard lock(memory_, build_->evaManager);
	memory_.Store(build_->evaManager + eva::kSeed, EffectSeed(seed));
	pools_->BeginBattle(StageSeed(seed));
	return std::nullopt;
}

// The trails' engine opens with the pools, or later: it makes its pools when the game first needs a trail. A failed open is
// tried again at the next save; until it opens, trails run with the game's own tick (no trail state is saved).
void BattleEffects::OpenTraces() {
	if (traces_) {
		traces_->Reset();
		return;
	}
	std::variant<TraceState, OpenError> opened = TraceState::Open(memory_, build_->traceEngine, build_->traceEngineVftable);
	if (TraceState* traces = std::get_if<TraceState>(&opened)) traces_.emplace(std::move(*traces));
}

std::string EffectsReport::Line() const {
	char line[900];
	std::snprintf(line, sizeof line,
	              "effects: saves %u restores %u (keeping the stage's %u, the stage in the way %u) over-budget %u corrupt %u peak %zu KiB "
	              "held %zu reclaim-overflow %u reclaims unheld %u owed kills %u (slot free %u, not given back %u, relisted %u, replaced %u) stage effects %u "
	              "bookkeeping put back %d, late stamps kept %d, left (laid out %d, free object missing %d, groups: too many %d, no room %d, "
	              "a stranger %d, late lost %d)",
	              pools.saves, pools.restores, pools.stageRestores, pools.stageConflicts, pools.overBudget, pools.corrupt,
	              pools.peakPayload / 1024, held, reclaimOverflows, passesUnheld, owedKills.killed, owedKills.killedSlotFree, owedKills.killedNotGiven,
	              owedKills.relisted, owedKills.replaced, stageEffects, books.containers, books.lateKept, books.laidOut, books.freeMissing,
	              books.groupsMany, books.groupsRoom, books.groupsStranger, books.lateLost);
	return line;
}

std::string EffectsReport::VisualsLine() const {
	char trails[200] = "trails not saved (the trails' engine did not open)";
	if (tracesOpen)
		std::snprintf(trails, sizeof trails, "trails saves %u restores %u (missed %u) corrupt %u peak %u runs %zu KiB", traces.saves,
		              traces.restores, traces.missed, traces.corrupt, traces.peakLive, traces.peakPayload / 1024);
	char line[500];
	std::snprintf(line, sizeof line,
	              "effects: links put back %d (control blocks released %d, components gone %d, frames not kept whole %d), visuals' "
	              "unsaved words put back %d; %s",
	              links.written, links.released, links.gone, links.unkept, links.visualWords, trails);
	return line;
}
EffectsReport BattleEffects::EndBattle() {
	assert(GetCurrentThreadId() == gameThread_);
	EffectsReport report;
	if (pools_) report.pools = pools_->Stats();
	report.tracesOpen = traces_.has_value();
	if (traces_) report.traces = traces_->Stats();
	report.held = reclaim_.Held();
	report.reclaimOverflows = reclaim_.Overflows();
	report.passesUnheld = passesUnheld_;
	report.owedKills = reclaim_.OwedKills();
	report.stageEffects = stageEffectCount_;
	report.books = booksTotal_;
	report.links = linksTotal_;
	reclaim_.Clear();
	return report;
}

BattleEffects::UpdateScope::UpdateScope(BattleEffects& effects, std::uint32_t frame, bool replaying, bool rewindable)
	: effects_(effects) {
	assert(GetCurrentThreadId() == effects_.gameThread_ && "BattleEffects: updates are driven on the battle's thread");
	effects_.reclaim_.BeginUpdate(frame);
	effects_.update_ = UpdateFrame{frame, replaying, rewindable};
	effects_.inUpdate_ = true;
}

BattleEffects::UpdateScope::~UpdateScope() {
	effects_.inUpdate_ = false;
	effects_.update_.reset();
}

const BattleEffects::UpdateFrame* BattleEffects::Driven() const {
	// The thread first: update_ is the game thread's alone.
	return GetCurrentThreadId() == gameThread_ && update_ ? &*update_ : nullptr;
}

// An anchor contains no actor-owned visuals. None of the discarded timeline's
// handles, links or snapshots is a source for a subsequent short rewind.
void BattleEffects::RestartReplayEffects() {
	reclaim_.Clear();
	lateKept_ = 0;
	books_.Clear();
	links_.Clear();
	if (pools_) pools_->ForgetSaves();
	if (traces_) traces_->ForgetSaves();
}

SaveResult BattleEffects::Save(FrameKey key, const BattleSystem& s, SaveTimes* times) {
	using Clock = std::chrono::steady_clock;
	Clock::time_point mark = times ? Clock::now() : Clock::time_point{};
	const auto lap = [&](double SaveTimes::*part) {
		if (!times) return;
		const Clock::time_point now = Clock::now();
		times->*part = std::chrono::duration<double, std::milli>(now - mark).count();
		mark = now;
	};
	books_.Save(key.lo, static_cast<std::int32_t>(key.hi), s);
	lap(&SaveTimes::books);
	if (!pools_) return SaveResult::Disabled;
	links_.Save(key.lo, s);
	lap(&SaveTimes::links);
	if (!traces_) OpenTraces();
	if (traces_) {
		const TraceLockGuard lock(memory_, build_->traceEngine);
		traces_->Save(key.lo);
	}
	lap(&SaveTimes::traces);
	const EvaLockGuard lock(memory_, build_->evaManager);
	const SaveResult pools = pools_->Save(key.lo);
	lap(&SaveTimes::pools);
	return pools;
}

bool BattleEffects::EmptyForReplay(const BattleSystem& system) {
	bool empty = true;
	system.ForEachObject([&](void* object) {
		if (!empty || !system.Is(object, system.Addresses().objects.vfxContainer)) return;
		const VfxContainerView view(object);
		empty = view.StackPlausible() && view.NextFree() == 0 && view.PendingCount() == 0 &&
		        view.ListSize(0) == 0 && view.ListSize(1) == 0;
	});
	return empty;
}

int BattleEffects::BeforeRestore(std::uint32_t frame) {
	const VfxBookkeepingRestore late = books_.KeepLateStamped(frame);
	booksTotal_ += late;
	return lateKept_ = late.lateKept;
}

RestoreResult BattleEffects::Restore(std::uint32_t frame) {
	reclaim_.Restored(frame);
	const VfxBookkeepingRestore books = books_.Restore(frame);
	booksTotal_ += books;
	if (!pools_) return RestoreResult::Disabled;
	const EvaLockGuard lock(memory_, build_->evaManager);
	const RestoreResult pools = pools_->Restore(frame);
	RestoreResult traces = RestoreResult::Disabled;
	if (traces_) {
		const TraceLockGuard traceLock(memory_, build_->traceEngine);
		traces = traces_->Restore(frame);
	}
	linksTotal_ += links_.Restore(frame, {pools == RestoreResult::Restored, traces == RestoreResult::Restored});
	return pools;
}

std::optional<StageEffect> BattleEffects::TakeStageEffect() {
	if (stageEffectsTaken_ == std::min<std::uint32_t>(stageEffectCount_, kStageEffectsReported)) return std::nullopt;
	return stageEffects_[stageEffectsTaken_++];
}

std::uint32_t BattleEffects::Reclaims() const {
	return reclaim_.Reclaims();
}

std::size_t BattleEffects::Held() const {
	return reclaim_.Held();
}

// A stage effect made or freed inside a frame a load may still go back before (design 8.c), counted for the lab. Its
// entries are the stage's (LiveOnlyEntries around the stage script that makes and frees it), which a restore keeps as they
// are (EffectState.hxx). (First in-game light, 2026-12-03: the stage made one at frame 96 of the intro; Training Stage
// makes or frees one right after every FIGHT, 75 a battle.)
void BattleEffects::OnStageEffect(StageEffectChange change) {
	const UpdateFrame* update = Driven();
	if (!update || !update->rewindable) return;
	if (stageEffectCount_ < kStageEffectsReported) stageEffects_[stageEffectCount_] = {change, update->frame, update->replaying};
	++stageEffectCount_;
}

// Live-only code that may make, tick or free the stage's effects, inside a simulated frame: its pool entries become the
// stage's (EffectState::BeginLiveOnly).
class BattleEffects::LiveOnlyEntries {
public:
	explicit LiveOnlyEntries(BattleEffects& effects) : effects_(effects.Driven() && effects.pools_ ? &effects : nullptr) {
		if (!effects_) return;
		const EvaLockGuard lock(effects_->memory_, effects_->build_->evaManager);
		effects_->pools_->BeginLiveOnly();
	}
	~LiveOnlyEntries() {
		if (!effects_) return;
		const EvaLockGuard lock(effects_->memory_, effects_->build_->evaManager);
		effects_->pools_->EndLiveOnly();
	}
	LiveOnlyEntries(const LiveOnlyEntries&) = delete;
	LiveOnlyEntries& operator=(const LiveOnlyEntries&) = delete;

private:
	BattleEffects* effects_;
};

// The game's reclaim, a task of the battle's job list. Inside a driven update (the game thread's) the alive getter answers
// for VfxReclaim while it runs, and first this container's kills a restore made owed for this update are made. Anywhere
// else it is the game's own; a reclaim inside an update on another thread would mean the job lists ran on workers (the
// scheduler's switch not cleared), which the lab's trace reports.
int __fastcall BattleEffects::ReclaimShim(void* container, void*) {
	BattleEffects& self = *s_owner;
	if (!self.Driven()) {
		if (self.trace_) self.trace_->Reclaim(self.inUpdate_, GetCurrentThreadId() == self.gameThread_);
		return reinterpret_cast<ReclaimFn>(self.reclaim_original_)(container);
	}
	const VfxContainer at = reinterpret_cast<VfxContainer>(container);
	VfxReclaimPass& pass = self.pass_;
	pass.Begin(at);
	const bool listed = VfxContainerView(container).ForEachListed([&](void* object) { pass.Add(reinterpret_cast<VfxObject>(object)); });
	if (!listed || pass.Overflowed()) {
		// Lists that do not walk as the container's: no candidate is held and no owed kill is made for this pass (the
		// getter answers the truth), and the pass is counted.
		pass.End();
		++self.passesUnheld_;
		return reinterpret_cast<ReclaimFn>(self.reclaim_original_)(container);
	}
	std::array<VfxIncarnation, kOwedKillsAtMost> owed;
	std::size_t owedCount = 0;
	self.reclaim_.TakeOwedKills(at, [&](VfxIncarnation object) {
		if (owedCount < owed.size()) owed[owedCount++] = object;
	});
	for (std::size_t i = 0; i < owedCount; ++i) self.reclaim_.CountOwedKill(self.RepeatKill(at, owed[i]));
	const int result = reinterpret_cast<ReclaimFn>(self.reclaim_original_)(container);
	pass.End();
	return result;
}

// An owed kill applies only to the incarnation the first play killed, dead and off the lists: the restore may have put
// it back on a list (born after the frame, spawned again by the replay, whose own reclaim handles it), or its slot may
// hold another life by now.
OwedKill BattleEffects::RepeatKill(VfxContainer container, VfxIncarnation owed) {
	void* object = reinterpret_cast<void*>(owed.object);
	if (pass_.Has(owed.object)) return OwedKill::Relisted;
	if (vfx_actor::SpawnId(object) != owed.spawnId || reinterpret_cast<AliveFn>(alive_original_)(object)) return OwedKill::Replaced;
	vfx_actor::Kill(object);
	switch (books_.GiveBack(container, owed.object)) {
	case VfxBookkeeping::GiveBackResult::Given: return OwedKill::Killed;
	case VfxBookkeeping::GiveBackResult::AlreadyFree: return OwedKill::KilledSlotFree;
	default: return OwedKill::KilledNotGiven;
	}
}

int __fastcall BattleEffects::AliveShim(void* actor, void*) {
	BattleEffects& self = *s_owner;
	const int alive = reinterpret_cast<AliveFn>(self.alive_original_)(actor);
	const bool gameThread = GetCurrentThreadId() == self.gameThread_;
	if (!gameThread || !self.pass_.Container()) {
		if (!alive && self.trace_)
			self.trace_->DeadOutsideReclaim(reinterpret_cast<std::uintptr_t>(_ReturnAddress()), self.inUpdate_, gameThread);
		return alive;
	}
	const VfxObject object = reinterpret_cast<VfxObject>(actor);
	if (!self.pass_.Has(object)) return alive; // the group pass, about an object off the lists: the truth, noted nowhere
	return self.reclaim_.Answer(self.pass_, VfxIncarnation{object, vfx_actor::SpawnId(actor)}, alive != 0) ? 1 : 0;
}

// A replayed frame skips the pure decor models (PresentationActors); every other actor updates as the game has it.
bool BattleEffects::Replaying() const {
	const UpdateFrame* update = Driven();
	return update && update->replaying;
}

// The stage's script (PresentationActors.hxx): on live frames only, as presentation. A replayed update neither runs it
// nor posts it a signal: the signals the first play posted after the script's turn are still queued for the next live
// frame (the queue is in no memento), and the replay would post them a second time.
int __fastcall BattleEffects::FieldUpdateShim(void* field, void*) {
	BattleEffects& self = *s_owner;
	if (self.Replaying()) return 0;
	const PresentationScope presentation;
	const LiveOnlyEntries stage(self);
	return reinterpret_cast<FieldUpdateFn>(self.fieldUpdate_)(field);
}

int __fastcall BattleEffects::FieldSignalShim(void* field, void*, void* signal) {
	BattleEffects& self = *s_owner;
	if (self.Replaying()) return 0;
	if (self.signalWatch_) self.signalWatch_->Posted(StagePost::Signal, signal);
	const LiveOnlyEntries stage(self);
	return reinterpret_cast<FieldPostFn>(self.fieldSignal_)(field, signal);
}

int __fastcall BattleEffects::FieldMessageShim(void* field, void*, void* message) {
	BattleEffects& self = *s_owner;
	if (self.Replaying()) return 0;
	if (self.signalWatch_) self.signalWatch_->Posted(StagePost::Message, message);
	const PresentationScope presentation;
	const LiveOnlyEntries stage(self);
	return reinterpret_cast<FieldPostFn>(self.fieldMessage_)(field, message);
}

int __fastcall BattleEffects::ActorUpdateShim(void* actor, void*, float dt) {
	BattleEffects& self = *s_owner;
	const auto update = reinterpret_cast<ActorUpdateFn>(self.actorUpdate_);
	if (!self.Driven()) return update(actor, dt);
	GameAddress vftable;
	std::memcpy(&vftable, actor, sizeof vftable);
	if (RoleOf(vftable, *self.build_) == ResimRole::Simulate) return update(actor, dt);
	if (self.Replaying()) return 0;
	const PresentationScope presentation;
	// The decor models touch no effect: only the stage's script and its effect actors are watched for pool entries.
	if (vftable == self.build_->decorActorVftable) return update(actor, dt);
	const LiveOnlyEntries stage(self);
	return update(actor, dt);
}

} // namespace sfxt::game
