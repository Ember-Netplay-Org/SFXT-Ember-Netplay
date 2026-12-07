// The rematch prompt over a game's WIN (src/netplay/RematchPrompt.hxx): what the frame's decision is, and when the WIN is
// held. The bits are the library's (common/RematchInput.hxx), the same both machines read on a frame; the decision is
// made from a frame's words once (netplay/IntroSkipPrompt.hxx's DecidedBy) and the prompt keeps it.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "netplay/IntroSkipPrompt.hxx"
#include "netplay/RematchPrompt.hxx"
#include "netplay/SfxtInput.hxx"

#include <doctest/doctest.h>

using sfxt::netplay::RematchPrompt;
namespace rematch = sf4e::rematch;

namespace {

RematchPrompt Offered() {
	RematchPrompt prompt;
	prompt.Result(true);
	return prompt;
}

// One frame as the session plays it: the decision the two words make, and the choices the WIN shows.
rematch::Win Frame(RematchPrompt& prompt, unsigned machine0, unsigned machine1)
{
	unsigned choices = 0;
	if (machine0 & rematch::ChoiceBit) choices |= 1u;
	if (machine1 & rematch::ChoiceBit) choices |= 2u;
	return prompt.Frame(rematch::Decide(machine0, machine1), choices);
}

// No result held: every frame is Run, nothing is due, and the WIN is not held.
void WithoutAResultNothingIsOffered() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run);
	CHECK_FALSE(prompt.Due());
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 0u);
}

// A taken result the room offers opens the prompt: Hold until a frame says otherwise, so the WIN is never cut before the
// fighters have been asked.
void AnOfferedResultOpensHeld() {
	RematchPrompt prompt = Offered();
	CHECK(prompt.Due());
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Decision(), rematch::Win::Hold);
}

// Neither fighter answering yet is Run once the asking time is over (their bits are gone): the WIN may leave.
void NoBitsIsRun() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(Frame(prompt, 0, 0), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
}

// Either fighter still asked holds the WIN; their choice alone does not end it.
void EitherAskingHolds() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(Frame(prompt, rematch::AskingBit, 0), rematch::Win::Hold);
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 1u);
}

// Both chose: End, and the next game starts in the battle.
void BothChoseEnds() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End);
	CHECK_EQ(prompt.Choices(), 3u);
}

// A result the room does not offer for (a set's last game, Instant rematch off) closes the prompt at once.
void AnUnopenedResultDoesNotHold() {
	RematchPrompt prompt;
	prompt.Result(false);
	CHECK_FALSE(prompt.Due());
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run);
	CHECK_EQ(prompt.Choices(), 0u);
}

// The next game of the same battle is a new result: its own frames decide again.
void EachGameDecidesForItself() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End);
	prompt.Result(true);
	CHECK_EQ(prompt.Decision(), rematch::Win::Hold);
	CHECK_EQ(prompt.Choices(), 0u);
	CHECK_EQ(Frame(prompt, 0, rematch::AskingBit), rematch::Win::Hold);
}

// The bits ride beside the pads and never reach the game: a frame is shaped once, its prompts kept beside the pads it
// gives the game, which is what lets the decision be the frame's.
void PromptsTravelBesideTheGameInputs() {
	sfxt::netplay::FrameInputs synced;
	synced.machine[0].pad[0] = 0x40;
	synced.machine[0].prompt = rematch::ChoiceBit;
	synced.machine[1].prompt = rematch::ChoiceBit;
	const sfxt::netplay::BattleFrame frame = sfxt::netplay::BattleInputs(synced, false, sfxt::netplay::DecidedBy(synced, 0));
	CHECK_EQ(frame.prompts.machine[0], rematch::ChoiceBit);
	CHECK_EQ(frame.inputs.machine[0].prompt, 0u);
	CHECK_EQ(frame.inputs.machine[0].pad[0], 0x40);
	CHECK_EQ(frame.decisions.rematch, rematch::Win::End);
}

} // namespace

TEST_CASE("the rematch prompt keeps the frame's decision")
{
	WithoutAResultNothingIsOffered();
	AnOfferedResultOpensHeld();
	NoBitsIsRun();
	EitherAskingHolds();
	BothChoseEnds();
	AnUnopenedResultDoesNotHold();
	EachGameDecidesForItself();
}

TEST_CASE("the prompt bits travel beside the game's inputs")
{
	PromptsTravelBesideTheGameInputs();
}
