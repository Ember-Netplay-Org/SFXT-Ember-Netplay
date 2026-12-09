// The intro's skip as netplay decides it (src/netplay/IntroSkipPrompt.hxx, ConfirmedPrompts.hxx, game/battle/DemoSkips):
// both playing machines must ask, a frame carrying this machine's ask plays on confirmed inputs only, and the prompt
// bits never reach the game's pads. On a frame the game ignores the other machine's word may be any stale guess of
// GGPO's; the two rules leave no frame where that guess decides.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/ConfirmedPrompts.hxx"

#include <cstdint>

using sfxt::netplay::BattleFrame;
using sfxt::netplay::BattleInputs;
using sfxt::netplay::DecidedBy;
using sfxt::netplay::FrameInputs;
using sfxt::netplay::IntroSkipDecision;
using sfxt::netplay::kPromptSkipIntro;
using sfxt::netplay::SentPrompts;

namespace {

FrameInputs Synced(std::uint32_t p1, std::uint32_t p2, std::uint16_t pad = 0)
{
	FrameInputs inputs;
	inputs.machine[0].pad[0] = pad;
	inputs.machine[1].pad[0] = pad;
	inputs.machine[0].prompt = p1;
	inputs.machine[1].prompt = p2;
	return inputs;
}

std::uint32_t Ask(bool asked) { return asked ? kPromptSkipIntro : 0; }

} // namespace

TEST_CASE("the intro's skip needs both machines' ask")
{
	CHECK(IntroSkipDecision(Synced(kPromptSkipIntro, kPromptSkipIntro)));
	CHECK_FALSE(IntroSkipDecision(Synced(kPromptSkipIntro, 0)));
	CHECK_FALSE(IntroSkipDecision(Synced(0, kPromptSkipIntro)));
	CHECK_FALSE(IntroSkipDecision(Synced(0, 0)));
	// The ask's bit clear of the library's rematch bits.
	CHECK_EQ(kPromptSkipIntro & 0x60000000u, 0u);
}

TEST_CASE("a frame this machine asks on plays on confirmed inputs; one it does not ask on never waits")
{
	SentPrompts sent;
	sent.Sent(12, kPromptSkipIntro | 0x10u); // played on frame 12 (added on 10 at delay 2)
	sent.Sent(13, 0x10u);                     // another bit: no decision reads it
	CHECK(sent.Deciding(12));
	CHECK_FALSE(sent.Deciding(13));
	CHECK_FALSE(sent.Deciding(11)); // nothing sent for it: the delay's first frames
	CHECK_FALSE(sent.Deciding(12 + 16)); // a frame the ring has not reached reads none, not frame 12's word
}

TEST_CASE("both machines decide alike whatever GGPO guessed for an unconfirmed frame")
{
	// Each machine's own ask, the other's real word and whatever stale word GGPO hands for it: a machine whose own word
	// asks plays the frame on confirmed inputs (the real word); one whose word does not may read any guess.
	for (int a = 0; a < 2; ++a) {
		for (int b = 0; b < 2; ++b) {
			for (int guessOfB = 0; guessOfB < 2; ++guessOfB) {
				for (int guessOfA = 0; guessOfA < 2; ++guessOfA) {
					const std::uint32_t seenByA = a ? Ask(b) : Ask(guessOfB);
					const std::uint32_t seenByB = b ? Ask(a) : Ask(guessOfA);
					const bool onA = IntroSkipDecision(Synced(Ask(a), seenByA));
					const bool onB = IntroSkipDecision(Synced(seenByB, Ask(b)));
					CHECK_EQ(onA, onB);
					CHECK_EQ(onA, a && b);
				}
			}
		}
	}
}

TEST_CASE("the prompt bits never reach the game's pads, and an ignored frame's pads are zero")
{
	const FrameInputs synced = Synced(kPromptSkipIntro, kPromptSkipIntro, 0x0010);
	const BattleFrame played = BattleInputs(synced, true, DecidedBy(synced));
	CHECK(played.decisions.introSkip);
	for (const sfxt::netplay::SfxtInput& machine : played.inputs.machine) {
		CHECK_EQ(machine.prompt, 0u);
		CHECK_EQ(machine.pad[0], 0);
	}
	const FrameInputs asking = Synced(kPromptSkipIntro, 0, 0x0010);
	const BattleFrame fighting = BattleInputs(asking, false, DecidedBy(asking));
	CHECK_FALSE(fighting.decisions.introSkip);
	for (const sfxt::netplay::SfxtInput& machine : Playing(fighting.inputs)) {
		CHECK_EQ(machine.prompt, 0u);
		CHECK_EQ(machine.pad[0], 0x0010);
	}
}
