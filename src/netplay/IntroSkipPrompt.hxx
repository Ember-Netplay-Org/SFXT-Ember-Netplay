#pragma once

// The intro's skip as netplay carries and decides it (game/battle/IntroSkip answers the game's own intro skip check
// from the frame's decision; docs/design/EMBER_ROLLBACK_CORE.md section 4.6). Ember's battles mask Start on every pad
// (a pause on one machine alone desynchronises netplay), so this machine's player's ask travels in its frame input's
// prompt word instead of the pad, and the intro skips only when both players asked.
//
// The ask is sticky and stamped: from the frame the player pressed Start until the first fight frame, every prompt
// carries kPromptSkipIntro and the low 16 bits of that frame. A frame's decision waits kIntroSkipConfirmLag frames past
// both asks. That wait is what makes a decision safe on frames the game ignores (the intro's): GGPO never rolls one
// back (ggpo_set_inputs_ignored), so the skip may never rest on a prediction. But a predicted prompt is a copy of the
// machine's last real input, which carries its real stamp, and GGPO stalls instead of running a frame more than
// GGPO_MAX_PREDICTION_FRAMES past the last one its peer has confirmed. So by the decision frame both stamps are real on
// both machines, the function (stampA, stampB, frame) gives the same answer on both, and below the wait neither decides.
//
// The frame's prompt word, bit 0 the ask and bits 8..23 its frame, stays clear of the library's rematch prompt bits
// (0x20000000, 0x40000000).

#include "SfxtInput.hxx"

#include <cstdint>

namespace sfxt::netplay {

constexpr std::uint32_t kPromptSkipIntro = 1u << 0;
constexpr unsigned kPromptSkipStampShift = 8;
constexpr std::uint32_t kPromptSkipStampMask = 0xFFFFu << kPromptSkipStampShift;

// This machine's prompt while its player asks: the bit and the ask's frame.
constexpr std::uint32_t SkipIntroPrompt(std::uint32_t askedFrame)
{
	return kPromptSkipIntro | ((askedFrame & 0xFFFFu) << kPromptSkipStampShift);
}

constexpr std::uint16_t SkipIntroStamp(std::uint32_t prompt)
{
	return static_cast<std::uint16_t>((prompt & kPromptSkipStampMask) >> kPromptSkipStampShift);
}

// GGPO's prediction window: p2p.cpp returns GGPO_ERRORCODE_PREDICTION_THRESHOLD instead of a frame when its peer is
// GGPO_MAX_PREDICTION_FRAMES behind (ggponet.h: 8), and the session stalls that frame. The wait is that window plus a
// margin; RollbackSession.cxx asserts the relation where ggponet.h is visible.
constexpr int kIntroSkipConfirmLag = 10;

// Whether both playing machines' players asked for the intro's skip.
constexpr bool IntroSkipAsked(const FrameInputs& inputs)
{
	for (const SfxtInput& machine : inputs.machine)
		if (!(machine.prompt & kPromptSkipIntro)) return false;
	return true;
}

// The decision `frame` plays with, from the frame's own synchronised inputs: both machines asked, and each ask is at
// least kIntroSkipConfirmLag old (16-bit ages: an ask may wrap while another does not, and the youngest decides).
constexpr bool IntroSkipDecision(const FrameInputs& inputs, int frame)
{
	if (!IntroSkipAsked(inputs)) return false;
	for (const SfxtInput& machine : inputs.machine) {
		const std::uint16_t age = static_cast<std::uint16_t>(static_cast<std::uint16_t>(frame) - SkipIntroStamp(machine.prompt));
		if (age < static_cast<std::uint16_t>(kIntroSkipConfirmLag)) return false;
	}
	return true;
}

// What a frame's synchronised words decide for the battle: the intro's skip, and what the WIN's rematch prompt answers
// (the library's Decide, gated by the battle's own held result in RematchPrompt). A replay carries the decisions
// themselves (FrameRecord), so a frame the battle ignores need not keep the words GGPO guessed for it.
constexpr FrameDecisions DecidedBy(const FrameInputs& inputs, int frame)
{
	return {IntroSkipDecision(inputs, frame), sf4e::rematch::Decide(inputs.machine[0].prompt, inputs.machine[1].prompt)};
}

} // namespace sfxt::netplay
