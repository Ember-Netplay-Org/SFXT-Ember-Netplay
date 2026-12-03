#include "SoundExtraAddresses.hxx"

namespace sfxt::game {
namespace {

// 0x8AA650 (cdecl(owner shared_ptr*), called only by the voice event 0x8AAFE0 and 0x8AAA00) answers `player type == 0` at
// 0x8AA6B1 (`85 C0 / c7 45 fc ff ff ff ff / 8b 75 ec / 0f 94 c3`): only this machine's human got a character's first-attack
// line and its partner lines, so the two machines of an online battle picked different ones. `shr eax, 1` (D1 E8) counts
// type 1, the remote human, too. The pattern is the bytes from the `jz +5` before it to the `sete bl`, unique in the
// Community exe (fix11 and the retail 1.4 have the same ones); the patch is the two bytes ten into it.
constexpr short kVoiceHumanPattern[] = {0x74, 0x05, 0x8B, 0x40, 0x1C, 0xEB, 0x03, 0x83, 0xC8, 0xFF, 0x85, 0xC0, 0xC7,
                                        0x45, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 0x8B, 0x75, 0xEC, 0x0F, 0x94, 0xC3};
constexpr std::uint8_t kVoiceHumanBytes[] = {0xD1, 0xE8};

constexpr SoundExtraAddresses kSteam{};

constexpr SoundExtraAddresses kCommunity{
	0x4987B0, 0x8AB680, 0x8AA010, 0xBA6B30, 0xBA6B50,
	0x8AAFE0, 0x8A9FF0, 0x47CEB0, 0x412D90,
	0x48,
	kVoiceHumanPattern, 10, kVoiceHumanBytes};

} // namespace

const SoundExtraAddresses& SoundExtraAddressesFor(ExeBuild build) {
	return build == ExeBuild::Steam ? kSteam : kCommunity;
}

} // namespace sfxt::game
