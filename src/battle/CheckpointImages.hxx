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
// Fixed storage, reserved at Prepare (each image's byte room, kByteRoom) when a session opens and given back when it
// closes (Release, GameBattle::ReleaseSlots: after a fighter's watchers have drained, since the verifier compares until
// then), so it is held only while a session runs. A copy of every hashed byte per checkpoint save, once every 30 frames.
// The largest save it kept goes in the battle's end line (GameBattle::Unbind), which sizes kByteRoom. Game thread only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "battle/BattleImages.hxx"

namespace sfxt::battle {

class CheckpointImages {
public:
	static constexpr std::size_t kImages = 6;
	// About seven times the largest peers' save the lab measured (74 KiB: a 2v2 laptop pair, a whole match, 2026-12-09;
	// the battle's end line gives it); past the room a part and the ones after it keep no bytes, and the report says so.
	static constexpr std::size_t kByteRoom = std::size_t{512} << 10;

	CheckpointImages(const game::GameplayHash& hash, const void* image);

	// Room for every image, all forgotten (the last session's measure too): a new session's battle.
	void Prepare();
	// The session is over: all the room given back, every image forgotten; Largest stays until the next Prepare.
	void Release();
	// The most bytes one checkpoint's save kept since Prepare.
	std::size_t Largest() const;
	// The sink for the save of checkpoint `frame`, about to be hashed (an earlier save of the frame is forgotten), and its
	// sim stream.
	game::HashPartSink& Record(int frame, std::uint32_t stream);
	// The parts of checkpoint `frame`'s image in the order hashed (a part whose bytes did not fit is marked cut), valid
	// until the next Record or Release; empty when it is not kept.
	std::vector<ImagePart> Parts(int frame) const;

private:
	const SaveImage* Of(int frame) const;

	std::vector<SaveImage> images_;
	std::array<int, kImages> frames_{}; // the checkpoint each image holds; -1: none
	std::size_t largest_ = 0;           // bytes, of the saves recorded since Prepare and overwritten or released since
};

} // namespace sfxt::battle
