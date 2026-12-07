#pragma once

// The game's XInput reads of the slots the controller layer does not hold (pads/GameImports), kept off the game thread
// once a slot is found empty. The game asks about each empty slot every fourth pad update (S 0x580950, on its own
// thread), and XInput looks for new devices whenever it is asked about an empty slot: on some PCs that search blocks
// for half a second or more now and then (a 12-07 field log: 560-880 ms frames spent in the game's own code every 20 to
// 60 seconds mid-match, which the other side saw as 560 ms pings). Microsoft's guidance is the same: check an empty
// slot every few seconds, never every frame.
//
// So a slot whose last read found no pad is not read on the game thread again: there it answers "no pad", and the watch
// thread (GameImports) asks XInput about it every kProbeMs instead, logging a probe slower than kSlowProbeMs. A pad
// found there gives the slot back to the game's reads, so a pad plugged in mid-game reaches the game within a second.
// Until the watch runs (Watched), every read asks XInput, as the game alone would.
//
// Includes: the standard library only (unit-tested on its own, tests/pads).

#include <array>
#include <atomic>

namespace sfxt::pads {

class EmptySlots {
public:
	static constexpr int kSlots = 4; // XInput's user indexes
	static constexpr unsigned kProbeMs = 1000;
	static constexpr unsigned kSlowProbeMs = 50;

	// Once, when the watch thread has started: from now on an empty slot is the watch's.
	void Watched();

	// Game thread: whether a read of `slot` answers "no pad" without asking XInput. A slot outside XInput's is never.
	bool Empty(int slot) const;
	// Game thread, after a read that asked XInput: true when this read found the slot empty and handed it to the watch.
	bool Read(int slot, bool padIn);
	// Watch thread, after asking XInput about an empty slot: true when a pad was found and the game reads the slot again.
	bool Probed(int slot, bool padIn);

private:
	static bool InRange(int slot) { return slot >= 0 && slot < kSlots; }

	std::atomic<bool> watched_{false};
	std::array<std::atomic<bool>, kSlots> empty_{}; // false: the game reads the slot
};

} // namespace sfxt::pads
