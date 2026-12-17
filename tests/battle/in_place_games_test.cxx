// The games one battle plays in place (src/battle/InPlaceGames.hxx): the result, then the Restart that starts the next
// game, then that game's result, as one stream taken in order once each frame is confirmed; a load takes back what a
// later frame decided; the Restart is posted from the WIN, once per WIN; the WIN is over a counted result and is the timeline's.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "battle/InPlaceGames.hxx"

#include <doctest/doctest.h>

using sfxt::battle::BattleResult;
using sfxt::battle::GameEvent;
using sfxt::battle::GameRestarted;
using sfxt::battle::InPlaceGames;
using sfxt::game::TeamResults;
namespace rematch = sf4e::rematch;

namespace {

// The teams' counters after `matches` games P1 won 2-0 and `extraRounds` rounds P2 won in the game being played.
TeamResults Counters(int matches, int extraRounds = 0)
{
	TeamResults teams;
	teams.matchesPlayed[0] = teams.matchesPlayed[1] = matches;
	teams.roundsWon[0] = 2 * matches;
	teams.roundsWon[1] = extraRounds;
	return teams;
}

const BattleResult* ResultIn(const std::optional<GameEvent>& event)
{
	return event ? std::get_if<BattleResult>(&*event) : nullptr;
}

} // namespace

TEST_CASE("Watch counts the native finish once, waits for MatchStart and handles a drawn rematch")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.SavedReplay(1, {});
	const sfxt::game::ReplayScore win{3, {1, 2}, 1, true};
	games.SavedReplay(2688, win);
	games.SavedReplay(2689, win);
	const auto first = games.TakeConfirmed(3000);
	REQUIRE(ResultIn(first));
	CHECK(ResultIn(first)->stateFrame == 2688);
	CHECK(ResultIn(first)->winnerSide == 1);
	CHECK(ResultIn(first)->roundsWon[1] == 2);
	games.Restarted(2850, Counters(0));
	REQUIRE(games.TakeConfirmed(3000));
	games.SavedReplay(2851, win);
	CHECK_FALSE(games.TakeConfirmed(3000));
	games.SavedReplay(2900, {});
	games.SavedReplay(4832, {3, {1, 1}, -1, true});
	const auto second = games.TakeConfirmed(5000);
	REQUIRE(ResultIn(second));
	CHECK(ResultIn(second)->stateFrame == 4832);
	CHECK(ResultIn(second)->winnerSide == -1);
}

TEST_CASE("a game's result, its Restart and the next game's result are taken in order, each once it is confirmed")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Saved(100, Counters(0, 1));
	CHECK_FALSE(games.TakeConfirmed(1000)); // not counted yet
	games.Saved(120, Counters(1, 1));
	games.Saved(121, Counters(1, 1)); // a later save of the same timeline keeps the decision
	CHECK_FALSE(games.TakeConfirmed(118)); // input 119 may still change
	const std::optional<GameEvent> first = games.TakeConfirmed(119);
	REQUIRE(ResultIn(first));
	CHECK_EQ(ResultIn(first)->stateFrame, 120);
	CHECK_EQ(ResultIn(first)->confirmedInput, 119);
	CHECK_EQ(ResultIn(first)->winnerSide, 0);
	CHECK_EQ(ResultIn(first)->roundsWon[0], 2);
	CHECK_EQ(ResultIn(first)->roundsWon[1], 1);
	CHECK_FALSE(games.TakeConfirmed(1000)); // once

	// Both chose Rematch over the finished game: one Restart, at frame 300.
	CHECK_FALSE(games.RestartDue(249, rematch::Win::End, 3)); // no WIN yet: nothing to go on from
	games.Played(250, true); // the WIN over the counted result
	CHECK(games.RestartDue(300, rematch::Win::End, 3));
	games.Restarted(300, Counters(1, 1));
	CHECK_FALSE(games.RestartDue(301, rematch::Win::End, 3)); // the Restart took the WIN down: posted once per WIN
	games.Played(301, true); // the flow may still ask for the old WIN after the Restart: it does not come back
	CHECK_FALSE(games.RestartDue(302, rematch::Win::End, 3));
	games.Saved(400, Counters(2, 1)); // the next game, P1 again 2-0
	CHECK_FALSE(games.TakeConfirmed(298));
	CHECK(games.TakeConfirmed(1000) == GameEvent{GameRestarted{300}});
	const std::optional<GameEvent> second = games.TakeConfirmed(1000);
	REQUIRE(ResultIn(second));
	CHECK_EQ(ResultIn(second)->stateFrame, 400);
	CHECK_EQ(ResultIn(second)->roundsWon[0], 2);
	CHECK_EQ(ResultIn(second)->roundsWon[1], 0);
	CHECK_FALSE(games.TakeConfirmed(1000));
}

TEST_CASE("a load takes back what a later frame decided, and the replay decides it again")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Saved(120, Counters(1));
	games.Loaded(120); // the save that counted it is the frame loaded: kept
	games.Loaded(119);
	CHECK_FALSE(games.TakeConfirmed(1000));
	games.Saved(120, Counters(1));
	REQUIRE(ResultIn(games.TakeConfirmed(119)));

	games.Played(200, true);
	CHECK(games.RestartDue(300, rematch::Win::End, 3));
	games.Restarted(300, Counters(1));
	games.Loaded(300); // the state before the posting frame's update: the Restart is undone
	CHECK_FALSE(games.TakeConfirmed(1000));
	CHECK(games.RestartDue(300, rematch::Win::End, 3)); // its replay posts it again
	games.Restarted(300, Counters(1));
	games.Loaded(301); // after it: kept
	CHECK(games.TakeConfirmed(299) == GameEvent{GameRestarted{300}});
	CHECK_FALSE(games.TakeConfirmed(1000));
}

TEST_CASE("each game of a battle posts its own Restart from its own WIN; a refused one runs every WIN after it")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Saved(120, Counters(1));
	games.Played(200, true);
	CHECK(games.RestartDue(300, rematch::Win::End, 3));
	games.Restarted(300, Counters(1));
	CHECK_FALSE(games.RestartDue(301, rematch::Win::End, 3)); // no WIN
	games.Played(310, true);
	CHECK_FALSE(games.RestartDue(310, rematch::Win::End, 3)); // game 2 has no counted result yet
	games.Saved(400, Counters(2));
	games.Played(500, true);
	CHECK(games.RestartDue(500, rematch::Win::End, 3)); // game 2's own WIN
	CHECK_FALSE(games.RestartDue(510, rematch::Win::Hold, 1));
	CHECK(games.Prompt().Holding());
	CHECK_EQ(games.Prompt().Choices(), 1u);
	games.RestartRefused();
	CHECK_FALSE(games.Prompt().Holding());
	CHECK_EQ(games.Prompt().Choices(), 0u);
	CHECK_FALSE(games.RestartDue(540, rematch::Win::End, 3));
	CHECK_FALSE(games.Prompt().Holding());
	CHECK_EQ(games.Prompt().Choices(), 0u);
}

TEST_CASE("the WIN screen is up from the frame it is asked for until the next game, and a load before it takes it back")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Played(5, true);
	CHECK_FALSE(games.ResultScreenUp()); // no counted result: no WIN
	games.Saved(150, Counters(1));
	games.Played(10, false);
	CHECK_FALSE(games.ResultScreenUp());
	games.Played(200, true);
	games.Played(201, false); // asked once is enough: it stays up
	CHECK(games.ResultScreenUp());
	games.Loaded(200);
	CHECK(games.ResultScreenUp());
	games.Loaded(199);
	CHECK_FALSE(games.ResultScreenUp());
	games.Played(200, true);
	CHECK(games.RestartDue(300, rematch::Win::End, 3));
	games.Restarted(300, Counters(1));
	CHECK_FALSE(games.ResultScreenUp()); // the next game has not shown its own
}

TEST_CASE("a new battle starts with nothing decided, no prompt and no Restart")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Saved(120, Counters(1));
	games.Played(200, true);
	CHECK(games.RestartDue(300, rematch::Win::End, 3));
	games.Restarted(300, Counters(1));
	games.Played(301, true);
	games.Begin(Counters(1));
	CHECK_FALSE(games.TakeConfirmed(100000));
	CHECK_FALSE(games.ResultScreenUp());
	CHECK_FALSE(games.Prompt().Holding());
	games.Saved(120, Counters(2));
	games.Played(200, true);
	CHECK(games.RestartDue(200, rematch::Win::End, 3)); // its own first WIN posts its own
}

TEST_CASE("the next game's first frames do not play the decision that restarted the last one")
{
	InPlaceGames games;
	games.Begin(Counters(0));
	games.Saved(120, Counters(1));
	games.Played(200, true);
	CHECK(games.RestartDue(301, rematch::Win::End, 3)); // gate 300's End posts the Restart on frame 301
	games.Restarted(301, Counters(1));
	CHECK_FALSE(games.RestartDue(302, rematch::Win::End, 3));
	CHECK_FALSE(games.Prompt().Holding()); // the rest of gate 300 plays Run in the next game
	CHECK_EQ(games.Prompt().Choices(), 0u);
	CHECK_FALSE(games.RestartDue(329, rematch::Win::End, 3));
	CHECK_FALSE(games.Prompt().Holding());
	CHECK_FALSE(games.RestartDue(330, rematch::Win::Hold, 1)); // the next gate's own decision counts again
	CHECK(games.Prompt().Holding());
	CHECK_FALSE(games.RestartDue(331, rematch::Win::Hold, 1)); // still the same gate's answer
	CHECK_EQ(games.Prompt().Choices(), 1u);
	games.Loaded(301); // a load back to the posting frame takes the Restart back: gate 300's End is the WIN's again
	CHECK(games.RestartDue(301, rematch::Win::End, 3));
}
