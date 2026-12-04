#pragma once

// lab/PresentLook (for lab/PresentProbe): what a frame's save left as far as the player can see it, and how a
// rollback's replay corrected the frame the player saw. A look holds each fighter's position (actor +0x60) and memento,
// the view director's memento (the camera), the time director's (the timer), the state's spawn clock and the live Eva
// effects. CorrectionTally compares a frame's first play with the same frame after the replay: one text per correction
// for the probe's "rollback:" line, and the battle's counts by kind. Game thread only.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "game/battle/MementoStore.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

// The objects a correction is measured on: the fighters in map order, the camera, the timer.
enum LookPart : std::size_t { kFighter0, kFighter1, kFighter2, kFighter3, kCamera, kTimer, kLookParts };

struct PartLook {
	bool seen = false;
	std::array<float, 3> position{};
	std::vector<std::uint8_t> memento;
};

struct Look {
	int frame = -1;
	int clock = -1;
	std::uint32_t evaLive = 0;
	std::array<PartLook, kLookParts> parts;
};

// The look of the state just saved under `key` as frame `frame`, with `evaLive` live Eva effects; `look` is reused.
void ReadLook(const game::BattleSystem& s, game::FrameKey key, int frame, std::uint32_t evaLive, Look& look);

class CorrectionTally {
public:
	void Reset() { counts_ = {}; }
	// The frame the player saw (its first play, `was`) against the same frame after the replay (`now`): the parts that
	// changed, for the rollback's line.
	std::string Compare(const Look& was, const Look& now);
	// The battle's line: "present: corrections: ...".
	void LogBattle(const netplay::LogSink& log, int orphansMost) const;

private:
	struct Counts {
		unsigned compared = 0, fighterMoved = 0, poseChanged = 0, cameraChanged = 0, timerChanged = 0;
		unsigned evaDiffers = 0, evaMore = 0, evaFewer = 0;
		float fighterLargest = 0, poseLargest = 0, cameraLargest = 0;
	};
	Counts counts_;
};

} // namespace sfxt::lab
