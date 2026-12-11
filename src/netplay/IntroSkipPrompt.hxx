#pragma once

// The intro's skip as netplay carries and decides it (game/battle/DemoSkips answers the game's own intro skip check
// from the frame's decision; docs/design/EMBER_ROLLBACK_CORE.md section 4.6). Ember's battles mask Start on every pad
// (a pause on one machine alone desynchronises netplay), so this machine's player's ask travels in its frame input's
// prompt word instead of the pad, and the intro skips only when every player asked.
//
// The ask is sticky: from the frame the player pressed Start until the first fight frame, every prompt carries
// kPromptSkipIntro. The intro's frames are ones the battle ignores, where a prompt word may be a stale guess of GGPO's;
// the decision is still the same on every machine because it needs every machine's ask, is made on gate frames only, and a
// gate carrying this machine's ask plays on confirmed inputs only (netplay/ConfirmedPrompts.hxx).
//
// The ask, bit 0 of the prompt word, stays clear of the library's rematch prompt bits (0x20000000, 0x40000000).

#include "SfxtInput.hxx"

#include <cstdint>

namespace sfxt::netplay {

constexpr std::uint32_t kPromptSkipIntro = 1u << 0;

// Whether every playing machine's player asked for the intro's skip: the decision the frame plays with.
constexpr bool IntroSkipDecision(const FrameInputs& inputs)
{
	for (const SfxtInput& machine : Playing(inputs))
		if (!(machine.prompt & kPromptSkipIntro)) return false;
	return true;
}

} // namespace sfxt::netplay
