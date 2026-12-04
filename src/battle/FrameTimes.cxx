#include "battle/FrameTimes.hxx"

#include <algorithm>
#include <cstdio>
#include <string>

namespace sfxt::battle {

namespace {

constexpr double kPartShownMs = 0.1;
constexpr std::size_t kFramesReserved = 1u << 15; // a 99 s round of three is about 25,000 frames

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

FrameTimes::Depths FrameTimes::ReadDepths() {
	Depths depths{};
	for (std::size_t i = 0; i < depths.size(); ++i) depths[i] = sf4e::diag::G().resimBurstBuckets[i];
	return depths;
}

void FrameTimes::Begin() {
	parts_ = {};
	stepMs_ = pollMs_ = 0;
	frames_ = hitches_ = outsideHitches_ = 0;
	worstWorkMs_ = 0;
	battleMs_.clear();
	battleMs_.reserve(kFramesReserved);
	ggpoAtStart_ = ReadGgpo();
	depthsAtStart_ = ReadDepths();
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
	battleMs_.push_back(static_cast<float>(battleMs));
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

void FrameTimes::LogBattle() {
	const auto at = [&](double share) -> double {
		if (battleMs_.empty()) return 0;
		const auto nth = battleMs_.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(battleMs_.size() - 1));
		std::nth_element(battleMs_.begin(), nth, battleMs_.end());
		return *nth;
	};
	const double p50 = at(0.5), p99 = at(0.99), max = at(1.0);
	const Depths now = ReadDepths();
	const auto d = [&](std::size_t i) { return static_cast<unsigned>(now[i] - depthsAtStart_[i]); };
	netplay::Logf(log_,
	              "times: battle: %u frames, %u hitches (%u outside the battle's work), battle work p50 %.1f, p99 %.1f, max %.1f ms; "
	              "worst work %.1f ms; rollback depths 1:%u 2:%u 3:%u 4:%u 5-6:%u 7-8:%u 9-12:%u 13+:%u",
	              frames_, hitches_, outsideHitches_, p50, p99, max, worstWorkMs_, d(0), d(1), d(2), d(3), d(4), d(5), d(6), d(7));
}

} // namespace sfxt::battle
