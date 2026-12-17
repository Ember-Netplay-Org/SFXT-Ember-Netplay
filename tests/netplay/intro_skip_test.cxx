// A player can request the current scene's skip. No input means no skip.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/ConfirmedPrompts.hxx"

#include <cstdint>

using namespace sfxt::netplay;

namespace {

FrameInputs Watching(Scene scene, int players = 2) {
	FrameInputs inputs;
	inputs.machines = players;
	for (int i = 0; i < players; ++i) inputs.machine[i].prompt = SceneWord(scene, false);
	return inputs;
}

} // namespace

TEST_CASE("without Start every scene plays; any one fighter can skip for everyone") {
	for (const auto scene : {Scene::Intro, Scene::Floor}) {
		for (int players : {2, 3, 4}) {
			const auto idle = Watching(scene, players);
			CHECK(RequestedSkip(idle) == Scene::None);
			for (int p = 0; p < players; ++p) {
				auto one = idle;
				one.machine[p].prompt = SceneWord(scene, true);
				CHECK(RequestedSkip(one) == scene);
				one.machine[(p + 1) % players].prompt = 0;
				CHECK(RequestedSkip(one) == Scene::None);
				one.machine[(p + 1) % players].prompt = SceneWord(scene == Scene::Intro ? Scene::Floor : Scene::Intro, true);
				CHECK(RequestedSkip(one) == Scene::None);
			}
		}
	}
}

TEST_CASE("a tap survives stalls and expires at the scene boundary") {
	SceneRequest request;
	CHECK_EQ(request.Sample(Scene::None, true), 0u);
	CHECK_EQ(request.Sample(Scene::Intro, false), SceneWord(Scene::Intro, false));
	CHECK_EQ(request.Sample(Scene::Intro, true), SceneWord(Scene::Intro, true));
	for (int frame = 0; frame < 2 * kPromptGateFrames; ++frame)
		CHECK_EQ(request.Sample(Scene::Intro, false), SceneWord(Scene::Intro, true));
	CHECK_EQ(request.Sample(Scene::Floor, false), SceneWord(Scene::Floor, false));
	CHECK_EQ(request.Sample(Scene::Floor, true), SceneWord(Scene::Floor, true));
	CHECK_EQ(request.Sample(Scene::None, false), 0u);
	CHECK_EQ(request.Sample(Scene::Intro, false), SceneWord(Scene::Intro, false));
}

TEST_CASE("the non-presser waits too, only on a scene gate; unarmed players cannot believe a stale request") {
	constexpr int gate = 2 * kPromptGateFrames;
	SentPrompts sent;
	for (const auto scene : {Scene::Intro, Scene::Floor}) {
		for (const bool pressed : {false, true}) {
			sent.Sent(gate, SceneWord(scene, pressed));
			sent.Sent(gate + 1, SceneWord(scene, pressed));
			CHECK(sent.Deciding(gate));
			CHECK_FALSE(sent.Deciding(gate + 1));
		}
		auto stale = Watching(scene);
		stale.machine[0].prompt = SceneWord(scene, true);
		stale.machine[1].prompt = 0;
		CHECK(RequestedSkip(stale) == Scene::None);
	}
	sent.Sent(gate, 0x10u);
	CHECK_FALSE(sent.Deciding(gate));
	CHECK_FALSE(sent.Deciding(gate - kPromptGateFrames));
}

TEST_CASE("replayed gates use the real words and cannot carry Start to another scene") {
	for (const auto scene : {Scene::Intro, Scene::Floor}) {
		const auto idle = Watching(scene);
		auto one = idle;
		one.machine[1].prompt = SceneWord(scene, true);
		const auto other = scene == Scene::Intro ? Scene::Floor : Scene::Intro;
		CHECK(GateWordsOf(one).skip == scene);
		CHECK(DecidedBy(one, scene).decisions.introSkip);
		CHECK_FALSE(DecidedBy(one, other).decisions.introSkip);
		CHECK_FALSE(DecidedBy(one, Scene::None).decisions.introSkip);
		PromptGates gates;
		CHECK_FALSE(gates.Decide(0, idle, scene)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(1, one, scene)->decisions.introSkip);
		CHECK(gates.Decide(kPromptGateFrames, one, scene)->decisions.introSkip);
		CHECK(gates.Decide(kPromptGateFrames + 1, idle, scene)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(kPromptGateFrames + 2, idle, Scene::None)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(kPromptGateFrames + 3, idle, other)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(2 * kPromptGateFrames, idle, scene)->decisions.introSkip);
		CHECK(gates.Decide(kPromptGateFrames + 7, idle, scene)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(kPromptGateFrames, idle, scene)->decisions.introSkip);
		CHECK_FALSE(gates.Decide(kPromptGateFrames + 1, one, scene)->decisions.introSkip);
		CHECK_FALSE(PromptGates{}.Decide(5, one, scene).has_value());
	}
}

TEST_CASE("the scene word never reaches the pads; recorded decisions need no local input") {
	auto synced = Watching(Scene::Floor);
	synced.machine[0].prompt = SceneWord(Scene::Floor, true);
	synced.machine[0].pad[0] = 0x0010;
	PromptGates gates;
	const auto scene = BattleInputs(synced, true, *gates.Decide(0, synced, Scene::Floor));
	const auto replayed = ReplayFrame(RecordOf(scene));
	CHECK(replayed.decisions.introSkip);
	CHECK_EQ(replayed.rematchChoices, 0u);
	CHECK_EQ(scene.inputs.machine[0].prompt, 0u);
	CHECK_EQ(scene.inputs.machine[0].pad[0], 0);
	const auto fight = BattleInputs(synced, false, *gates.Decide(1, synced, Scene::None));
	CHECK_FALSE(fight.decisions.introSkip);
	CHECK_EQ(fight.inputs.machine[0].prompt, 0u);
	CHECK_EQ(fight.inputs.machine[0].pad[0], 0x0010);
}
