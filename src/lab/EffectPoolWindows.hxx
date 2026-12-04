#pragma once

// lab/EffectPoolWindows (for lab/PresentProbe): the live Eva effects at each first play's save, every 15 s and per
// battle ("present: effects"): live now, peak, mean, saves at 250+ of the pool's 256 (a full pool refuses new sparks),
// and the rollbacks of the window. Game thread only.

#include <algorithm>
#include <cstdint>

#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

class EffectPoolWindows {
public:
	void Begin() { window_ = battle_ = {}; }

	// A first play's save with `live` effects; `rollbacks` so far in the battle.
	void Note(std::uint32_t live, unsigned rollbacks, const netplay::LogSink& log) {
		live_ = live;
		for (Window* w : {&window_, &battle_}) {
			++w->saves;
			w->sum += live;
			w->peak = std::max(w->peak, static_cast<unsigned>(live));
			w->nearFull += live >= kNearFull;
		}
		if (window_.saves < kWindowFrames) return;
		Log(log, "15 s", window_, rollbacks);
		window_ = {};
		window_.rollbacksAtStart = rollbacks;
	}

	void LogBattle(const netplay::LogSink& log, unsigned rollbacks) const { Log(log, "battle", battle_, rollbacks); }

private:
	struct Window {
		unsigned saves = 0, nearFull = 0, peak = 0, rollbacksAtStart = 0;
		double sum = 0;
	};
	static constexpr unsigned kWindowFrames = 900;
	static constexpr unsigned kNearFull = 250;

	void Log(const netplay::LogSink& log, const char* when, const Window& w, unsigned rollbacks) const {
		netplay::Logf(log, "present: effects %s: live now %u, peak %u, mean %.1f, saves at %u+ %u of %u; rollbacks %u", when,
		              static_cast<unsigned>(live_), w.peak, w.saves ? w.sum / w.saves : 0.0, kNearFull, w.nearFull, w.saves,
		              rollbacks - w.rollbacksAtStart);
	}

	Window window_, battle_;
	std::uint32_t live_ = 0;
};

} // namespace sfxt::lab
