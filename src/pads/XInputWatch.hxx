#pragma once

// What XInput itself has in its four slots, learned on a thread of its own (GameImports' watch) so that nothing on the
// game thread asks XInput about an empty slot. XInput searches for new devices whenever it is asked about an empty slot,
// and on some PCs that search blocks for half a second or more now and then; the game asks about each empty slot every
// fourth pad update (S 0x580950) on its own thread, and the controller layer's thread asks about real pads too
// (PhysicalPadConnected). Microsoft's guidance is to check empty slots every few seconds, never per frame.
//
// The watch asks XInput about every slot once per kProbeMs (Pass). The game reads a slot through XInput only while the
// watch has seen a pad in it; any other read answers "no pad" without asking. A read that finds the pad gone hands the
// slot back to the watch (Lost), and the next pass that finds a pad gives it to the game again, so a pad plugged in
// mid-game reaches the game within a second. Until the first pass, every read asks XInput, as the game alone would.
//
// Includes: the standard library only (unit-tested on its own, tests/pads).

#include <array>
#include <atomic>
#include <optional>

namespace sfxt::pads {

class XInputWatch {
public:
	static constexpr int kSlots = 4; // XInput's user indexes (XUSER_MAX_COUNT, asserted where xinput.h is included)
	static constexpr unsigned kProbeMs = 1000;

	// The watch thread, once per kProbeMs: asks `probe(slot)` (true: XInput has a pad there) about every slot and keeps the
	// answers. Returns the slots (bit i) that have a pad now and had none before, which the game reads again from now on.
	template <class Probe> unsigned Pass(Probe&& probe)
	{
		unsigned gained = 0;
		for (int slot = 0; slot < kSlots; ++slot) {
			const bool padIn = probe(slot);
			if (padIn != padIn_[slot].exchange(padIn) && padIn) gained |= 1u << slot;
		}
		watched_.store(true);
		return gained;
	}

	// Game thread: whether a read of `slot` asks XInput. Always before the first pass and for a slot outside XInput's.
	bool Readable(int slot) const;
	// Game thread, after a read that asked XInput and found no pad: the slot is the watch's until a pass finds one. True
	// when this read handed it over (once per loss; never before the first pass).
	bool Lost(int slot);
	// Whether XInput has a pad in `slot`, as the last pass (or a read that lost it) found; nullopt before the first pass
	// and for a slot outside XInput's.
	std::optional<bool> PadIn(int slot) const;

private:
	static bool InRange(int slot) { return slot >= 0 && slot < kSlots; }

	std::atomic<bool> watched_{false};
	std::array<std::atomic<bool>, kSlots> padIn_{};
};

} // namespace sfxt::pads
