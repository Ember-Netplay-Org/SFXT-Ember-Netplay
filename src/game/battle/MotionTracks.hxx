// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/MotionTracks.hxx (commit ae09a26c),
// the original left where it is until the sidecar copy is deleted. The text below this notice is his file.
// The animation tracks inside the motion controller the sidecar raw-restores (Sidecar.cxx ForEachExtra, an
// ActionComponent's +0x5C0..+0xEB0, offsets here from +0x5C0): 40 records of 52 bytes, each with two track
// shared_ptrs {object, control block} at +0 and +20 (Community fc1d9604, step 4 of the guests, IDA: the pose records
// 0x8E1BA0 reads at motion + 52k + 20j). They are taken to be set once in the constructor, which a raw restore relies
// on (it puts back pointers without counts). The lab checks that (TrackChanges): a track whose words a restore would
// change is one the raw copy is wrong for. Header-only, no Windows or game includes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// The core's copy lives in its own inline namespace: the sidecar's original (src/sfxt/net) has the same names in the same
// binary, and two inline definitions of one name must be identical (a copy that diverged was merged with the original
// by the linker: heap corruption in every lab run, 2026-12-04). Users still write net::.
namespace sfxt::net {
inline namespace core {

constexpr std::size_t kMotionTracks = 80, kMotionTrackRecord = 52, kMotionTrackSecond = 20;

constexpr std::size_t MotionTrackOffset(std::size_t slot) {
	return kMotionTrackRecord * (slot / 2) + kMotionTrackSecond * (slot % 2);
}

struct TrackWords {
	std::uint32_t object, control;
};

inline TrackWords TrackAt(const unsigned char* motion, std::size_t slot) {
	TrackWords w;
	std::memcpy(&w.object, motion + MotionTrackOffset(slot), 4);
	std::memcpy(&w.control, motion + MotionTrackOffset(slot) + 4, 4);
	return w;
}

// Calls changed(slot, saved, live) for each track whose words differ between a saved copy of the block and the live
// block; the number of them.
template <class Changed>
std::size_t TrackChanges(const unsigned char* saved, const unsigned char* live, Changed changed) {
	std::size_t n = 0;
	for (std::size_t slot = 0; slot < kMotionTracks; ++slot) {
		const TrackWords a = TrackAt(saved, slot), b = TrackAt(live, slot);
		if (a.object != b.object || a.control != b.control) {
			changed(slot, a, b);
			++n;
		}
	}
	return n;
}

} // namespace core
} // namespace sfxt::net
