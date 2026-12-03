#include "lab/LabProbe.hxx"

#include <chrono>

#include "game/battle/VfxCensus.hxx"

namespace sfxt::lab {
namespace {

constexpr unsigned kDanglingLinesAtMost = 20;

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

LabProbe::LabProbe(battle::GameBattle& game, game::BattleEffects& effects, LabClock& clock, netplay::LogSink log, bool x1)
	: game_(game), effects_(effects), clock_(clock), log_(std::move(log)), x1_(x1) {}

void LabProbe::Begin(void* system, const game::BattleAddresses& addresses) {
	system_ = system;
	addresses_ = &addresses;
	liveFrame_ = false;
	liveKeys_ = {};
	danglingLogged_ = 0;
	unreadableLogged_ = false;
}

bool LabProbe::Save(int slot, int frame) {
	const auto start = std::chrono::steady_clock::now();
	const bool saved = game_.Save(slot, frame);
	clock_.Save(MsSince(start));
	if (!saved) return false;
	if (record_) record_->Saved(slot, frame);
	const game::FrameKey key = game_.SavedKey(slot);
	if (liveFrame_) liveKeys_ = {liveKeys_[1], key};
	liveFrame_ = false;
	if (x1_) {
		const game::VfxCensus c = game::CountVfx(View(), static_cast<std::int32_t>(key.hi));
		netplay::Logf(log_, "x1: save %d key {%u,%d} vfx %d stamped-after %d pending %d%s", frame, key.lo,
		              static_cast<std::int32_t>(key.hi), c.listed, c.above, c.pending, c.readable ? "" : " (a list did not walk)");
	}
	return true;
}

bool LabProbe::Load(int slot) {
	const int before = x1_ ? game::CountVfx(View(), 0).listed : 0;
	const auto start = std::chrono::steady_clock::now();
	const bool loaded = game_.Load(slot);
	clock_.Load(MsSince(start));
	if (!loaded || !x1_) return loaded;
	const game::FrameKey key = game_.SavedKey(slot);
	const game::VfxCensus after = game::CountVfx(View(), static_cast<std::int32_t>(key.hi));
	netplay::Logf(log_, "x1: restore %u killed %d kept %d dangling %d", key.lo, before - after.listed, after.listed, after.above);
	if (after.above > 0 && danglingLogged_++ < kDanglingLinesAtMost)
		netplay::Logf(log_, "x1: DANGLING: %d live Vfx objects born after the restored frame %u (hi %d)", after.above, key.lo,
		              static_cast<std::int32_t>(key.hi));
	if (!after.readable && !unreadableLogged_) {
		unreadableLogged_ = true;
		netplay::Logf(log_, "x1: a Vfx container's live list did not walk as a std::list: the census is partial");
	}
	return true;
}

void LabProbe::Advance(const netplay::FrameInputs& inputs, netplay::FramePass pass) {
	liveFrame_ = pass == netplay::FramePass::Live;
	const game::BattleEffects::Trace before = effects_.Traced();
	if (record_) record_->Fed(inputs);
	game_.Advance(inputs, pass);
	const game::BattleEffects::Trace after = effects_.Traced();
	if (x1_ && !(after == before))
		netplay::Logf(log_, "x1: %s update: %u reclaimed through the hold, %u container reclaims outside a frame, %u dead objects "
		              "answered outside a reclaim; %zu deaths held", liveFrame_ ? "a live" : "a replayed", after.reclaims - before.reclaims,
		              after.reclaimsOutsideFrames - before.reclaimsOutsideFrames,
		              after.deadOutsideReclaims - before.deadOutsideReclaims, effects_.Held());
}

} // namespace sfxt::lab
