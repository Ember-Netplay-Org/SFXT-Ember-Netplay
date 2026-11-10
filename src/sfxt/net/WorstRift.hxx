// Time sync with several remote machines (SFXT_ONLINE.md reuse map, EMBER_PORT pacing row): Ember's PacingController
// takes one frame-advantage pair per tick, so with 2-3 remote handles it is fed the pair with the largest rift, the
// peer this machine runs furthest ahead of. Slowing for that one keeps every peer's inputs in reach; when this machine
// is behind everyone, the largest rift is the smallest catch-up, which runs ahead of no one.
// The pairs come from ggpo_get_network_stats(handle).timesync.{local,remote}_frames_behind over the remote fighter
// handles (spectators are not paced on). When the set of handles changes (a member left mid-battle) the pacer's
// average was built partly on a link that is gone, so the tracker asks the caller to Reset it before the next sample.
// Header-only, no Windows or game includes.
#pragma once

#include <algorithm>
#include <optional>
#include <vector>

namespace sfxt::net {

struct RiftSample {
	int handle = -1;
	double localFramesBehind = 0.0;
	double remoteFramesBehind = 0.0;
};

// How far this machine runs ahead of that peer, in frames: PacingController::OnRiftSample's own measure (each side
// reports how far it is behind the other, so half the difference is the advantage).
constexpr double RiftFrames(const RiftSample& s) { return (s.remoteFramesBehind - s.localFramesBehind) * 0.5; }

// The sample with the largest rift; the first one on a tie, so the choice is stable. nullopt with no samples.
inline std::optional<RiftSample> WorstRift(const std::vector<RiftSample>& samples) {
	std::optional<RiftSample> worst;
	for (const RiftSample& s : samples)
		if (!worst || RiftFrames(s) > RiftFrames(*worst)) worst = s;
	return worst;
}

class WorstRiftTracker {
public:
	struct Step {
		bool resetPacer = false;         // call PacingController::Reset() before feeding the sample
		std::optional<RiftSample> worst; // feed this to OnRiftSample; nullopt: no sample this tick
	};

	// liveHandles: the remote fighter handles still connected; samples: this tick's stats for those that answered (a
	// handle whose stats failed this tick is left out without counting as a change). Samples for handles not live are
	// ignored.
	Step Update(std::vector<int> liveHandles, const std::vector<RiftSample>& samples) {
		std::sort(liveHandles.begin(), liveHandles.end());
		liveHandles.erase(std::unique(liveHandles.begin(), liveHandles.end()), liveHandles.end());
		Step step;
		step.resetPacer = started_ && liveHandles != live_;
		started_ = true;
		live_ = std::move(liveHandles);
		std::vector<RiftSample> usable;
		for (const RiftSample& s : samples)
			if (std::binary_search(live_.begin(), live_.end(), s.handle)) usable.push_back(s);
		step.worst = WorstRift(usable);
		return step;
	}

	// A new session: the first Update after it does not count as a change.
	void Reset() {
		started_ = false;
		live_.clear();
	}

private:
	bool started_ = false;
	std::vector<int> live_;
};

} // namespace sfxt::net
