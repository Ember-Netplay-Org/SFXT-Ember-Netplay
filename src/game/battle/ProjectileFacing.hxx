// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/ProjectileFacing.hxx (commit c53ed9ff),
// the original left where it is until the sidecar copy is deleted. The text below this notice is his file.
// A projectile that faces the camera (Community fc1d9604, IDA guestcrash-fix11.i64, Hex-Rays, 2026-11-22):
//
// - Projectile::Detail::Actor (vftable 0xE3412C; IMementoable at +0x54, vftable 0xE341A4) keeps its 4x4 world matrix at
//   actor +0xC0..+0xFF; its memento (record 0xB4ED60, restore 0xB4EB50) copies those 64 bytes (memento +0x70).
// - Each update (vf1 0xB50100 -> 0xB4FE90 -> 0xB4F8D0) rebuilds rows 0..2 from the direction at +0x100 and keeps the
//   position (row 3, +0xF0). With the facing mode at +0x11C == 1, set by a move's timeline command (projectile
//   ActionComponent vf42 0xB12020, type 0; vf39 0xB11650 clears it), the rows instead look at the camera: the
//   direction is normalize(position - the battle camera's eye), the camera being the view director's (render state the
//   checksum already skips, and a resim does not reproduce). Mode 2 mirrors the facing (no camera).
// - So in mode 1 the three rows are a render product of the camera: a rollback cannot replay them (resim differs in
//   their low mantissa bits, the lab's Cole and Pac-Man projectiles) and two PCs need not agree on them, while every
//   gameplay byte of the same frames stays equal (the lab: 0 other bytes in 500+ such checks). The checksum leaves
//   them out in that mode, as it leaves out the fighters' poses; the bytes themselves are still saved and restored.
// Header-only, no Windows or game includes.
#pragma once

#include <cstddef>
#include <cstring>

// The core's copy lives in its own inline namespace: the sidecar's original (src/sfxt/net) has the same names in the same
// binary, and two inline definitions of one name must be identical (a copy that diverged was merged with the original
// by the linker: heap corruption in every lab run, 2026-12-04). Users still write net::.
namespace sfxt::net {
inline namespace core {

constexpr std::size_t kProjectileFacing = 0x11C;        // actor offset, a byte: 0 none, 1 the camera, 2 mirrored
constexpr unsigned char kFacesCamera = 1;
// In GameplayStates' bytes (memento offset - 4): rows 0..2 of the matrix (actor +0xC0..+0xEF).
constexpr std::size_t kProjectileRowsBegin = 0x6C, kProjectileRowsEnd = 0x9C;

// Zeroes the camera-facing rows of a projectile's state when its facing mode is the camera's.
inline void SkipCameraRows(unsigned char* state, std::size_t size, unsigned char facing) {
	if (facing != kFacesCamera || size < kProjectileRowsEnd) return;
	std::memset(state + kProjectileRowsBegin, 0, kProjectileRowsEnd - kProjectileRowsBegin);
}

} // namespace core
} // namespace sfxt::net
