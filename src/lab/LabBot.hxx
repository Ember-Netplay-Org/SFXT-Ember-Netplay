#pragma once

// lab/LabBot (docs/design/EMBER_ROLLBACK_CORE.md sections 5.4 and 7, rung R2): the pads of both fighters in a lab Versus
// battle, from a seed. FRaccie's BotPads (src/sfxt/Sidecar.cxx, MIT, see LICENSE) is the model: motion macros (fireball,
// dragon punch, hurricane kick, super, charge, throw) between bursts of mashing, each step held for two frames, with a
// short rest after each macro. Unlike BotPads it is a pure function of (style, seed, frame): no process id, no clock, no
// global, so the same seed plays the same battle twice (the synctest against its reference run, frame by frame).
//
// The styles are R2's variants:
//   mix        BotPads' mix of macros and mashing
//   fireballs  three macros in four are fireballs (projectile trails and hit sparks)
//   supers     half the macros are supers (Super Art, Cross Art: qcf qcf with three punches, or with MP+MK)
//   idle       no input at all: the rounds end by time-out
//   pandora    mix, and every two seconds Pandora (down, down + MP+MK; it takes only below a quarter of the life bar)
//   assault    mix, and every two seconds Cross Assault (qcb + MP+MK; it takes with three bars of meter)
//   tags       mix, and every second a tag (MP+MK), half of them as a tag cancel right after a hit's button
// The pad bits are the battle's (as BotPads): 1 up, 2 down, 4 and 8 the two horizontals (which one is forward depends on
// the side; a macro picks one at random and calls the other back), 0x10 / 0x20 / 0x400 light, medium, heavy punch,
// 0x40 / 0x80 / 0x800 light, medium, heavy kick.
//
// Includes: the standard library only (no game access: unit-tested on its own).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sfxt::lab {

enum class BotStyle : std::uint8_t { Mix, Fireballs, Supers, Idle, Pandora, Assault, Tags };
const char* Name(BotStyle style);
std::optional<BotStyle> ParseBotStyle(std::string_view name);

namespace pad {
constexpr std::uint16_t kUp = 0x1, kDown = 0x2, kLeft = 0x4, kRight = 0x8;
constexpr std::uint16_t kLP = 0x10, kMP = 0x20, kHP = 0x400, kLK = 0x40, kMK = 0x80, kHK = 0x800;
constexpr std::uint16_t kTag = kMP | kMK;
} // namespace pad

class LabBot {
public:
	static constexpr int kSlots = 2;

	LabBot(BotStyle style, std::uint32_t seed);

	// Both slots' pads for the next frame: one call per battle frame, whether or not the battle reads them.
	std::array<std::uint16_t, kSlots> Next();

	BotStyle Style() const { return style_; }
	std::uint64_t Frame() const { return frame_; }

private:
	static constexpr std::size_t kQueue = 96; // the longest macro (a charge, 26 steps held twice) and its rest fit
	struct Slot {
		std::uint32_t rng = 1;
		std::array<std::uint16_t, kQueue> queue{};
		std::size_t head = 0, size = 0;
		std::uint64_t lastScripted = 0; // the frame the last scripted move was planned
	};

	static std::uint32_t Draw(Slot& slot); // xorshift32
	std::uint16_t Step(Slot& slot);
	void Plan(Slot& slot);
	void Push(Slot& slot, std::uint16_t pad, int frames);
	// A scripted move the style plays on its own beat (Pandora, Cross Assault, a tag), or false.
	bool Scripted(Slot& slot);

	BotStyle style_;
	std::uint64_t frame_ = 0;
	std::array<Slot, kSlots> slots_{};
};

} // namespace sfxt::lab
