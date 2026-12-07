// The intro's skip as netplay decides it (src/netplay/IntroSkipPrompt.hxx, game/battle/IntroSkip): both playing
// machines must ask, each ask is stamped with the frame it was made on, the decision waits kIntroSkipConfirmLag frames
// past every ask, and the prompt bits never reach the game's pads. The wait is what makes a decision safe on frames the
// game ignores: a predicted prompt is a copy of the machine's last real input, which carries its real stamp, and GGPO's
// prediction window bounds how stale that copy can be, so both machines decide alike.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/IntroSkipPrompt.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

using sfxt::netplay::BattleFrame;
using sfxt::netplay::BattleInputs;
using sfxt::netplay::DecidedBy;
using sfxt::netplay::FrameInputs;
using sfxt::netplay::IntroSkipAsked;
using sfxt::netplay::IntroSkipDecision;
using sfxt::netplay::kIntroSkipConfirmLag;
using sfxt::netplay::kPromptSkipIntro;
using sfxt::netplay::SkipIntroPrompt;
using sfxt::netplay::SkipIntroStamp;

namespace {

// One machine's view of a frame: its own prompt and the other's (real or predicted).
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

// What a machine holds on `frame` in a two-machine session over a link whose peer is kWindow frames behind at worst: its
// own ask is real from its ask frame; the peer's is its last received input, so the peer's real ask from
// `ask + kWindow` on and nothing before it.
constexpr int kWindow = 8; // GGPO_MAX_PREDICTION_FRAMES (ggponet.h), tied to the wait by RollbackSession.cxx

int OwnAt(int askFrame, int frame) { return frame >= askFrame ? static_cast<int>(SkipIntroPrompt(static_cast<std::uint32_t>(askFrame))) : 0; }
int PeerAt(int askFrame, int frame)
{
	return frame - kWindow >= askFrame ? static_cast<int>(SkipIntroPrompt(static_cast<std::uint32_t>(askFrame))) : 0;
}

} // namespace

TEST_CASE("an ask carries the frame it was made on")
{
	const std::uint32_t prompt = SkipIntroPrompt(1234);
	CHECK((prompt & kPromptSkipIntro) != 0);
	CHECK_EQ(SkipIntroStamp(prompt), 1234);
	// The stamp's bits clear of the library's rematch bits.
	CHECK_EQ(prompt & 0x20000000u, 0u);
	CHECK_EQ(prompt & 0x40000000u, 0u);
}

TEST_CASE("the intro's skip needs both machines' ask")
{
	CHECK(IntroSkipAsked(Synced({SkipIntroPrompt(5), SkipIntroPrompt(8)})));
	CHECK_FALSE(IntroSkipAsked(Synced({SkipIntroPrompt(5), 0})));
	CHECK_FALSE(IntroSkipAsked(Synced({0, SkipIntroPrompt(8)})));
}

TEST_CASE("both asks on different frames decide exactly kIntroSkipConfirmLag past each")
{
	// P1 asked at 5, P2 at 8: the younger ask is P2's, so frame 17 is not enough and 18 is.
	const View real{SkipIntroPrompt(5), SkipIntroPrompt(8)};
	CHECK_FALSE(IntroSkipDecision(Synced(real), 8 + kIntroSkipConfirmLag - 1));
	CHECK(IntroSkipDecision(Synced(real), 8 + kIntroSkipConfirmLag));
	// Before P2's ask arrived, P1's view holds a prediction of P2 with no ask: no skip.
	const View beforeSecondAsk{SkipIntroPrompt(5), 0};
	for (int frame = 0; frame < 8 + kIntroSkipConfirmLag; ++frame) CHECK_FALSE(IntroSkipDecision(Synced(beforeSecondAsk), frame));
}

TEST_CASE("both machines decide alike on every frame across GGPO's prediction window")
{
	const std::array<std::pair<int, int>, 3> asks{{{5, 8}, {3, 60}, {0, 0}}};
	for (const auto& [askA, askB] : asks) {
		const int later = (std::max)(askA, askB);
		for (int frame = 0; frame <= later + kIntroSkipConfirmLag + 2 * kWindow; ++frame) {
			// P1's machine: its own ask real, P2's real or its last received input; P2's machine the mirror image.
			const FrameInputs fromP1 = Synced({static_cast<std::uint32_t>(OwnAt(askA, frame)),
			                                   static_cast<std::uint32_t>(PeerAt(askB, frame))});
			const FrameInputs fromP2 = Synced({static_cast<std::uint32_t>(PeerAt(askA, frame)),
			                                   static_cast<std::uint32_t>(OwnAt(askB, frame))});
			CHECK_EQ(IntroSkipDecision(fromP1, frame), IntroSkipDecision(fromP2, frame));
			if (frame < later + kIntroSkipConfirmLag) CHECK_FALSE(IntroSkipDecision(fromP1, frame));
			else CHECK(IntroSkipDecision(fromP1, frame));
		}
	}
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

TEST_CASE("asks on both sides of the stamp's wrap wait for the younger one")
{
	// Asked at 65535 and 2 (65538 wrapped): the younger ask is 2, so frame 12 is its tenth, and 11 is not.
	const View asks{SkipIntroPrompt(65535), SkipIntroPrompt(65538)};
	CHECK_FALSE(IntroSkipDecision(Synced(asks), 65547));
	CHECK(IntroSkipDecision(Synced(asks), 65548));
}

TEST_CASE("the prompt bits never reach the game's pads, and an ignored frame's pads are zero")
{
	const FrameInputs synced = Synced({SkipIntroPrompt(5), SkipIntroPrompt(8)}, 0x0010);
	const BattleFrame played = BattleInputs(synced, true, DecidedBy(synced, 8 + kIntroSkipConfirmLag));
	CHECK(played.decisions.introSkip);
	for (const sfxt::netplay::SfxtInput& machine : played.inputs.machine) {
		CHECK_EQ(machine.prompt, 0u);
		CHECK_EQ(machine.pad[0], 0);
	}
	const FrameInputs asking = Synced({SkipIntroPrompt(5), 0}, 0x0010);
	const BattleFrame fighting = BattleInputs(asking, false, DecidedBy(asking, 30));
	CHECK_FALSE(fighting.decisions.introSkip);
	for (const sfxt::netplay::SfxtInput& machine : fighting.inputs.machine) {
		CHECK_EQ(machine.prompt, 0u);
		CHECK_EQ(machine.pad[0], 0x0010);
	}
}
