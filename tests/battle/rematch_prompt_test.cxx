// The rematch prompt over a game's WIN (src/netplay/RematchPrompt.hxx): what the frame's prompt words decide, and when
// the WIN is held. The bits are the library's (common/RematchInput.hxx), the same both machines read on a frame.

#include "netplay/RematchPrompt.hxx"
#include "netplay/SfxtInput.hxx"

#include <source_location>

#include "test_support.hxx"

using sfxt::netplay::RematchPrompt;
namespace rematch = sf4e::rematch;

namespace {

RematchPrompt Offered() {
	RematchPrompt prompt;
	prompt.Result(true);
	return prompt;
}

// No result held: every frame is Run, nothing is due, and the WIN is not held.
void WithoutAResultNothingIsOffered() {
	RematchPrompt prompt;
	CHECK_EQ(prompt.Frame(rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run);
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
	CHECK_EQ(prompt.Frame(0, 0), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
}

// Either fighter still asked holds the WIN; their choice alone does not end it.
void EitherAskingHolds() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(prompt.Frame(rematch::AskingBit, 0), rematch::Win::Hold);
	CHECK_EQ(prompt.Frame(rematch::ChoiceBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 1u);
}

// Both chose: End, and the next game starts in the battle.
void BothChoseEnds() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(prompt.Frame(rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End);
	CHECK_EQ(prompt.Choices(), 3u);
}

// A result the room does not offer for (a set's last game, Instant rematch off) closes the prompt at once.
void AnUnopenedResultDoesNotHold() {
	RematchPrompt prompt;
	prompt.Result(false);
	CHECK_FALSE(prompt.Due());
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Frame(rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run);
	CHECK_EQ(prompt.Choices(), 0u);
}

// The next game of the same battle is a new result: its own frames decide again.
void EachGameDecidesForItself() {
	RematchPrompt prompt = Offered();
	CHECK_EQ(prompt.Frame(rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End);
	prompt.Result(true);
	CHECK_EQ(prompt.Decision(), rematch::Win::Hold);
	CHECK_EQ(prompt.Choices(), 0u);
	CHECK_EQ(prompt.Frame(0, rematch::AskingBit), rematch::Win::Hold);
}

// The bits ride beside the pads and never reach the game: the frame's prompts are read before GameInputs clears them from
// what Advance is given, which is what lets the decision be the frame's.
void PromptsTravelBesideTheGameInputs() {
	sfxt::netplay::FrameInputs synced;
	synced.machine[0].pad[0] = 0x40;
	synced.machine[0].prompt = rematch::ChoiceBit;
	const sfxt::netplay::FramePrompts prompts = sfxt::netplay::PromptsOf(synced);
	CHECK_EQ(prompts.machine[0], rematch::ChoiceBit);
	const sfxt::netplay::FrameInputs played = sfxt::netplay::GameInputs(synced, false);
	CHECK_EQ(played.machine[0].prompt, 0u);
	CHECK_EQ(played.machine[0].pad[0], 0x40);
}

} // namespace

TEST_CASE("the rematch prompt decides from the frame's prompt words")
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
