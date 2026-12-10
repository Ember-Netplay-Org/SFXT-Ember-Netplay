#pragma once

// The latest checkpoints' saves as the peers' hash read them, bytes and all (SaveImage with its bytes kept), so a desync
// report can carry the hashed bytes of the parts whose sums differ (ember/SfxtDesyncReporter). Two machines' reports of
// one checkpoint then pair word by word (tools/desyncpair.py). A checkpoint's save is gone from the engine's rings long
// before the other machine's hash arrives, so GameBattle hands every checkpoint hash (HashCheckpoint) this sink.
//
// A checkpoint frame saved again by a rollback replaces its own image; a new checkpoint takes the oldest one. kImages
// covers the checkpoints not yet confirmed (netplay::CheckpointLog::kPending) and the four before them: two seconds
// at the 30-frame cadence for the other machine's hash to arrive. Past that the report says the bytes are gone.
//
// Fixed storage, reserved at Prepare (each image's byte room, kByteRoom): nothing allocates per checkpoint. A copy of
// every hashed byte per checkpoint save, once every 30 frames. Game thread only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "battle/BattleImages.hxx"

namespace sfxt::battle {

class CheckpointImages {
public:
	static constexpr std::size_t kImages = 6;
	// A peers' save is well under 1 MiB (SaveImage::kMaxBytes holds the largest of either scope); past the room a part
	// and the ones after it keep no bytes, and the report says so.
	static constexpr std::size_t kByteRoom = std::size_t{2} << 20;

	CheckpointImages(const game::GameplayHash& hash, const void* image);

	// Room for every image, all forgotten: a new session's battle.
	void Prepare();
	// The sink for the save of checkpoint `frame`, about to be hashed (an earlier save of the frame is forgotten), and its
	// sim stream.
	game::HashPartSink& Record(int frame, std::uint32_t stream);
	// The parts of checkpoint `frame`'s image in the order hashed, valid until the next Record; empty when it is not kept.
	std::vector<ImagePart> Parts(int frame) const;
	// Whether some part of that image kept no bytes for its room (SaveImage::BytesCut).
	bool Cut(int frame) const;

private:
	const SaveImage* Of(int frame) const;

	std::vector<SaveImage> images_;
	std::array<int, kImages> frames_{}; // the checkpoint each image holds; -1: none
};

} // namespace sfxt::battle
