#pragma once

// The battle's result as GGPO makes it final (docs/design/EMBER_ROLLBACK_CORE.md sections 3.3 R38 and 4.9): decided by
// the first saved frame whose teams count the match as played, and taken only once that frame is confirmed (every input
// before it is final, the checkpoints' rule; battle/InPlaceGames takes it), so no rollback can still change it and both
// machines take the same one. FRaccie's sidecar decided at an age (kFinalLag = 12 frames), which a deep rollback could
// outrun. Game thread only.

#include <optional>

#include "game/battle/TeamResults.hxx"

namespace sfxt::battle {

struct BattleResult {
	int winnerSide = -1;       // 0 = P1's team, 1 = P2's; -1: neither won more rounds
	int roundsWon[2] = {};     // in this match
	int stateFrame = -1;       // the first saved frame that counted it
	int confirmedInput = -1;   // GGPO's last confirmed input when it was taken
	friend bool operator==(const BattleResult&, const BattleResult&) = default;
};

class ResultWatch {
public:
	// A battle starts with its teams' counters as they are (the match is played when they move on).
	void Begin(std::optional<game::TeamResults> start) {
		*this = {};
		start_ = start;
	}

	// Frame `frame`'s save, with the counters it holds. The first frame that counts the match decides, and its result is
	// returned (that once); a later frame of the same timeline keeps that decision.
	std::optional<BattleResult> Saved(int frame, std::optional<game::TeamResults> now) {
		if (!start_ || !now || decided_ || now->matchesPlayed[0] <= start_->matchesPlayed[0]) return std::nullopt;
		BattleResult result;
		result.stateFrame = frame;
		for (int side = 0; side < 2; ++side) result.roundsWon[side] = now->roundsWon[side] - start_->roundsWon[side];
		if (result.roundsWon[0] != result.roundsWon[1]) result.winnerSide = result.roundsWon[0] > result.roundsWon[1] ? 0 : 1;
		decided_ = frame;
		return result;
	}

	// A native rematch resets the record at MatchStart, not when Restart is
	// posted. The outgoing game's complete flag must clear before the next edge.
	std::optional<BattleResult> SavedReplay(int frame, const game::ReplayScore& score) {
		if (!score.complete) replayArmed_ = true;
		if (!score.complete || !replayArmed_ || decided_) return std::nullopt;
		decided_ = frame;
		return BattleResult{score.winner, {score.won[0], score.won[1]}, frame};
	}

	// A save on the timeline held has counted the match.
	bool Decided() const { return decided_.has_value(); }

	// The round of the match the counters `now` are in: 1 for the first, one more for each round won since the battle
	// began; nothing before the battle's start or without counters.
	std::optional<int> Round(std::optional<game::TeamResults> now) const {
		if (!start_ || !now) return std::nullopt;
		return 1 + now->roundsWon[0] - start_->roundsWon[0] + now->roundsWon[1] - start_->roundsWon[1];
	}

	// A load back to `frame`: a decision after it belonged to the timeline the load undid.
	void Loaded(int frame) {
		if (decided_ && *decided_ > frame) decided_.reset();
	}

private:
	std::optional<game::TeamResults> start_;
	bool replayArmed_ = false;
	std::optional<int> decided_; // the frame whose save counted the match on the timeline held
};

} // namespace sfxt::battle
