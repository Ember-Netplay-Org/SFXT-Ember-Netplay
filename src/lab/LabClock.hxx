#pragma once

// lab/LabClock: where a lab battle's time goes (docs/design/EMBER_ROLLBACK_CORE.md section 2.2's budget, open question
// X12). GameBattle times every step of a save, a load and a frame (battle::StepClock); the lab adds the outer frame, the
// whole save and the whole load. Every kWindow outer frames it gives a line of medians and maxima, and at the battle's
// end one over the whole battle, the R2 acceptance numbers: save median <= 0.15 ms, load median <= 0.25 ms, no frame over
// the hitch threshold (12 ms) at depth 8. A frame over the threshold is named with its parts by the caller (Parts()).
// Storage is reserved up front; a battle longer than kMaxSamples frames keeps its first kMaxSamples. Game thread only.

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "battle/GameBattle.hxx"

namespace sfxt::lab {

class LabClock final : public battle::StepClock {
public:
	static constexpr int kWindow = 600;
	static constexpr std::size_t kMaxSamples = 400000;
	static constexpr std::size_t kSteps = static_cast<std::size_t>(battle::BattleStep::AfterFrame) + 1;

	LabClock();

	void Timed(battle::BattleStep step, double ms) override;
	void Save(double ms);
	void Load(double ms);
	// One outer frame ended: its time. True when a window is complete (WindowLine then reports and clears it).
	bool Frame(double ms);

	// This frame's parts so far (summed per step), for a hitch line; cleared by Frame.
	std::string Parts() const;
	std::string WindowLine();
	std::string BattleLine() const;
	void Reset();

private:
	// Samples of one quantity: this window's and the battle's, each up to its limit (0: not kept).
	struct Series {
		std::size_t windowMax = 0, battleMax = 0;
		std::vector<float> window, battle;
		void Limit(std::size_t windowLimit, std::size_t battleLimit);
		void Add(double ms);
		void Clear();
	};
	static std::string Summary(const char* name, std::vector<float> samples);

	Series frames_, saves_, loads_;
	Series framesNoHash_; // each outer frame less its Local hashes (the lab's alone: netplay hashes every 30th in Peers)
	std::array<Series, kSteps> steps_;
	std::array<double, kSteps> thisFrame_{};
	int windowFrames_ = 0;
};

} // namespace sfxt::lab
