#include "battle/InPlaceGames.hxx"

#include <algorithm>

#include "ConfirmedCheckpoint.hxx"
#include "netplay/ConfirmedPrompts.hxx"

namespace sfxt::battle {
namespace {

// The frame that confirms an event: a result's counting save, the frame a Restart was posted before.
int FrameOf(const GameEvent& event) {
	if (const auto* result = std::get_if<BattleResult>(&event)) return result->stateFrame;
	return std::get<GameRestarted>(event).frame;
}

// Whether a load back to `frame` takes the event back: a result a later save counted, a Restart posted at or after it
// (the load restores the state before the posting frame's update, whose replay posts it again).
bool TakenBack(const GameEvent& event, int frame) {
	if (const auto* result = std::get_if<BattleResult>(&event)) return result->stateFrame > frame;
	return std::get<GameRestarted>(event).frame >= frame;
}

} // namespace

void InPlaceGames::Begin(std::optional<game::TeamResults> teams) {
	result_.Begin(teams);
	prompt_ = netplay::RematchPrompt{};
	decided_.clear();
	restartPosted_ = -1;
	resultScreenFrame_ = -1;
}

void InPlaceGames::Saved(int frame, std::optional<game::TeamResults> teams) {
	if (const std::optional<BattleResult> result = result_.Saved(frame, teams)) decided_.push_back(*result);
}

void InPlaceGames::Loaded(int frame) {
	result_.Loaded(frame);
	std::erase_if(decided_, [frame](const GameEvent& event) { return TakenBack(event, frame); });
	// The Restart's latch is the game state's shadow: a load that restores the state before the posting frame's update
	// lets the replay of that frame post it again, exactly as it first did.
	if (restartPosted_ >= frame) restartPosted_ = -1;
	if (resultScreenFrame_ > frame) resultScreenFrame_ = -1;
}

bool InPlaceGames::RestartDue(int frame, sf4e::rematch::Win decided, unsigned choices) {
	// The gate whose End posted the Restart decided over the last game's WIN: its frames after the Restart, the next
	// game's first, play Run, so the next game neither holds nor ends on a decision that was not its own.
	const bool lastGames =
		restartPosted_ >= 0 && frame > restartPosted_ && netplay::GateOf(frame) == netplay::GateOf(restartPosted_);
	const auto answer = lastGames ? sf4e::rematch::Win::Run : decided;
	const sf4e::rematch::Win win = prompt_.Frame(answer, lastGames ? 0u : choices);
	// The WIN is the prompt's: a Rematch both chose goes on from it at once, as SF4's does, without waiting out the WIN
	// and the outro. Its Restart takes the WIN down, so each WIN posts one.
	return ResultScreenUp() && win == sf4e::rematch::Win::End;
}

void InPlaceGames::Restarted(int frame, std::optional<game::TeamResults> teams) {
	// The game counts the next game's result from the counters this one left: the result watch begins again, as a new
	// match at the same table does.
	result_.Begin(teams);
	restartPosted_ = frame;
	decided_.push_back(GameRestarted{frame});
}

bool InPlaceGames::ResultScreenUp() const {
	return resultScreenFrame_ > restartPosted_;
}

void InPlaceGames::Played(int held, bool resultScreenAsked) {
	// A WIN is over a counted result: the flow may still ask for the last game's WIN on the frames after its Restart.
	if (!ResultScreenUp() && resultScreenAsked && result_.Decided()) resultScreenFrame_ = held;
}

std::optional<GameEvent> InPlaceGames::TakeConfirmed(int lastConfirmedInput) {
	if (decided_.empty() || !sf4e::statehash::IsConfirmedCheckpoint(FrameOf(decided_.front()), lastConfirmedInput)) return std::nullopt;
	GameEvent event = decided_.front();
	decided_.erase(decided_.begin());
	if (auto* result = std::get_if<BattleResult>(&event)) result->confirmedInput = lastConfirmedInput;
	return event;
}

} // namespace sfxt::battle
