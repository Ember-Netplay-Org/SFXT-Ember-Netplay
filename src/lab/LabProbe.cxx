#include "lab/LabProbe.hxx"

#include "lab/TeamWatch.hxx"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "game/battle/EvaOwners.hxx"
#include "game/battle/VfxCensus.hxx"
#include "game/battle/VfxContainer.hxx"

namespace sfxt::lab {
namespace {

constexpr unsigned kDanglingLinesAtMost = 20, kOwnerLinesAtMost = 20;

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

void VfxTraceLog::DeadOutsideReclaim(std::uintptr_t returnAddress, bool inUpdate, bool gameThread) {
	const std::lock_guard<std::mutex> held(lock_);
	++counts_.deadOutsideReclaims;
	const Caller caller{returnAddress, inUpdate, gameThread};
	for (std::size_t i = 0; i < callerCount_; ++i) {
		const Caller& c = callers_[i];
		if (c.returnAddress == returnAddress && c.inUpdate == inUpdate && c.gameThread == gameThread) return;
	}
	if (callerCount_ < callers_.size()) callers_[callerCount_++] = caller;
}

void VfxTraceLog::Reclaim(bool inUpdate, bool gameThread) {
	const std::lock_guard<std::mutex> held(lock_);
	if (!inUpdate) ++counts_.reclaimsOutsideFrames;
	else if (!gameThread) ++counts_.reclaimsOffThread;
}

VfxTraceLog::Counts VfxTraceLog::Read() const {
	const std::lock_guard<std::mutex> held(lock_);
	return counts_;
}

std::vector<VfxTraceLog::Caller> VfxTraceLog::TakeNewCallers() {
	const std::lock_guard<std::mutex> held(lock_);
	std::vector<Caller> fresh(callers_.begin() + static_cast<std::ptrdiff_t>(callersTaken_),
	                          callers_.begin() + static_cast<std::ptrdiff_t>(callerCount_));
	callersTaken_ = callerCount_;
	return fresh;
}

LabProbe::LabProbe(battle::GameBattle& game, game::BattleEffects& effects, LabClock& clock, netplay::LogSink log, bool x1)
	: game_(game), effects_(effects), clock_(clock), log_(std::move(log)), x1_(x1) {
	if (x1_) effects_.SetTrace(&trace_);
}

LabProbe::~LabProbe() {
	effects_.SetTrace(nullptr);
}

void LabProbe::LogEffectsTrace(int frame) {
	if (!x1_) return;
	const VfxTraceLog::Counts counts = trace_.Read();
	const std::uint32_t reclaims = effects_.Reclaims();
	if (counts == traceLogged_ && reclaims == reclaimsLogged_) return;
	traceLogged_ = counts;
	reclaimsLogged_ = reclaims;
	netplay::Logf(log_, "x1: effects trace at frame %d: reclaimed through the hold %u, container reclaims outside a frame %u, "
	              "dead answered outside a reclaim %u, reclaims off the update's thread %u", frame, reclaims,
	              counts.reclaimsOutsideFrames, counts.deadOutsideReclaims, counts.reclaimsOffThread);
	for (const VfxTraceLog::Caller& c : trace_.TakeNewCallers()) {
		netplay::Logf(log_, "x1: dead answered outside a reclaim, called from %08X (%s, %s)",
		              static_cast<unsigned>(c.returnAddress - reinterpret_cast<std::uintptr_t>(game::MainImage()) + game::kPreferredBase),
		              c.inUpdate ? "inside a simulated update" : "outside any update", c.gameThread ? "game thread" : "another thread");
	}
}

void LabProbe::Begin(void* system, const game::BattleAddresses& addresses) {
	system_ = system;
	addresses_ = &addresses;
	liveFrame_ = false;
	liveKeys_ = {};
	danglingLogged_ = 0;
	unreadableLogged_ = false;
	unbalanced_ = {};
	replay_.Begin();
	owners_ = {};
	if (effectTrace_) effectTrace_->Reset();
}

void LabProbe::AuditOwners(const char* when, int frame) {
	const game::EvaOwnership audit = game::AuditEvaOwners(
		View(), reinterpret_cast<std::uintptr_t>(game::Resolve(addresses_->effects.manager.va, game::MainImage())), effects_.Pools());
	++owners_.audits;
	owners_.orphans = std::max(owners_.orphans, audit.orphans);
	owners_.shared = std::max(owners_.shared, audit.shared);
	owners_.dangling = std::max(owners_.dangling, audit.dangling);
	owners_.live = std::max(owners_.live, audit.live);
	if (audit.Clean()) return;
	++owners_.unclean;
	if (owners_.logged++ < kOwnerLinesAtMost)
		netplay::Logf(log_, "eva: %s %d: live %d, owners %d (stage %d of %d actors, %d held as the stage's), orphans %d, shared %d, dangling %d%s",
		              when, frame, audit.live, audit.owners, audit.stageOwners, audit.stageActors, audit.stageHeld, audit.orphans, audit.shared,
		              audit.dangling,
		              audit.readable ? "" : " (a list did not walk: partial)");
}

std::string LabProbe::EffectsLine(int frame) {
	const game::EvaOwnership now = game::AuditEvaOwners(
		View(), reinterpret_cast<std::uintptr_t>(game::Resolve(addresses_->effects.manager.va, game::MainImage())), effects_.Pools());
	owners_.live = std::max(owners_.live, now.live);
	EffectTrace::Counts c;
	if (effectTrace_) {
		c = effectTrace_->Read();
		effectTrace_->Reset();
	}
	char line[320];
	std::snprintf(line, sizeof line,
	              "effects: frame %d live %d (peak %d, the stage's %d) orphans %d held %zu; since the last line: spawns %u (refused %u), "
	              "creations %u (refused %u), kills %u, destroyed %u",
	              frame, now.live, owners_.live, now.stageHeld, now.orphans, effects_.Held(), c.spawns, c.spawnsRefused, c.creations,
	              c.creationsRefused, c.kills, c.destroyed);
	return line;
}

std::string LabProbe::OwnersLine() {
	if (system_) AuditOwners("battle end", -1);
	char line[256];
	std::snprintf(line, sizeof line, "eva: orphans %d shared %d dangling %d (the worst of %u audits after replays and at the end; %u unclean), live peak %d",
	              owners_.orphans, owners_.shared, owners_.dangling, owners_.audits, owners_.unclean, owners_.live);
	return x1_ ? std::string(line) + "; " + replay_.Line() : std::string(line);
}

bool LabProbe::Save(int slot, int frame) {
	const auto start = std::chrono::steady_clock::now();
	const bool saved = game_.Save(slot, frame);
	clock_.Save(MsSince(start));
	if (!saved) return false;
	lastSaved_ = frame;
	if (record_) record_->Saved(slot, frame);
	const game::FrameKey key = game_.SavedKey(slot);
	if (liveFrame_) liveKeys_ = {liveKeys_[1], key};
	liveFrame_ = false;
	if (x1_) {
		const game::VfxCensus c = game::CountVfx(View(), static_cast<std::int32_t>(key.hi));
		netplay::Logf(log_, "x1: save %d key {%u,%d} vfx %d stamped-after %d pending %d%s", frame, key.lo,
		              static_cast<std::int32_t>(key.hi), c.listed, c.above, c.pending, c.readable ? "" : " (a list did not walk)");
		if (!afterLoad_) CheckStacks("save", frame);
		replay_.Saved(frame, key, View(), effects_);
		for (const VectorFinding& v : vectors_.NewFindings(View(), key))
			netplay::Logf(log_, "x1: vector at save %d: %s %08X +0x%X {%08X, %08X, %08X}: %s (%zu bytes readable)", frame, v.className,
			              static_cast<unsigned>(v.object), v.offset, v.first, v.last, v.end, Describe(v.fault), v.readable);
	}
	return true;
}

bool LabProbe::Load(int slot) {
	const int before = x1_ ? game::CountVfx(View(), 0).listed : 0;
	if (effectTrace_) effectTrace_->Update(static_cast<int>(game_.SavedKey(slot).lo), false);
	if (arenaWatch_) arenaWatch_->Before(View(), static_cast<int>(game_.SavedKey(slot).lo), "restore");
	const auto start = std::chrono::steady_clock::now();
	const bool loaded = game_.Load(slot);
	clock_.Load(MsSince(start));
	if (arenaWatch_) arenaWatch_->After(View());
	afterLoad_ = loaded;
	rolledBack_ |= loaded;
	if (!loaded || !x1_) return loaded;
	const game::FrameKey key = game_.SavedKey(slot);
	const game::VfxCensus after = game::CountVfx(View(), static_cast<std::int32_t>(key.hi));
	// The saved frame's own objects stamped with the next update's clock carry their stamp again (VfxBookkeeping).
	const int dangling = after.above - effects_.LateKept();
	netplay::Logf(log_, "x1: restore %u killed %d kept %d dangling %d late-stamped %d", key.lo, before - after.listed, after.listed,
	              dangling, effects_.LateKept());
	if (dangling > 0 && danglingLogged_++ < kDanglingLinesAtMost)
		netplay::Logf(log_, "x1: DANGLING: %d live Vfx objects born after the restored frame %u (hi %d)", dangling, key.lo,
		              static_cast<std::int32_t>(key.hi));
	if (!after.readable && !unreadableLogged_) {
		unreadableLogged_ = true;
		netplay::Logf(log_, "x1: a Vfx container's live list did not walk as a std::list: the census is partial");
	}
	return true;
}

// Every container's slots at a save after an update (game::AccountStack): each one free once, listed or pending. Not
// right after a load: an object a restore brought back to before its reclaim is neither until the replay of that
// reclaim gives it back (VfxReclaim's owed kill). A container is logged when it first goes out of balance and when it
// comes back, so the first line names the update that gave a slot back twice (or lost one).
void LabProbe::CheckStacks(const char* when, int frame) {
	std::size_t index = 0;
	View().ForEachObject([&](void* object) {
		if (!View().Is(object, addresses_->objects.vfxContainer) || index >= unbalanced_.size()) return;
		const game::VfxStackAccount a = game::AccountStack(game::VfxContainerView(object));
		const bool unbalanced = !a.Balanced();
		if (unbalanced != unbalanced_[index])
			netplay::Logf(log_, "x1: %s %d: Vfx container #%zu %s: next free %d of %d, free %d (twice %d, listed %d), listed %d, pending %d%s",
			              when, frame, index, unbalanced ? "OUT OF BALANCE" : "balanced again", a.nextFree, a.capacity, a.free,
			              a.duplicateFree, a.listedFree, a.listed, a.pending, a.readable ? "" : " (not readable)");
		unbalanced_[index++] = unbalanced;
	});
}

void LabProbe::Advance(const netplay::FrameInputs& inputs, const netplay::FramePrompts& prompts, netplay::FramePass pass) {
	liveFrame_ = pass == netplay::FramePass::Live;
	afterLoad_ = false;
	const VfxTraceLog::Counts before = trace_.Read();
	const std::uint32_t reclaimsBefore = effects_.Reclaims();
	if (record_) record_->Fed(inputs);
	if (effectTrace_) effectTrace_->Update(lastSaved_, liveFrame_);
	if (arenaWatch_) arenaWatch_->Before(View(), lastSaved_, liveFrame_ ? "play" : "replay");
	if (gaugeFull_) TeamWatch::FillGauges(View());
	game_.Advance(inputs, prompts, pass);
	if (arenaWatch_) arenaWatch_->After(View());
	// The orphan audit after the live update that ends a rollback: the state the player sees. (Audited right after the
	// restore, MSR/0 12-04, one audit in eight found effects no owner held, up to 12, and
	// the periodic lines between rollbacks found none.)
	if (liveFrame_ && rolledBack_) {
		rolledBack_ = false;
		AuditOwners("after the replay of", lastSaved_);
	}
	const VfxTraceLog::Counts after = trace_.Read();
	const std::uint32_t reclaimsAfter = effects_.Reclaims();
	if (x1_ && (!(after == before) || reclaimsAfter != reclaimsBefore))
		netplay::Logf(log_, "x1: %s update: %u reclaimed through the hold, %u dead objects answered outside a reclaim; %zu deaths held",
		              liveFrame_ ? "a live" : "a replayed", reclaimsAfter - reclaimsBefore,
		              after.deadOutsideReclaims - before.deadOutsideReclaims, effects_.Held());
}

} // namespace sfxt::lab
