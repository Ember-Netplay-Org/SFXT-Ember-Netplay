// The intro's skip as netplay decides it (src/netplay/SfxtInput.hxx, game/battle/IntroSkip): both playing machines
// must ask, the decision is read from a frame every machine has confirmed (kIntroSkipConfirmLag behind the frame it
// skips), and the prompt bits never reach the game's pads on any frame.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/MockBattle.hxx"
#include "netplay/SfxtInput.hxx"

#include <vector>

using sfxt::netplay::BattleFrame;
using sfxt::netplay::FrameInputs;
using sfxt::netplay::GameInputs;
using sfxt::netplay::IntroSkipAsked;
using sfxt::netplay::IntroSkipDecision;
using sfxt::netplay::kIntroSkipConfirmLag;
using sfxt::netplay::kMaxMachines;
using sfxt::netplay::kPromptSkipIntro;

namespace {

FrameInputs Ask(bool p1, bool p2, std::uint16_t pad = 0)
{
	FrameInputs inputs;
	inputs.machine[0].pad[0] = pad;
	inputs.machine[1].pad[0] = pad;
	if (p1) inputs.machine[0].prompt |= kPromptSkipIntro;
	if (p2) inputs.machine[1].prompt |= kPromptSkipIntro;
	return inputs;
}

// `frames` frames of a mock battle with `asking` machines' asks set on every frame; the first frame skipped and the
// frames the battle saw skipped.
struct Playing {
	int firstSkip = -1;
	int skips = 0;
};

Playing Play(unsigned asking, int frames)
{
	MockBattle game;
	std::vector<FrameInputs> sent(static_cast<std::size_t>(frames));
	Playing playing;
	for (int frame = 0; frame < frames; ++frame) {
		const FrameInputs inputs = Ask((asking & 1u) != 0, (asking & 2u) != 0);
		const FrameInputs* confirmed = frame >= kIntroSkipConfirmLag ? &sent[static_cast<std::size_t>(frame - kIntroSkipConfirmLag)] : nullptr;
		const bool skip = IntroSkipDecision(confirmed);
		if (skip && playing.firstSkip < 0) playing.firstSkip = frame;
		if (skip) ++playing.skips;
		game.Advance(GameInputs(inputs, game.InputsIgnored(), skip), FramePass::Live);
		sent[static_cast<std::size_t>(frame)] = inputs;
	}
	CHECK_EQ(game.InputViolations(), 0);
	CHECK_EQ(game.IntroSkips(), playing.skips);
	return playing;
}

} // namespace

TEST_CASE("the intro's skip needs both machines' ask")
{
	CHECK(IntroSkipAsked(Ask(true, true)));
	CHECK_FALSE(IntroSkipAsked(Ask(true, false)));
	CHECK_FALSE(IntroSkipAsked(Ask(false, true)));
	CHECK_FALSE(IntroSkipAsked(Ask(false, false)));
	// An offline battle's single machine decides alone.
	CHECK(IntroSkipAsked(Ask(true, false), 1));
	CHECK_FALSE(IntroSkipAsked(Ask(false, false), 1));
}

TEST_CASE("the decision is read from the frame every machine has confirmed")
{
	CHECK_FALSE(IntroSkipDecision(nullptr));
	FrameInputs confirmed = Ask(true, true);
	confirmed.machine[0].prompt = 0;
	CHECK_FALSE(IntroSkipDecision(&confirmed));
	confirmed = Ask(true, true);
	CHECK(IntroSkipDecision(&confirmed));
}

TEST_CASE("the prompt bits never reach the game's pads, and an ignored frame's pads are zero")
{
	FrameInputs synced = Ask(true, true, 0x0010);
	const BattleFrame played = GameInputs(synced, true, true);
	CHECK(played.introSkip);
	for (int machine = 0; machine < kMaxMachines; ++machine) {
		CHECK_EQ(played.inputs.machine[static_cast<std::size_t>(machine)].prompt, 0u);
		CHECK_EQ(played.inputs.machine[static_cast<std::size_t>(machine)].pad[0], 0);
	}
	const BattleFrame fighting = GameInputs(Ask(true, true, 0x0010), false, false);
	CHECK_FALSE(fighting.introSkip);
	for (int machine = 0; machine < kMaxMachines; ++machine) {
		CHECK_EQ(fighting.inputs.machine[static_cast<std::size_t>(machine)].prompt, 0u);
		CHECK_EQ(fighting.inputs.machine[static_cast<std::size_t>(machine)].pad[0], 0x0010);
	}
}

TEST_CASE("both players' asks skip the intro kIntroSkipConfirmLag frames after the first")
{
	const Playing both = Play(3, 80);
	CHECK_EQ(both.firstSkip, kIntroSkipConfirmLag);
	CHECK_EQ(both.skips, 80 - kIntroSkipConfirmLag);
}

TEST_CASE("one player's ask leaves the intro playing")
{
	const Playing one = Play(1, 80);
	CHECK_EQ(one.firstSkip, -1);
	CHECK_EQ(one.skips, 0);
}
