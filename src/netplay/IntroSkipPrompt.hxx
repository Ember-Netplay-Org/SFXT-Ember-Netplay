#pragma once

// The intro's skip as netplay carries and decides it (game/battle/IntroSkip answers the game's own intro skip check
// from the frame's decision; docs/design/EMBER_ROLLBACK_CORE.md section 4.6). Ember's battles mask Start on every pad
// (a pause on one machine alone desynchronises netplay), so this machine's player's ask travels in its frame input's
// prompt word instead of the pad, and the intro skips only when both players asked.
//
// The ask is sticky: from the frame the player pressed Start until the first fight frame, every prompt carries
// kPromptSkipIntro. The intro's frames are ones the battle ignores, where a prompt word may be a stale guess of GGPO's;
// the decision is still the same on both machines because it needs both asks and a frame carrying this machine's ask
// plays on confirmed inputs only (netplay/ConfirmedPrompts.hxx).
//
// The ask, bit 0 of the prompt word, stays clear of the library's rematch prompt bits (0x20000000, 0x40000000).

#include "SfxtInput.hxx"

#include <cstdint>

namespace sfxt::netplay {

constexpr std::uint32_t kPromptSkipIntro = 1u << 0;

// Whether both playing machines' players asked for the intro's skip: the decision the frame plays with.
constexpr bool IntroSkipDecision(const FrameInputs& inputs)
{
	for (const SfxtInput& machine : inputs.machine)
		if (!(machine.prompt & kPromptSkipIntro)) return false;
	return true;
}

// What a frame's synchronised words decide for the battle: the intro's skip, and what the WIN's rematch prompt answers.
// A replay carries the decisions themselves (FrameRecord), so a frame the battle ignores need not keep the words GGPO
// guessed for it.
constexpr FrameDecisions DecidedBy(const FrameInputs& inputs)
{
	return {IntroSkipDecision(inputs), sf4e::rematch::Decide(inputs.machine[0].prompt, inputs.machine[1].prompt)};
}

} // namespace sfxt::netplay
