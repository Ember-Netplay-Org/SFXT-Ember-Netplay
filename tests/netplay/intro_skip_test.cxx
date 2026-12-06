// The intro's skip as netplay decides it (src/netplay/SfxtInput.hxx, game/battle/IntroSkip): both playing machines
// must ask, each ask is stamped with the frame it was made on, the decision waits kIntroSkipConfirmLag frames past the
// later of the two, and the prompt bits never reach the game's pads. The wait is what makes a predicted prompt safe: a
// prediction copies the machine's last real input, so it carries a real ask's stamp, and by the decision frame both
// machines hold both stamps.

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
using sfxt::netplay::SkipIntroPrompt;
using sfxt::netplay::SkipIntroStamp;
using sfxt::netplay::SfxtInput;
using sfxt::netplay::kPromptSkipIntro;

namespace {

// One machine's view of a frame: its own prompt as it sent it, the other's as it got it (real or predicted).
struct View {
	std::uint32_t p1 = 0, p2 = 0;
};

FrameInputs Synced(const View& view, std::uint16_t pad = 0)
{
	FrameInputs inputs;
	inputs.machine[0].pad[0] = pad;
	inputs.machine[1].pad[0] = pad;
	inputs.machine[0].prompt = view.p1;
	inputs.machine[1].prompt = view.p2;
	return inputs;
}

} // namespace

TEST_CASE("an ask carries the frame it was made on")
{
	const std::uint32_t prompt = SkipIntroPrompt(1234);
	CHECK((prompt & kPromptSkipIntro) != 0);
	SfxtInput input;
	input.prompt = prompt;
	CHECK_EQ(SkipIntroStamp(input), 1234);
	// The stamp's bits clear of the library's rematch bits.
	CHECK_EQ(prompt & 0x20000000u, 0u);
	CHECK_EQ(prompt & 0x40000000u, 0u);
}

TEST_CASE("the intro's skip needs both machines' ask")
{
	View both;
	both.p1 = SkipIntroPrompt(5);
	both.p2 = SkipIntroPrompt(8);
	CHECK(IntroSkipAsked(Synced(both)));
	CHECK_FALSE(IntroSkipAsked(Synced({SkipIntroPrompt(5), 0})));
	CHECK_FALSE(IntroSkipAsked(Synced({0, SkipIntroPrompt(8)})));
	// An offline battle's single machine decides alone.
	CHECK(IntroSkipAsked(Synced({SkipIntroPrompt(5), 0}), 1));
	CHECK_FALSE(IntroSkipAsked(Synced({0, 0}), 1));
}

TEST_CASE("both asks on different frames decide exactly kIntroSkipConfirmLag past the later")
{
	// P1 asked at 5, P2 at 8: the later ask is P2's.
	const View real{SkipIntroPrompt(5), SkipIntroPrompt(8)};
	CHECK_FALSE(IntroSkipDecision(Synced(real), 5 + kIntroSkipConfirmLag));
	CHECK(IntroSkipDecision(Synced(real), 8 + kIntroSkipConfirmLag));
	// Before P2's ask is known, P1's view holds a prediction of P2 (its last real input, no ask yet): no skip.
	const View beforeSecondAsk{SkipIntroPrompt(5), 0};
	for (int frame = 0; frame < 8 + kIntroSkipConfirmLag; ++frame) CHECK_FALSE(IntroSkipDecision(Synced(beforeSecondAsk), frame));
}

TEST_CASE("a predicted copy of the other machine's prompt decides like the real one")
{
	// P1 asked at 5, P2 at 8. GGPO predicts a remote prompt by repeating the last one received, so a predicted ask is a
	// copy of a real one and carries its stamp: the decision cannot tell a prediction from the real input.
	const std::uint32_t ownP1 = SkipIntroPrompt(5), ownP2 = SkipIntroPrompt(8);
	// At the decision frame each machine's frame carries its own ask for real and the other's as a copy: the same two
	// values, so both machines decide alike.
	const View p1Frame{ownP1, ownP2};
	const View p2Frame{ownP1, ownP2};
	CHECK(IntroSkipDecision(Synced(p1Frame), 8 + kIntroSkipConfirmLag));
	CHECK(IntroSkipDecision(Synced(p2Frame), 8 + kIntroSkipConfirmLag));
	// A prediction of P2 before its ask arrived (P2's last input, no bit) cannot decide; once the ask arrives it can.
	const View beforeAsk{ownP1, 0};
	CHECK_FALSE(IntroSkipDecision(Synced(beforeAsk), 8 + kIntroSkipConfirmLag));
}

TEST_CASE("one player's ask leaves the intro playing")
{
	const View one{SkipIntroPrompt(5), 0};
	for (int frame = 0; frame < 200; ++frame) CHECK_FALSE(IntroSkipDecision(Synced(one), frame));
}

TEST_CASE("the stamp's arithmetic wraps at 16 bits")
{
	// Asked at 65530 and 65533; frame 65543 is 10 past the later ask (65543 & 0xFFFF = 7).
	const View asks{SkipIntroPrompt(65530), SkipIntroPrompt(65533)};
	CHECK_FALSE(IntroSkipDecision(Synced(asks), 65542));
	CHECK(IntroSkipDecision(Synced(asks), 65543));
	CHECK(IntroSkipDecision(Synced(asks), 7));
}

TEST_CASE("asks on both sides of the stamp's wrap wait for the later one")
{
	// Asked at 65535 and 2 (65538 wrapped): the later ask is 2, so frame 12 is its tenth, and 11 is not.
	const View asks{SkipIntroPrompt(65535), SkipIntroPrompt(65538)};
	CHECK_FALSE(IntroSkipDecision(Synced(asks), 65547));
	CHECK(IntroSkipDecision(Synced(asks), 65548));
}

TEST_CASE("the prompt bits never reach the game's pads, and an ignored frame's pads are zero")
{
	FrameInputs synced = Synced({SkipIntroPrompt(5), SkipIntroPrompt(8)}, 0x0010);
	const BattleFrame played = GameInputs(synced, true, true);
	CHECK(played.introSkip);
	for (int machine = 0; machine < kMaxMachines; ++machine) {
		CHECK_EQ(played.inputs.machine[static_cast<std::size_t>(machine)].prompt, 0u);
		CHECK_EQ(played.inputs.machine[static_cast<std::size_t>(machine)].pad[0], 0);
	}
	const BattleFrame fighting = GameInputs(Synced({SkipIntroPrompt(5), SkipIntroPrompt(8)}, 0x0010), false, false);
	CHECK_FALSE(fighting.introSkip);
	for (int machine = 0; machine < kMaxMachines; ++machine) {
		CHECK_EQ(fighting.inputs.machine[static_cast<std::size_t>(machine)].prompt, 0u);
		CHECK_EQ(fighting.inputs.machine[static_cast<std::size_t>(machine)].pad[0], 0x0010);
	}
}

namespace {

// `frames` frames of a mock battle where `asking` machines' asks are stamped at `askFrame`; the first frame skipped and
// the frames the battle saw skipped.
struct Playing {
	int firstSkip = -1;
	int skips = 0;
};

Playing Play(unsigned asking, int askFrame, int frames)
{
	MockBattle game;
	Playing playing;
	for (int frame = 0; frame < frames; ++frame) {
		const std::uint32_t prompt = frame >= askFrame ? SkipIntroPrompt(static_cast<std::uint32_t>(askFrame)) : 0;
		FrameInputs inputs;
		if (asking & 1u) inputs.machine[0].prompt = prompt;
		if (asking & 2u) inputs.machine[1].prompt = prompt;
		const bool skip = IntroSkipDecision(inputs, frame);
		if (skip && playing.firstSkip < 0) playing.firstSkip = frame;
		if (skip) ++playing.skips;
		game.Advance(GameInputs(inputs, game.InputsIgnored(), skip), FramePass::Live);
	}
	CHECK_EQ(game.InputViolations(), 0);
	CHECK_EQ(game.IntroSkips(), playing.skips);
	return playing;
}

} // namespace

TEST_CASE("both players' asks skip the intro kIntroSkipConfirmLag frames past the later")
{
	const Playing both = Play(3, 5, 80);
	CHECK_EQ(both.firstSkip, 5 + kIntroSkipConfirmLag);
	CHECK_EQ(both.skips, 80 - (5 + kIntroSkipConfirmLag));
}

TEST_CASE("one player's ask plays the intro out")
{
	const Playing one = Play(1, 5, 80);
	CHECK_EQ(one.firstSkip, -1);
	CHECK_EQ(one.skips, 0);
}
