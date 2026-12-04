#pragma once

// lab/ReplayAudit: what a frame's replay must reproduce that the hash does not cover, compared between the two saves the
// synctest makes of every frame (after its first play and after its replay):
//   - the Eva pools (EffectState::SavedDigest): the effects' own timeline, in no hash;
//   - each fighter's pose (its memento's +0x130..+0x1A30, which the hash masks as render state): what the player sees
//     of the fighters. A pose that differs after a replay is a picture that jumps at every rollback;
//   - the render camera: View::Director's memento (its +0x70 view matrix and +0xB0 projection block, which its update
//     copies from the camera actor and the hash masks as render state). A camera that differs after a replay is a
//     picture that snaps at every rollback.
// Each kind's first differences are logged, and all are counted for the battle's end line. Lab only (x1).

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattleObjects.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

class ReplayAudit {
public:
	explicit ReplayAudit(netplay::LogSink log) : log_(std::move(log)) {}
	void Begin() { saves_ = {}, poolDiffers_ = countDiffers_ = poseDiffers_ = cameraDiffers_ = 0, cameraLargest_ = 0, peakEffects_ = fullFrames_ = 0, effectSum_ = 0, savesCounted_ = 0; }
	// Right after the save of `frame` under `key`.
	void Saved(int frame, game::FrameKey key, const game::BattleSystem& s, const game::BattleEffects& effects);
	std::string Line() const;

private:
	static constexpr std::size_t kFighters = 4;
	struct Save {
		int frame = -1;
		std::optional<game::EffectState::Digest> pools;
		std::array<std::vector<float>, kFighters> poses; // each fighter's pose words
		std::vector<float> camera;                       // View::Director's view and projection words
	};
	netplay::LogSink log_;
	// The last saves, by frame: a check up to the synctest's deepest (8) saves at most 2 * 8 + 1 frames before it compares.
	std::array<Save, 2 * game::kRollbackWindowFrames> saves_{};
	unsigned poolDiffers_ = 0, countDiffers_ = 0, poseDiffers_ = 0, cameraDiffers_ = 0;
	float cameraLargest_ = 0;
	// The effect pool's use over the battle's saves: its peak, the saves at 250 of 256 or more, the mean.
	std::uint32_t peakEffects_ = 0, fullFrames_ = 0, savesCounted_ = 0;
	std::uint64_t effectSum_ = 0;
};

} // namespace sfxt::lab
