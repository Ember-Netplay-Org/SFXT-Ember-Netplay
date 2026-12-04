// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/ActorTimers.hxx (commit 89b18eb5),
// the original left where it is until the sidecar copy is deleted. The text below this notice is his file.
// The Battle::Actor timers no memento holds (Community Fix v1.1 fc1d9604, IDA on fix11.i64, Hex-Rays):
//
// - The base actor's memento (record C 0x887D20, restore C 0x887CA0) copies actor +0x0C..+0x50 only.
// - Its timer block at +0x60..+0xA4 is reset when an actor (re)starts (C 0x887E30: +0x70 = +0x7C = 0, +0x74 = +0x80 = 0,
//   +0x78 = +0x84 = 1, +0x88 = 0, +0x8C = +0x90 = -1, +0x9C = 0x10000) and advanced once per update by the frame's time
//   step (C 0x887DB0: +0x70 += step, clamped at the duration +0x74, sets the expired flag +0x78; the same for the second
//   pair +0x7C/+0x80/+0x84, with +0x88 toggled). The duration is set from the action's data (C 0x888620, C 0x8887D0).
// - A projectile's update (Projectile::Detail::Actor vf1 C 0xB50100 -> C 0xB4F7B0 advances the timers, C 0xB4F660
//   steps its action timeline) steps the timeline by 0 while vf21 (C 0x47C900: +0x78 == 0) holds, so the flag
//   decides on which frames the projectile moves. Fighters advance the same block (Chara::Detail::Actor vf1/vf3
//   -> C 0x8D6E40 -> C 0x887DB0).
//
// A rollback that restored the mementos left this block as the abandoned frames had advanced it, so each rollback
// across a projectile's life pushed its timer further ahead and the peer that rolled back more flipped the flag on
// another frame (beta 4: one Projectile::Detail::Actor one frame of travel and 1.25 timeline units apart, 444
// rollbacks on the host against the guest's 58, identical inputs). The sidecar saves and restores the block with each frame
// (Sidecar.cxx ForEachExtra). Scalars only (no pointers or references): a raw copy is exact.
// Header-only, no Windows or game includes.
#pragma once

#include <cstddef>

// The core's copy lives in its own inline namespace: the sidecar's original (src/sfxt/net) has the same names in the same
// binary, and two inline definitions of one name must be identical (a copy that diverged was merged with the original
// by the linker: heap corruption in every lab run, 2026-12-04). Users still write net::.
namespace sfxt::net {
inline namespace core {

constexpr std::size_t kActorMementoBegin = 0x0C, kActorMementoEnd = 0x50; // what the base memento copies
constexpr std::size_t kActorMementoable = 0x54;                            // IMementoable<GameMementoKey> vftable
constexpr std::size_t kActorTimersBegin = 0x60, kActorTimersEnd = 0xA4;    // saved by the sidecar
// The words C 0x887DB0 writes.
constexpr std::size_t kActorElapsed = 0x70, kActorDuration = 0x74, kActorExpired = 0x78, kActorElapsed2 = 0x7C,
                      kActorDuration2 = 0x80, kActorExpired2 = 0x84, kActorToggle = 0x88;

constexpr bool InActorTimers(std::size_t offset, std::size_t size = 4) {
	return offset >= kActorTimersBegin && offset + size <= kActorTimersEnd;
}

// C 0x887DB0 as written, on the block (offsets from the actor): the reference the tests replay a rollback with.
inline void AdvanceActorTimers(unsigned char* actor, int step) {
	auto at = [actor](std::size_t o) -> int& { return *reinterpret_cast<int*>(actor + o); };
	if (step <= 0) return;
	at(kActorElapsed) += step;
	if (at(kActorElapsed) < at(kActorDuration)) {
		if (at(kActorElapsed) >= 0) at(kActorExpired) = 0;
	} else {
		at(kActorElapsed) = at(kActorDuration);
		at(kActorExpired) = 1;
	}
	at(kActorElapsed2) += step;
	if (at(kActorElapsed2) < at(kActorDuration2)) {
		if (at(kActorElapsed2) >= 0) at(kActorExpired2) = 0;
	} else {
		at(kActorExpired2) = 1;
		at(kActorElapsed2) = at(kActorDuration2);
	}
	at(kActorToggle) = 1 - at(kActorToggle);
}

} // namespace core
} // namespace sfxt::net
