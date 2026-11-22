// The lab's track check (net/MotionTracks.hxx): the 80 track words sit inside the raw-restored motion block, apart
// from each other and from the live-kept Action pointer, and a change of either word of a track is reported once.
#include "net/MotionTracks.hxx"
#include "test_support.hxx"

#include <array>
#include <cstring>
#include <vector>

using namespace sfxt::net;

namespace {

constexpr std::size_t kMotionSize = 0xEB0 - 0x5C0, kMotionAction = 0x8B4;

void TracksSitInTheBlock() {
	for (std::size_t s = 0; s < kMotionTracks; ++s) {
		CHECK(MotionTrackOffset(s) + 8 <= kMotionSize);
		CHECK(MotionTrackOffset(s) + 8 <= kMotionAction || MotionTrackOffset(s) >= kMotionAction + 8);
		if (s) CHECK(MotionTrackOffset(s) >= MotionTrackOffset(s - 1) + 8);
	}
	CHECK_EQ(MotionTrackOffset(0), std::size_t{0});
	CHECK_EQ(MotionTrackOffset(1), std::size_t{20});
	CHECK_EQ(MotionTrackOffset(79), std::size_t{52 * 39 + 20});
}

void ChangesAreReported() {
	std::array<unsigned char, kMotionSize> saved{}, live{};
	for (std::size_t i = 0; i < kMotionSize; ++i) saved[i] = live[i] = static_cast<unsigned char>(i * 7);
	std::vector<std::size_t> slots;
	const auto note = [&](std::size_t s, TrackWords, TrackWords) { slots.push_back(s); };
	CHECK_EQ(TrackChanges(saved.data(), live.data(), note), std::size_t{0});
	live[kMotionAction] ^= 1; // the Action pointer and other bytes are not tracks
	live[MotionTrackOffset(3) + 8] ^= 1;
	CHECK_EQ(TrackChanges(saved.data(), live.data(), note), std::size_t{0});
	live[MotionTrackOffset(5)] ^= 1;     // object
	live[MotionTrackOffset(78) + 4] ^= 1; // control block
	CHECK_EQ(TrackChanges(saved.data(), live.data(), note), std::size_t{2});
	CHECK_EQ(slots.size(), std::size_t{2});
	CHECK_EQ(slots[0], std::size_t{5});
	CHECK_EQ(slots[1], std::size_t{78});
}

} // namespace

int main() {
	TracksSitInTheBlock();
	ChangesAreReported();
	return 0;
}
