// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/FighterTail.hxx (commit aa060f96),
// the original left where it is until the sidecar copy is deleted. The text below this notice is his file.
// The heap-holding words inside the fighter tail the sidecar raw-restores (Sidecar.cxx ForEachExtra, actor
// +0x1C30..+0x3720), which a restore must leave as they are (Community fc1d9604, IDA guestcrash-fix11.i64 and the
// lab's c0000374 dump, 2026-11-22; each is freed or released by the actor's dtor 0x8D7F80):
//
// - +0x3698..+0x36A3: the hit vector {begin, end, capacity}. The fighter's hit job (PostAttackDetection 0x8D35E0, on
//   a job worker; registered once by the actor's setup vf3 0x8DF1F0) erases it and fills it with 120-byte hit records
//   (0x480F70, each holding a weak reference at +4 to the hit actor's control block, released by the erase 0x480CE0)
//   through 0x47EA00, growing it with 0x47F310 -> 0x47F390, which frees the old buffer. A raw restore of older words
//   did two kinds of harm: after a growth it pointed the vector at a freed buffer (the next job wrote records into
//   freed memory, the next growth freed it again: the lab's RtlFreeHeap fail-fast on a worker, L1 try 2); with a
//   larger saved `end` on the same buffer it made the next erase release the stale records' weak references a second
//   time (an actor's control block freed early), and a smaller one leaked them. Every reader (AttackReaction 0x8B9740,
//   the state handlers) runs after the job in the same frame, so the contents are per frame: leaving it live loses
//   nothing.
// - +0x3690..+0x3697: the Chara::Detail::StateMachine shared_ptr {object, control block}, set by vf3; its state is in
//   the native memento.
// - +0x1C3C..+0x1C47: vf3's int list (read by vf24 0x47CBB0 / vf25 0x47CBC0), set once.
// - +0x3704..+0x371B: the fighter's native memento ring (0x47E800; the cursor +0x3718 is set by the game's own restore
//   0x47E900), freed by the dtor through 0x4786A0.
//
// The raw copy never rolled back what these hold (their elements are on the heap, outside the copy), only the
// pointers and sizes, which cannot be put back safely. Kept live as the motion block's Action pointer is
// (kMotionAction). Header-only, no Windows or game includes.
#pragma once

#include <algorithm>
#include <cstddef>

// The core's copy lives in its own inline namespace: the sidecar's original (src/sfxt/net) has the same names in the same
// binary, and two inline definitions of one name must be identical (a copy that diverged was merged with the original
// by the linker: heap corruption in every lab run, 2026-12-04). Users still write net::.
namespace sfxt::net {
inline namespace core {

constexpr std::size_t kFighterTailBegin = 0x1C30, kFighterTailEnd = 0x3720;

struct LiveWords {
	std::size_t begin, end; // actor offsets
};
constexpr LiveWords kFighterTailLive[] = {
	{0x1C3C, 0x1C48}, // vf3's int list
	{0x3690, 0x3698}, // the StateMachine shared_ptr
	{0x3698, 0x36A4}, // the hit vector
	{0x3704, 0x371C}, // the native memento ring
};

// Writes a saved copy of the tail (block, `size` bytes from actor + kFighterTailBegin) back, leaving the live words;
// calls kept(window) for each window whose saved words differ from the live ones (what a raw copy would have broken).
template <class Kept>
void RestoreFighterTail(unsigned char* block, const unsigned char* saved, std::size_t size, Kept kept) {
	std::size_t at = 0;
	for (const LiveWords& w : kFighterTailLive) {
		const std::size_t b = w.begin - kFighterTailBegin, e = w.end - kFighterTailBegin;
		if (e > size) break;
		std::copy(saved + at, saved + b, block + at);
		if (!std::equal(saved + b, saved + e, block + b)) kept(w);
		at = e;
	}
	std::copy(saved + at, saved + size, block + at);
}

} // namespace core
} // namespace sfxt::net
