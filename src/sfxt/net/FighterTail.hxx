// The heap-holding words inside the fighter tail the sidecar raw-restores (Sidecar.cxx ForEachExtra, actor
// +0x1C30..+0x3720), which a restore must leave as they are (Community fc1d9604, IDA guestcrash-fix11.i64 and the
// lab's c0000374 dump, 2026-11-22; each is freed or released by the actor's dtor 0x8D7F80):
//
// - +0x3698..+0x36A3: the hit vector {begin, end, capacity}. The fighter's hit job (0x8D35E0, on a job worker,
//   created by the fighter update 0x8DF1F0) clears it and fills it with 120-byte hit records (0x480F70, a weak
//   reference at +4) through 0x47EA00, growing it with 0x47F310 -> 0x47F390, which frees the old buffer. A restore
//   that put back an older {begin, end, capacity} pointed it at a freed buffer: the next job wrote records into freed
//   memory and the next growth freed it again (the lab's RtlFreeHeap fail-fast on a worker, L1 try 2). It is rebuilt
//   at the start of every hit job, so leaving it live loses nothing.
// - +0x3690..+0x3697: a shared_ptr {object, control block} (the dtor releases +0x3694).
// - +0x1C3C..+0x1C47: a vector the dtor frees.
// - +0x3704..+0x371B: a container the dtor frees through 0x4786A0.
//
// The raw copy never rolled back what these hold (their elements are on the heap, outside the copy), only the
// pointers and sizes, which cannot be put back safely. Kept live as the motion block's Action pointer is
// (kMotionAction). Header-only, no Windows or game includes.
#pragma once

#include <algorithm>
#include <cstddef>

namespace sfxt::net {

constexpr std::size_t kFighterTailBegin = 0x1C30, kFighterTailEnd = 0x3720;

struct LiveWords {
	std::size_t begin, end; // actor offsets
};
constexpr LiveWords kFighterTailLive[] = {
	{0x1C3C, 0x1C48}, // a vector
	{0x3690, 0x3698}, // a shared_ptr
	{0x3698, 0x36A4}, // the hit vector
	{0x3704, 0x371C}, // a container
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

} // namespace sfxt::net
