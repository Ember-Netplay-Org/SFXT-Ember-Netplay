// What the game last read from each XInput slot (PadRecord.hxx).
#include "pads/PadRecord.hxx"

#include <atomic>

namespace sfxt::pads {

namespace {

constexpr int kSlots = 4;
// Each slot's last read: bit 16 connected, bits 0-15 the buttons, bits 20-23 the stick's directions.
constexpr uint32_t kConnected = 0x10000;
constexpr uint32_t kLeftTrigger = 1u << 17, kRightTrigger = 1u << 18;
constexpr int kStickShift = 20;

std::atomic<uint32_t> s_seen[kSlots];
std::atomic<uint64_t> s_reads[kSlots];
std::atomic<int> s_pressedLast{-1};

PadSeen Unpack(uint32_t seen)
{
	return {(seen & kConnected) != 0, static_cast<uint16_t>(seen & 0xFFFF), static_cast<uint8_t>(seen >> kStickShift & 0xF),
	        (seen & kLeftTrigger) != 0, (seen & kRightTrigger) != 0};
}

} // namespace

void Record(int slot, const XINPUT_GAMEPAD* pad)
{
	if (slot < 0 || slot >= kSlots) return;
	const uint32_t seen = pad ? kConnected | pad->wButtons | (static_cast<uint32_t>(StickDirections(*pad)) << kStickShift) |
	    (pad->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? kLeftTrigger : 0) |
	    (pad->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? kRightTrigger : 0) : 0;
	const PadSeen before = Unpack(s_seen[slot].exchange(seen));
	if (!before.Held() && Unpack(seen).Held()) s_pressedLast = slot;
	s_reads[slot]++;
}

PadSeen LastSeen(int slot)
{
	return slot >= 0 && slot < kSlots ? Unpack(s_seen[slot]) : PadSeen{};
}

std::array<uint64_t, 4> Reads()
{
	return {s_reads[0].load(), s_reads[1].load(), s_reads[2].load(), s_reads[3].load()};
}

int PressedLast()
{
	return s_pressedLast;
}

} // namespace sfxt::pads
