#include "battle/FrameTimes.hxx"

#include <algorithm>
#include <cstdio>
#include <string>

namespace sfxt::battle {

namespace {

constexpr double kPartShownMs = 0.1;

std::size_t Index(BattleStep step) {
	return static_cast<std::size_t>(step);
}

double SaveMs(const std::array<double, FrameTimes::kSteps>& ms) {
	double sum = 0;
	for (BattleStep s : {BattleStep::Mementos, BattleStep::Rings, BattleStep::Extras, BattleStep::Flow, BattleStep::Stream,
	                     BattleStep::Sound, BattleStep::Hud, BattleStep::Effects})
		sum += ms[Index(s)];
	return sum;
}

} // namespace

FrameTimes::FrameTimes(netplay::LogSink log) : log_(std::move(log)) {
	sf4e::diag::SetEnabled(true);
}

FrameTimes::Ggpo FrameTimes::ReadGgpo() {
	namespace diag = sf4e::diag;
	const auto total = [](diag::TimedOp op) { return diag::G().ops[op].totalMs; };
	return {total(diag::OP_GGPO_IDLE_PRE_SIM) + total(diag::OP_GGPO_IDLE), total(diag::OP_ADD_LOCAL_INPUT),
	        total(diag::OP_SYNC_INPUT), total(diag::OP_ADVANCE_FRAME_API), total(diag::OP_SAVE_TOTAL),
	        total(diag::OP_LOAD_TOTAL), total(diag::OP_ROLLBACK_CALLBACK)};
}

void FrameTimes::Begin() {
	parts_ = {};
	stepMs_ = pollMs_ = 0;
	frames_ = hitches_ = outsideHitches_ = 0;
	worstWorkMs_ = worstBattleMs_ = 0;
	ggpoAtStart_ = ReadGgpo();
}

void FrameTimes::Timed(BattleStep step, double ms) {
	Part& part = parts_[Index(step)];
	part.ms += ms;
	++part.count;
}

void FrameTimes::FrameWorked(int frame, double periodMs, double workMs) {
	++frames_;
	const double battleMs = stepMs_ + pollMs_;
	worstWorkMs_ = (std::max)(worstWorkMs_, workMs);
	worstBattleMs_ = (std::max)(worstBattleMs_, battleMs);
	const bool battleHitch = battleMs > kBudgetMs;
	const bool late = workMs > periodMs + kOverPeriodMs;
	if (battleHitch || late) {
		++hitches_;
		if (!battleHitch) ++outsideHitches_;
		if (hitches_ <= kHitchLines) {
			std::array<double, kSteps> ms{};
			for (std::size_t i = 0; i < kSteps; ++i) ms[i] = parts_[i].ms;
			const Part& load = parts_[Index(BattleStep::Hold)];
			const Part& save = parts_[Index(BattleStep::Mementos)];
			const Part& update = parts_[Index(BattleStep::Update)];
			const Part& hash = parts_[Index(BattleStep::Hash)];
			double loadMs = 0;
			for (std::size_t i = Index(BattleStep::Hold); i <= Index(BattleStep::RestoreEffects); ++i) loadMs += ms[i];
			std::string named;
			for (std::size_t i = 0; i < kSteps; ++i) {
				if (ms[i] < kPartShownMs) continue;
				char part[64];
				std::snprintf(part, sizeof part, "%s%s %.1f", named.empty() ? "" : ", ", Name(static_cast<BattleStep>(i)), ms[i]);
				named += part;
			}
			const Ggpo now = ReadGgpo(), &was = ggpoAtStart_;
			netplay::Logf(log_,
			              "hitch: frame %d: work %.1f ms (step %.1f, poll %.1f, outside the battle %.1f); update %ux %.1f, save %ux %.1f, "
			              "load %ux %.1f, hash %ux %.1f; %s; ggpo: idle %.1f, add %.1f, sync %.1f, advance %.1f (save %.1f, load %.1f, "
			              "replay %.1f)",
			              frame, workMs, stepMs_, pollMs_, (std::max)(0.0, workMs - battleMs), update.count, update.ms, save.count,
			              SaveMs(ms), load.count, loadMs, hash.count, hash.ms, named.c_str(), now.idle - was.idle, now.add - was.add,
			              now.sync - was.sync, now.advance - was.advance, now.save - was.save, now.load - was.load,
			              now.replay - was.replay);
		}
	}
	ggpoAtStart_ = ReadGgpo();
	parts_ = {};
	stepMs_ = pollMs_ = 0;
}

void FrameTimes::LogBattle() const {
	netplay::Logf(log_, "times: battle: %u frames, %u hitches (%u outside the battle's work), worst work %.1f ms, worst battle work %.1f ms",
	              frames_, hitches_, outsideHitches_, worstWorkMs_, worstBattleMs_);
}

} // namespace sfxt::battle
