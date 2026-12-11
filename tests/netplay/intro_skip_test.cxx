// The intro's skip as netplay decides it (src/netplay/IntroSkipPrompt.hxx, ConfirmedPrompts.hxx, game/battle/DemoSkips):
// both playing machines must ask, the words decide on gate frames only, a gate carrying this machine's ask plays on
// confirmed inputs only, and the prompt bits never reach the game's pads. On a frame the game ignores the other
// machine's word may be any stale guess of GGPO's; the rules leave no frame where that guess decides.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/ConfirmedPrompts.hxx"

#include <cstdint>

using sfxt::netplay::BattleFrame;
using sfxt::netplay::BattleInputs;
using sfxt::netplay::DecidedBy;
using sfxt::netplay::FrameInputs;
using sfxt::netplay::IntroSkipDecision;
using sfxt::netplay::kPromptGateFrames;
using sfxt::netplay::kPromptSkipIntro;
using sfxt::netplay::PromptGates;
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

TEST_CASE("a gate this machine asks on plays on confirmed inputs; any other frame never waits")
{
	constexpr int kGate = 2 * kPromptGateFrames;
	SentPrompts sent;
	sent.Sent(kGate, kPromptSkipIntro | 0x10u);     // played on the gate (added two frames before at delay 2)
	sent.Sent(kGate + 1, kPromptSkipIntro);         // asks too, but no gate: it plays at once
	sent.Sent(kGate + kPromptGateFrames, 0x10u);    // the next gate, another bit: no decision reads it
	CHECK(sent.Deciding(kGate));
	CHECK_FALSE(sent.Deciding(kGate + 1));
	CHECK_FALSE(sent.Deciding(kGate + kPromptGateFrames));
	CHECK_FALSE(sent.Deciding(kGate - kPromptGateFrames)); // nothing sent for it: the delay's first frames
	CHECK_FALSE(sent.Deciding(kGate + 16 * kPromptGateFrames)); // a frame the ring has not reached reads none
}

TEST_CASE("every frame plays its gate's decision, also in a rollback's replay")
{
	const FrameInputs both = Synced(kPromptSkipIntro, kPromptSkipIntro), one = Synced(kPromptSkipIntro, 0);
	PromptGates gates;
	CHECK_FALSE(gates.Decide(0, one)->introSkip);   // a gate: one machine asked
	CHECK_FALSE(gates.Decide(1, both)->introSkip);  // its words between gates decide nothing
	CHECK_FALSE(gates.Decide(kPromptGateFrames - 1, both)->introSkip);
	CHECK(gates.Decide(kPromptGateFrames, both)->introSkip); // the next gate: both asked
	CHECK(gates.Decide(kPromptGateFrames + 1, one)->introSkip); // its frames keep the gate's decision
	CHECK(gates.Decide(kPromptGateFrames + 5, one)->introSkip);
	// A rollback replays from the gate's frames: each reads its own gate's decision, not the latest one's.
	CHECK_FALSE(gates.Decide(2 * kPromptGateFrames, one)->introSkip);
	CHECK(gates.Decide(kPromptGateFrames + 7, both)->introSkip);
	// A rollback that replays the gate itself decides it again from the words it replays.
	CHECK_FALSE(gates.Decide(kPromptGateFrames, one)->introSkip);
	CHECK_FALSE(gates.Decide(kPromptGateFrames + 1, both)->introSkip);
	// A frame whose gate was never decided (a session starts on gate 0, so this never happens) is lost, not played Run.
	CHECK_FALSE(PromptGates{}.Decide(5, both).has_value());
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
