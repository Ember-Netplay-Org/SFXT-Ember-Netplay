// The director override of a GGPO online battle (BUILD_PLAN §2 I9, BATTLE_INPUT §7.1): around the Input::Director's
// round reset (C 0x823040) and message handler (C 0x823600), the game's own input exchange is switched off and the
// director runs offline-style, every slot fed locally, so GGPO's synchronised pads (the readPads hook) drive it:
//   reset, before:  wasSpectator = D+0x14; D+0x14 = 0              (the reset wipes the rings; Born goes to Wait)
//   reset, after:   localHumans = D+0x4C & D+0x50                  (this machine's humans, as the original computed)
//                   D+0x50 = (1 << D+0x28) - 1; D+0x54 = 0          (every slot local, no remote slot)
//                   *(u32*)(D+0x94 + 4*key) = D+0x4C                (Wait passes without the remote ready bits)
//   message, after: if D+0x88 == 2, D+0x88 = 1                     (mode 1 keeps the rings in the memento)
// It applies only when SFXT_ONLINE_ROLLBACK is on, the director is online (D+0x10) and Ember's xlive (EmberNet) is
// loaded. The functions work on D's bytes and nothing else, so the unit tests run them on a buffer.
// Header-only, no Windows or game includes.
#pragma once

#include "PadPack.hxx"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace sfxt::net {

namespace override_offsets {
// Detail::Director (BATTLE_INPUT §3; the same offsets in Community Hex-Rays, ADDRESSES.md "D offsets read again").
constexpr size_t kOnline = 0x10, kSpectator = 0x14, kKey = 0x24, kSlots = 0x28, kHumans = 0x4C, kLocal = 0x50, kRemote = 0x54;
constexpr size_t kMode = 0x88;
constexpr size_t kReady = 0x94;   // u32 ready bits per key
constexpr uint32_t kReadyKeys = 8; // keys 0..7 (7: from Init to the first RoundStart); the rings follow at +0xB4
constexpr uint32_t kInitKey = 7;
constexpr uint32_t kModeLockstep = 1, kModeRollback = 2;
// The bytes the override reads or writes: a caller's buffer must hold at least this many.
constexpr size_t kExtent = kReady + 4 * kReadyKeys;
} // namespace override_offsets

// SFXT_ONLINE_ROLLBACK (I11) "!= 0", read as a number: "1" turns it on; unset, "0" or anything that is not a nonzero
// number leaves it off (its default until M3 passes).
inline bool OnlineRollbackEnabled(const char* env) { return env && std::atoi(env) != 0; }

// I9's condition, per call: the switch, an online director and EmberNet.
inline bool OverrideActive(bool rollbackEnabled, uint32_t directorOnline, bool emberNetPresent) {
	return rollbackEnabled && directorOnline != 0 && emberNetPresent;
}

// What the override learned about one director: the machine's role as the game set it up, before the override
// rewrote it. Kept across the rounds of one battle (a later reset reads D+0x14 as the override left it, 0).
struct OverrideRecord {
	const void* d = nullptr;
	bool wasSpectator = false;
	uint32_t localHumans = 0; // D+0x4C & D+0x50 from the newest original reset (the bslots mask, I8)
	uint32_t humans = 0;      // D+0x4C
	uint32_t slots = 0;       // D+0x28
	uint32_t key = 0;         // the newest reset's key
	int resets = 0;           // overridden resets of this director
	bool readyOutOfRange = false; // the newest key had no ready word (key >= 8): not written
};

namespace detail {
inline uint32_t Read32(const uint8_t* d, size_t offset) {
	uint32_t v;
	std::memcpy(&v, d + offset, sizeof v);
	return v;
}
inline void Write32(uint8_t* d, size_t offset, uint32_t v) { std::memcpy(d + offset, &v, sizeof v); }
} // namespace detail

// Every slot of a director with this slot count (D+0x28); a count past the 4 rings is taken as 4.
constexpr uint32_t AllSlotsOf(uint32_t slotCount) { return slotCount >= static_cast<uint32_t>(kMaxSlots) ? kAllSlotsMask : (1u << slotCount) - 1; }

// Before the original reset. A new director, or the battle's Init (key 7: Init has just set D+0x14 afresh), starts the
// record over; a later round keeps the spectator role it found first.
inline void PreRoundReset(uint8_t* d, uint32_t key, OverrideRecord& record) {
	using namespace override_offsets;
	const bool spectator = detail::Read32(d, kSpectator) != 0;
	if (record.d != d || key == kInitKey) {
		record = {};
		record.d = d;
		record.wasSpectator = spectator;
	} else {
		record.wasSpectator = record.wasSpectator || spectator;
	}
	detail::Write32(d, kSpectator, 0);
}

// After the original reset, which rebuilt the masks from the player types.
inline void PostRoundReset(uint8_t* d, uint32_t key, OverrideRecord& record) {
	using namespace override_offsets;
	const uint32_t humans = detail::Read32(d, kHumans);
	const uint32_t slots = detail::Read32(d, kSlots);
	record.d = d;
	record.localHumans = humans & detail::Read32(d, kLocal);
	record.humans = humans;
	record.slots = slots;
	record.key = key;
	++record.resets;
	detail::Write32(d, kLocal, AllSlotsOf(slots));
	detail::Write32(d, kRemote, 0);
	// Keys index 8 ready words; anything past them would land in the rings.
	record.readyOutOfRange = key >= kReadyKeys;
	if (!record.readyOutOfRange) detail::Write32(d, kReady + 4 * key, humans);
}

// After the original message handler: "Fight" sets mode 2 when online and not spectating; the override keeps mode 1.
// True when it changed the mode.
inline bool PostMessage(uint8_t* d) {
	using namespace override_offsets;
	if (detail::Read32(d, kMode) != kModeRollback) return false;
	detail::Write32(d, kMode, kModeLockstep);
	return true;
}

} // namespace sfxt::net
