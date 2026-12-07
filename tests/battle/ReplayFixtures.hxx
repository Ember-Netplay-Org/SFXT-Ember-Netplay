#pragma once

// A replay's parts as the tests build them (replay_file_test.cxx, replay_recorder_test.cxx): a header with every field
// set, frames with runs and changes, and a field-by-field comparison of headers (the launch types have no ==).

#include "battle/ReplayFile.hxx"
#include "netplay/IntroSkipPrompt.hxx"

#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

namespace sfxt::replay::testing {

inline game::LaunchFighter Fighter(const char* code, int costume, int colour, std::uint8_t paletteBase, std::uint16_t gemBase)
{
	game::LaunchFighter fighter;
	fighter.code = {code[0], code[1], code[2], '\0'};
	fighter.costume = costume;
	fighter.colour = colour;
	for (std::size_t i = 0; i < fighter.palette.size(); ++i) fighter.palette[i] = static_cast<std::uint8_t>(paletteBase + i);
	for (std::size_t i = 0; i < fighter.gems.size(); ++i) fighter.gems[i] = static_cast<std::uint16_t>(gemBase + i);
	return fighter;
}

inline Copy SampleCopy()
{
	return {"sfxt/0.1.0-beta.17/0123456789abcdef", "community", "patch=fix-1.2;gameplay=aa;content=bb;voice=jpn;sim=voices;guests=on",
		"sfxt-ember-battle-1"};
}

inline Header SampleHeader()
{
	Header header;
	header.product = "SFxT Ember";
	header.version = "0.1.0-beta.17";
	header.copy = SampleCopy();
	header.startedAt = 1764961200;
	header.teams = {TeamPicks{3, 7}, TeamPicks{12, 40}};
	header.stageChoice = 12;
	header.gameRule = 1;
	header.launch.teams[0] = {Fighter("RYU", 0, 1, 2, 10), Fighter("KEN", 1, 0, 20, 500)};
	header.launch.teams[1] = {Fighter("KAZ", 2, 3, 40, 0xFFFF - 5), Fighter("NIN", 0, 0, 0, 100)};
	header.launch.teams[0].point.voice = game::Voice::Japanese;
	header.launch.teams[0].partner.voice = game::Voice::English;
	header.launch.teams[1].partner.voice = game::Voice::English;
	header.launch.stage = {'U', 'W', 'Z', '\0'};
	header.launch.floors = game::Floors::Fixed(2);
	header.launch.rounds = 3;
	header.launch.roundSeconds = 99;
	header.launch.seed = 0x89ABCDEFu;
	return header;
}

inline void CheckSameFighter(const game::LaunchFighter& a, const game::LaunchFighter& b)
{
	CHECK(a.code == b.code);
	CHECK(a.costume == b.costume);
	CHECK(a.colour == b.colour);
	CHECK(a.palette == b.palette);
	CHECK(a.gems == b.gems);
	CHECK(a.voice == b.voice);
}

inline void CheckSameHeader(const Header& a, const Header& b)
{
	CHECK(a.product == b.product);
	CHECK(a.version == b.version);
	CHECK(a.copy == b.copy);
	CHECK(a.startedAt == b.startedAt);
	CHECK(a.teams == b.teams);
	CHECK(a.stageChoice == b.stageChoice);
	CHECK(a.gameRule == b.gameRule);
	for (std::size_t side = 0; side < 2; ++side) {
		CheckSameFighter(a.launch.teams[side].point, b.launch.teams[side].point);
		CheckSameFighter(a.launch.teams[side].partner, b.launch.teams[side].partner);
	}
	CHECK(a.launch.stage == b.launch.stage);
	CHECK(a.launch.floors == b.launch.floors);
	CHECK(a.launch.rounds == b.launch.rounds);
	CHECK(a.launch.roundSeconds == b.launch.roundSeconds);
	CHECK(a.launch.seed == b.launch.seed);
	CHECK(a.launch.bgm == b.launch.bgm);
}

// `count` frames as a match's look: held pads (runs), changes, both machines, and P1's second pad word now and then.
inline std::vector<netplay::FrameInputs> SampleFrames(int count)
{
	std::vector<netplay::FrameInputs> frames(static_cast<std::size_t>(count));
	for (int frame = 0; frame < count; ++frame) {
		netplay::FrameInputs& inputs = frames[static_cast<std::size_t>(frame)];
		if (frame < 45) continue; // the intro: inputs ignored, zero
		inputs.machine[0].pad[0] = static_cast<std::uint16_t>((frame / 7) % 5 == 0 ? 0 : 0x0100u << ((frame / 7) % 4));
		inputs.machine[0].pad[1] = static_cast<std::uint16_t>(frame % 97 == 0 ? 0x8000u : 0);
		inputs.machine[1].pad[0] = static_cast<std::uint16_t>((frame / 11) % 3 == 0 ? 0x0004u : 0x0008u | 0x0200u);
		// The intro's ask on both machines for a stretch (stamped with its first frame), and P2's rematch bit later: a
		// replay keeps prompt bits, and a change in one splits a run.
		const std::uint32_t intro = frame >= 60 && frame < 80 ? netplay::SkipIntroPrompt(60) : 0;
		inputs.machine[0].prompt = intro;
		inputs.machine[1].prompt = intro | (frame >= 100 && frame < 140 ? 0x20000000u : 0);
	}
	return frames;
}

} // namespace sfxt::replay::testing
