#pragma once

// What an SFxT replay holds on every frame translated into Ember's replay-inputs
// form (common/ReplayInputs.hxx), for the match to be shown and measured without
// playing it again: the inputs come from the file's frames, the choices from its
// header, and the one round the file plays as one round (a replay is a continuous
// run of frames with no round boundaries).

#include "battle/ReplayFile.hxx"
#include "common/ReplayInputLane.hxx"
#include "common/ReplayInputs.hxx"

#include <algorithm>
#include <vector>

namespace sfxte::replays {

// SFxT's pad bits: HP and HK are above the low byte (SfxtTrainingLab.cxx), the rest are directions and LP/MP/LK/MK.
constexpr std::uint16_t kSfxtHp = 0x200, kSfxtHk = 0x800;

// SFxT's pad word as Ember's replayinputs bits: the low 8 bits as they are, HP and HK remapped, every other bit stripped.
constexpr std::uint16_t ReplayButtons(std::uint16_t word) {
	auto bits = static_cast<std::uint16_t>(word & 0xFFu);
	if (word & kSfxtHp) bits |= sf4e::replayinputs::HP;
	if (word & kSfxtHk) bits |= sf4e::replayinputs::HK;
	return bits;
}

// The replay as a match: one round carrying the inputs of every frame (coalesced into runs in one pass), players as
// their teams picked, the launch's timer and round count when they say valid, and the record winner only when one
// finished game is in the file.
inline sf4e::replayinputs::Match RecordedInputs(const sfxt::replay::Replay& replay) {
	sf4e::replayinputs::Match match;
	for (int side = 0; side < 2; side++)
		match.players[side].fighter = replay.header.teams[side].point;
	const auto& launch = replay.header.launch;
	match.timer = launch.roundSeconds;
	match.roundsToWin = (launch.rounds + 1) / 2;
	if (replay.games.size() == 1 && replay.games.front().winnerSide >= 0)
		match.recordWinner = replay.games.front().winnerSide;
	if (replay.frames.empty()) return match;
	auto& round = match.rounds.emplace_back();
	for (const sfxt::netplay::FrameRecord& frame : replay.frames) {
		const std::uint16_t inputs[2] = {
			ReplayButtons(frame.inputs.machine[0].pad[0]),
			ReplayButtons(frame.inputs.machine[1].pad[0]),
		};
		if (!round.runs.empty() && round.runs.back().inputs[0] == inputs[0] && round.runs.back().inputs[1] == inputs[1])
			round.runs.back().frames++;
		else
			round.runs.push_back({1, {inputs[0], inputs[1]}});
		round.frames++;
	}
	return match;
}

// The file contains a single stream and no round boundaries. The game tells
// us which frames actually accepted input, including neutral on round start.
// Replaying a known range after a seek must not extend it a second time.
class FightHistory {
	struct Span { std::uint32_t begin, end; };
	std::vector<Span> spans_;
public:
	void Played(std::uint32_t frame) {
		if (spans_.empty() || frame > spans_.back().end) spans_.push_back({frame, frame + 1});
		else if (frame == spans_.back().end) ++spans_.back().end;
	}

	// First visible input at a next-to-play cursor. An empty interval hides the lanes.
	std::uint32_t First(std::uint32_t cursor) const {
		const auto span = std::lower_bound(spans_.begin(), spans_.end(), cursor,
			[](const Span& range, std::uint32_t at) { return range.end < at; });
		return span != spans_.end() && span->begin < cursor ? span->begin : cursor;
	}
};

} // namespace sfxte::replays
