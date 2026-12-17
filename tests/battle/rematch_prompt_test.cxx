// The rematch prompt over a game's WIN (src/netplay/RematchPrompt.hxx): what a frame's two words decide, and when the WIN
// is held. The bits are the library's (common/RematchInput.hxx), the same both machines read on a frame; the decision is
// made from a frame's words once (netplay/ConfirmedPrompts.hxx's DecidedBy) and the prompt keeps it.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "netplay/ConfirmedPrompts.hxx"
#include "netplay/RematchPrompt.hxx"
#include "netplay/SfxtInput.hxx"

#include <doctest/doctest.h>

using sfxt::netplay::RematchPrompt;
using sfxt::netplay::Scene;
namespace rematch = sf4e::rematch;

namespace {

sfxt::netplay::FrameInputs Words(unsigned machine0, unsigned machine1)
{
	sfxt::netplay::FrameInputs inputs;
	inputs.machine[0].prompt = machine0;
	inputs.machine[1].prompt = machine1;
	return inputs;
}

// One frame as the session plays it: the decision the two words make, and the choices the WIN shows.
rematch::Win Frame(RematchPrompt& prompt, unsigned machine0, unsigned machine1)
{
	const sfxt::netplay::FrameInputs words = Words(machine0, machine1);
	const auto confirmed = sfxt::netplay::DecidedBy(words, Scene::None);
	return prompt.Frame(confirmed.decisions.rematch, confirmed.rematchChoices);
}

// Before any frame the prompt runs: nothing holds a WIN no word has asked to hold.
void APromptStartsRunning() {
	RematchPrompt prompt;
	CHECK_EQ(prompt.Decision(), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 0u);
}

// Neither word carries a bit: Run, the WIN may leave.
void NoBitsIsRun() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, 0, 0), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
}

// One machine's bits alone decide nothing: the other machine's word there may be GGPO's stale guess, so a decision
// either machine could make without the other's real word is never one that changes the simulation.
void OneMachineAloneDecidesNothing() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, rematch::AskingBit, 0), rematch::Win::Run);
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, 0), rematch::Win::Run);
	CHECK_EQ(Frame(prompt, 0, rematch::ChoiceBit | rematch::AskingBit), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 0u); // Run does not confirm the other machine's choice
}

// Both on the prompt holds the WIN; one choice alone does not end it.
void BothOnThePromptHolds() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, rematch::AskingBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 1u);
}

// Both chose: End, and the next game starts in the battle.
void BothChoseEnds() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 3u);
}

// The decision is exactly the two words': every pair of words decides the same whichever machine reads it, and a word
// no machine sent (a guess of 0) can only make a frame Run.
void TheDecisionIsSymmetricInTheWords() {
	const unsigned words[] = {0u, rematch::AskingBit, rematch::ChoiceBit, rematch::AskingBit | rematch::ChoiceBit};
	for (const unsigned a : words)
		for (const unsigned b : words) {
			CHECK_EQ(sfxt::netplay::RematchDecision(Words(a, b)), sfxt::netplay::RematchDecision(Words(b, a)));
			if (!a || !b) CHECK_EQ(sfxt::netplay::RematchDecision(Words(a, b)), rematch::Win::Run);
		}
}

// A replay's frame carries its decision: the prompt keeps what the record says, with no words behind it.
void ARecordedDecisionIsKept() {
	RematchPrompt prompt;
	CHECK_EQ(prompt.Frame(rematch::Win::Hold, 0), rematch::Win::Hold);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Frame(rematch::Win::End, 0), rematch::Win::End);
}

// A game that refused the Restart runs every WIN after it and clears choices immediately and on every later frame.
void ARefusedRestartRunsFromThenOn() {
	RematchPrompt prompt;
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 1u);
	prompt.Refuse();
	CHECK_EQ(prompt.Decision(), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 0u);
	CHECK_EQ(Frame(prompt, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run);
	CHECK_FALSE(prompt.Holding());
	CHECK_EQ(prompt.Choices(), 0u);
	// Run never keeps stale choices even if passed non-zero directly.
	RematchPrompt direct;
	CHECK_EQ(direct.Frame(rematch::Win::Run, 3u), rematch::Win::Run);
	CHECK_EQ(direct.Choices(), 0u);
}

// A hold that lets go (a fighter left the prompt: their time ran out, or they went back to the room) is over
// (PromptGates): the gate that decides Run after a gate that held, and every gate after it, decides Run whatever its
// words, and Over tells the machines to send no more bits. A rollback's replay of a gate reads its over from the gate
// before it, as its first play did, so the replay undoes an over its real words do not make.
void AHoldThatLetsGoIsOver() {
	constexpr int kGate = sfxt::netplay::kPromptGateFrames;
	sfxt::netplay::PromptGates gates;
	const auto at = [&](int frame, unsigned machine0, unsigned machine1) {
		return gates.Decide(frame, Words(machine0, machine1), Scene::None)->decisions.rematch;
	};
	CHECK_EQ(at(0, rematch::AskingBit, 0), rematch::Win::Run); // not every prompt open yet: not over
	CHECK_FALSE(gates.Over());
	CHECK_EQ(at(kGate, rematch::AskingBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK_EQ(at(2 * kGate, rematch::ChoiceBit, 0), rematch::Win::Run);
	CHECK(gates.Over());
	CHECK_EQ(at(2 * kGate + 1, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::Run); // its frames
	const auto afterOver = gates.Decide(3 * kGate, Words(rematch::ChoiceBit, rematch::ChoiceBit), Scene::None);
	REQUIRE(afterOver);
	CHECK_EQ(afterOver->decisions.rematch, rematch::Win::Run); // and every gate after it
	CHECK_EQ(afterOver->rematchChoices, 0u);
	CHECK(gates.Over());
	// A rollback replays gate 2 with the word that came for real (the other still on the prompt): not over from it on.
	CHECK_EQ(at(2 * kGate, rematch::ChoiceBit, rematch::AskingBit), rematch::Win::Hold);
	CHECK_FALSE(gates.Over());
	CHECK_EQ(at(3 * kGate, rematch::ChoiceBit, rematch::ChoiceBit), rematch::Win::End); // a hold that ends is not over
	CHECK_FALSE(gates.Over());
	constexpr auto intro = sfxt::netplay::Scene::Intro;
	const auto watching = sfxt::netplay::SceneWord(intro, false);
	CHECK_FALSE(gates.Decide(3 * kGate + 1, Words(0, 0), intro)->decisions.introSkip);
	CHECK_FALSE(gates.Decide(4 * kGate, Words(watching, watching), intro)->decisions.introSkip);
	CHECK(gates.Decide(5 * kGate, Words(watching, sfxt::netplay::SceneWord(intro, true)), intro)->decisions.introSkip);
}

// A frame whose gate is not kept cannot be decided: the session fails rather than playing Run.
void AFrameWithoutItsGateIsLost() {
	sfxt::netplay::PromptGates gates;
	CHECK_FALSE(gates.Decide(5, Words(0, 0), Scene::None).has_value());                                   // no gate 0 yet
	CHECK_FALSE(gates.Decide(sfxt::netplay::kPromptGateFrames, Words(0, 0), Scene::None).has_value());    // gate 1 without gate 0
	CHECK(gates.Decide(0, Words(0, 0), Scene::None).has_value());
	CHECK_FALSE(gates.Decide(3 * sfxt::netplay::kPromptGateFrames - 1, Words(0, 0), Scene::None).has_value()); // gate 2 never decided
}

// Live UI choices are split from serialized FrameDecisions by construction; neither predicted choices nor raw prompts
// can change the WIN between gates.
void PromptsTravelBesideTheGameInputs() {
	sfxt::netplay::PromptGates gates;
	const auto held = gates.Decide(0, Words(rematch::ChoiceBit, rematch::AskingBit), Scene::None);
	REQUIRE(held);
	CHECK_EQ(held->decisions.rematch, rematch::Win::Hold);
	CHECK_EQ(held->rematchChoices, 1u);
	const auto guessed = gates.Decide(1, Words(rematch::ChoiceBit, rematch::ChoiceBit), Scene::None);
	REQUIRE(guessed);
	CHECK_EQ(guessed->decisions.rematch, rematch::Win::Hold);
	CHECK_EQ(guessed->rematchChoices, 1u);
	sfxt::netplay::FrameInputs synced;
	synced.machine[0].pad[0] = 0x40;
	synced.machine[0].prompt = rematch::ChoiceBit;
	synced.machine[1].prompt = rematch::ChoiceBit;
	const sfxt::netplay::BattleFrame frame = sfxt::netplay::BattleInputs(synced, false, sfxt::netplay::DecidedBy(synced, Scene::None));
	CHECK_EQ(frame.rematchChoices, 3u);
	const sfxt::netplay::FrameRecord recorded = sfxt::netplay::RecordOf(frame);
	CHECK(recorded.decisions == frame.decisions);
	CHECK_EQ(sfxt::netplay::ReplayFrame(recorded).rematchChoices, 0u);
	CHECK_EQ(frame.inputs.machine[0].prompt, 0u);
	CHECK_EQ(frame.inputs.machine[0].pad[0], 0x40);
	CHECK_EQ(frame.decisions.rematch, rematch::Win::End);
}

} // namespace

TEST_CASE("the rematch prompt keeps the frame's decision")
{
	APromptStartsRunning();
	NoBitsIsRun();
	OneMachineAloneDecidesNothing();
	BothOnThePromptHolds();
	BothChoseEnds();
	TheDecisionIsSymmetricInTheWords();
	ARecordedDecisionIsKept();
	ARefusedRestartRunsFromThenOn();
	AHoldThatLetsGoIsOver();
	AFrameWithoutItsGateIsLost();
}

TEST_CASE("the prompt bits travel beside the game's inputs")
{
	PromptsTravelBesideTheGameInputs();
}
