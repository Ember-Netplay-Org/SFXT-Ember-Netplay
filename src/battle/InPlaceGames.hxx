#pragma once

// The games one battle plays in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in place"), as GameBattle's frames
// decide them and the room hears them: one ordered stream of game events, a game's result, then the Restart that starts
// the next game in the same battle, then that game's result, and so on.
//
// An event is decided on the timeline the battle holds: a save counts a game's result (ResultWatch), a frame's rematch
// decision posts the Restart before its update. A load back to before an event takes it back, and the replay of its
// frame decides it again. It is taken only once GGPO confirms its frame (the checkpoints' rule: every input before the
// frame is final), oldest first and each once, so no rollback can report a game that was not played or did not start,
// and both machines take the same events.
//
// Beside the stream, what the timeline shows now: the rematch prompt's decision over the WIN (netplay/RematchPrompt) and
// the game's WIN (or DRAW) screen: the flow asked for MatchResultDemo or MatchDrawDemo over a counted result since the
// battle or its last Restart began (the room's post-match prompt opens with it). A Rematch both chose posts the Restart
// while the WIN is up, which takes the WIN down: one Restart per WIN. A load at or before the posting frame puts the WIN
// back, so the replay of that frame posts it again. Game thread only; no allocation per frame (an event is a few in a
// battle).

#include <optional>
#include <variant>
#include <vector>

#include "battle/BattleResult.hxx"
#include "game/battle/TeamResults.hxx"
#include "netplay/RematchPrompt.hxx"

namespace sfxt::battle {

// The battle's own Restart, posted to the System before frame `frame`'s update: the next game runs in place from it.
struct GameRestarted {
	int frame = -1;
	friend bool operator==(const GameRestarted&, const GameRestarted&) = default;
};

// One event of a battle's games.
using GameEvent = std::variant<BattleResult, GameRestarted>;

class InPlaceGames {
public:
	// A battle begins with its teams' counters as they are: its first game counts from them, nothing is decided, and the
	// prompt, its Restart and the WIN screen start clean (a room's next match inherits nothing of the last one's).
	void Begin(std::optional<game::TeamResults> teams);
	// Frame `frame` was saved with these counters: the first save that counts the game decides its result.
	void Saved(int frame, std::optional<game::TeamResults> teams);
	void SavedReplay(int frame, const game::ReplayScore& score) {
		if (auto result = result_.SavedReplay(frame, score)) decided_.push_back(*result);
	}
	// A load back to `frame`: what a later frame decided (a result, a Restart posted at or after it, the WIN screen) is
	// taken back until the replay decides it again.
	void Loaded(int frame);

	// Frame `frame`'s rematch decision (made from its gate's prompt words, or carried by a replay) and the fighters who
	// chose Rematch, before its update. True when the frame posts the Restart: both chose Rematch while the WIN is up (the
	// WIN, not the battle's end after the outro: the next game starts at once, as SF4's does). The frames after a Restart
	// that still play its gate's End play Run.
	bool RestartDue(int frame, sf4e::rematch::Win decided, unsigned choices);
	// The Restart went to the System before frame `frame`'s update: the next game counts from `teams`.
	void Restarted(int frame, std::optional<game::TeamResults> teams);
	// The game refused the Restart: the prompt runs every WIN of the battle from now on.
	void RestartRefused() { prompt_.Refuse(); }
	// A frame was played and the battle now holds frame `held`; `resultScreenAsked`: the flow asks for the WIN or DRAW
	// screen. The WIN goes up over a counted result only, so the frames after a Restart, on which the flow may still ask
	// for the last game's WIN, do not raise it again.
	void Played(int held, bool resultScreenAsked);

	// The oldest event not taken yet, once its frame is confirmed by GGPO's last confirmed input; each once, in order.
	std::optional<GameEvent> TakeConfirmed(int lastConfirmedInput);

	const netplay::RematchPrompt& Prompt() const { return prompt_; }
	// The WIN (or DRAW) screen of the game on the timeline is up: asked for after the last Restart, until the next one.
	bool ResultScreenUp() const;
	// The round of the game the counters `teams` are in (ResultWatch::Round).
	std::optional<int> Round(std::optional<game::TeamResults> teams) const { return result_.Round(teams); }

private:
	ResultWatch result_;             // the game on the timeline: its counters' start and its decided result
	netplay::RematchPrompt prompt_;
	std::vector<GameEvent> decided_; // decided on the timeline and not taken yet, in frame order
	int restartPosted_ = -1;         // the frame the last Restart was posted at, -1 none
	int resultScreenFrame_ = -1;     // the frame the last WIN or DRAW screen was asked for, -1 none
	// One slot each is enough: a load reaches back kRollbackReach frames, never across a Restart and the next game's
	// WIN (a whole game apart), so the WIN a load restores is always the last one.
};

} // namespace sfxt::battle
