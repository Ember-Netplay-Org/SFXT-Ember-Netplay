#include "lab/ReplayAudit.hxx"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/battle/MementoStore.hxx"

namespace sfxt::lab {
namespace {

constexpr unsigned kLinesAtMost = 20;
constexpr std::uint32_t kEffectCapacity = game::eva::kPoolSpecs[0].capacity, kNearlyFull = 6;
// The fighter's pose and bone matrices in its memento (HashMasks' kFighterPose).
constexpr std::size_t kPoseBegin = 0x130, kPoseEnd = 0x1A30;
// View::Director's memento (S 0x82A870): +0x10 the director's +0x70 view matrix (64 bytes), +0x50 its +0xB0 block (108
// bytes: the projection and the view parameters).
constexpr std::size_t kCameraBegin = 0x10, kCameraEnd = 0x50 + 108;

// How two poses differ: the words that differ, the largest difference of two finite floats, and the first word's offset.
struct PoseDifference {
	std::size_t words = 0, first = 0;
	float largest = 0;
};
PoseDifference Compare(const std::vector<float>& a, const std::vector<float>& b, std::size_t begin) {
	PoseDifference d;
	for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
		if (std::memcmp(&a[i], &b[i], sizeof(float)) == 0) continue;
		if (d.words++ == 0) d.first = begin + i * sizeof(float);
		if (std::isfinite(a[i]) && std::isfinite(b[i])) d.largest = std::max(d.largest, std::fabs(a[i] - b[i]));
	}
	return d;
}

} // namespace

void ReplayAudit::Saved(int frame, game::FrameKey key, const game::BattleSystem& s, const game::BattleEffects& effects) {
	Save now{frame, effects.PoolDigest(static_cast<std::uint32_t>(frame)), {}};
	std::size_t fighter = 0;
	game::ForEachRecorded(s, key, [&](const game::RecordedEntry& e) {
		if (e.status != game::Recorded::Entry) return;
		if (s.Is(e.object, s.Addresses().objects.viewDirector) && e.memento.size() >= kCameraEnd) {
			now.camera.resize((kCameraEnd - kCameraBegin) / sizeof(float));
			std::memcpy(now.camera.data(), e.memento.data() + kCameraBegin, kCameraEnd - kCameraBegin);
			return;
		}
		if (!s.Is(e.object, s.Addresses().objects.charaActor) || fighter == kFighters) return;
		if (e.memento.size() >= kPoseEnd) {
			now.poses[fighter].resize((kPoseEnd - kPoseBegin) / sizeof(float));
			std::memcpy(now.poses[fighter].data(), e.memento.data() + kPoseBegin, kPoseEnd - kPoseBegin);
		}
		++fighter;
	});
	if (now.pools) {
		const std::uint32_t effects = now.pools->used[0];
		peakEffects_ = std::max(peakEffects_, effects);
		fullFrames_ += effects + kNearlyFull >= kEffectCapacity ? 1 : 0;
		effectSum_ += effects;
		++savesCounted_;
	}
	Save& last = saves_[static_cast<std::size_t>(frame) % saves_.size()];
	if (last.frame == frame) {
		// The Vfx effects' pools (the stage's entries left out: EffectState::SavedDigest). Counts that differ are effects lost
		// or gained by a replay; a digest alone that differs is a slot, a byte or the list's order.
		if (now.pools && last.pools && (now.pools->vfxUsed != last.pools->vfxUsed || now.pools->vfxLive != last.pools->vfxLive))
			++countDiffers_;
		if (now.pools && last.pools && now.pools->value != last.pools->value && poolDiffers_++ < kLinesAtMost) {
			const game::EffectState::Digest& a = *last.pools;
			const game::EffectState::Digest& b = *now.pools;
			static constexpr const char* kPartNames[] = {"effect slots", "effect bytes", "node slots", "node bytes", "element slots",
			                                             "element bytes", "list order"};
			std::string differ;
			for (std::size_t p = 0; p < game::EffectState::Digest::kParts; ++p)
				if (a.parts[p] != b.parts[p]) differ += std::string(differ.empty() ? "" : ", ") + kPartNames[p];
			for (std::size_t w = 0; w < a.ecbWords.size(); ++w) {
				if (a.ecbWords[w] == b.ecbWords[w]) continue;
				char word[16];
				std::snprintf(word, sizeof word, " +0x%zX", 4 * w);
				differ += word;
			}
			netplay::Logf(log_, "replay: eva pools of frame %d differ between its two saves (%s): Vfx entries %u/%u/%u vs %u/%u/%u, live %u vs %u, seed %08x vs %08x",
			              frame, differ.c_str(), a.vfxUsed[0], a.vfxUsed[1], a.vfxUsed[2], b.vfxUsed[0], b.vfxUsed[1], b.vfxUsed[2], a.vfxLive,
			              b.vfxLive, a.seed, b.seed);
		}
		for (std::size_t i = 0; i < fighter; ++i) {
			const PoseDifference d = Compare(last.poses[i], now.poses[i], kPoseBegin);
			if (d.words && poseDiffers_++ < kLinesAtMost)
				netplay::Logf(log_, "replay: fighter #%zu's pose of frame %d differs between its two saves: %zu words from +0x%zX, largest %g",
				              i, frame, d.words, d.first, static_cast<double>(d.largest));
		}
		const PoseDifference c = Compare(last.camera, now.camera, kCameraBegin);
		if (c.words) {
			cameraLargest_ = std::max(cameraLargest_, c.largest);
			if (cameraDiffers_++ < kLinesAtMost)
				netplay::Logf(log_, "replay: the camera (View::Director) of frame %d differs between its two saves: %zu words from memento +0x%zX, largest %g",
				              frame, c.words, c.first, static_cast<double>(c.largest));
		}
	}
	last = now;
}

std::string ReplayAudit::Line() const {
	char line[320];
	std::snprintf(line, sizeof line, "replay: eva pools differed after %u replays (their counts after %u), fighter poses after %u, the camera after %u (largest %g); "
	              "effects in the pool: peak %u of %u, mean %.1f, %u saves at %u or more", poolDiffers_, countDiffers_, poseDiffers_, cameraDiffers_,
	              static_cast<double>(cameraLargest_), peakEffects_, kEffectCapacity,
	              savesCounted_ ? static_cast<double>(effectSum_) / savesCounted_ : 0.0, fullFrames_, kEffectCapacity - kNearlyFull);
	return line;
}

} // namespace sfxt::lab
