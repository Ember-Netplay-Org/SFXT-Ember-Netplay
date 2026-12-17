// A replay played again (ReplayPlayback.hxx).
#include "ember/ReplayPlayback.hxx"

#include "ember/ReplayFolder.hxx"
#include "ember/ReplayInputs.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"
#include "ember/ReplayRecording.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include "platform/Utf8.hxx"

#include <algorithm>
#include <utility>

namespace sfxte {

namespace {

namespace replay = sfxt::replay;
using sfxt::battle::BattlePhase;

} // namespace

void ReplayPlayback::Install(sfxt::battle::NetplayBattle& battle, std::string battleId)
{
	battle_ = &battle;
	battleId_ = std::move(battleId);
}

std::optional<std::string> ReplayPlayback::Play(const std::filesystem::path& path, sfxt::netplay::LateSide late, bool meter, Purpose purpose)
{
	const std::string name = sf4e::platform::WideToUtf8(path.filename().wstring());
	const auto refuse = [&name](std::string why) -> std::optional<std::string> {
		sfxt::Log("replay: %s cannot be played: %s", name.c_str(), why.c_str());
		return why;
	};
	if (!battle_) return refuse("the rollback core is not installed");
	if (playing_) return refuse("a replay is already playing");
	played_.reset();
	if (battle_->Phase() != BattlePhase::Idle || !sfxt::game::MainMenuInFront()) return refuse("a replay plays from the main menu, with no match on");
	std::string why;
	const std::optional<std::string> bytes = replays::ReadFile(path, &why);
	if (!bytes) return refuse(why);
	Current current{name};
	if (!replay::Decode(*bytes, &current.replay, &why)) return refuse("it is not a replay this build reads: " + why);
	if (const std::optional<std::string> unplayable = replay::Unplayable(current.replay, ThisCopy(battleId_))) return refuse(*unplayable);
	const replay::Replay& armed = current.replay;
	const bool watch = !late.frames;
	if (watch && !sfxt::game::PadIo::PlaybackAvailable()) return refuse("native playback is not available on this executable");
	if (watch && armed.header.launch.rounds > sfxt::game::ReplayIo::kRounds) return refuse("the native player supports up to five rounds");
	if (!watch && armed.header.copy.battle != battleId_) return refuse("the rollback test needs a matching battle layout");
	auto offer = ember::game::ReplayOffer(ember::game::Game().caps);
	offer.takeover = offer.takeover && armed.frames.front().inputs.machines == 2 && watch;
	offer.seek = offer.seek && watch;
	if (purpose == Purpose::Render) {
		if (replay::EndedEarly(armed) || armed.games.empty() || !armed.stopped.empty())
			return refuse("only complete recordings can be exported");
		offer = {};
	} else {
		current.lanes = std::make_shared<const sf4e::replaylane::Lanes>(sf4e::replaylane::Build(replays::RecordedInputs(armed)));
	}
	const auto use = watch ? sfxt::game::BattleUse::Watch : sfxt::game::BattleUse::Match;
	if (auto error = Launch(armed.header.launch, use)) return refuse(*error);
	sfxt::Log("replay: playing %s: %zu frames, %zu checkpoints%s%s%s", name.c_str(), armed.frames.size(), armed.checkpoints.size(),
	          replay::EndedEarly(armed) ? ", ended early" : "", armed.stopped.empty() ? "" : "; the file stops: ", armed.stopped.c_str());
	controls_.Start(++sessions_, static_cast<int>(armed.frames.size()), offer, meter);
	current.seat = sfxt::netplay::ReplaySeat{std::move(current.replay.frames), late, &controls_};
	playing_ = std::move(current);
	return std::nullopt;
}

std::optional<std::string> ReplayPlayback::Launch(const sfxt::game::BattleLaunch& launch, sfxt::game::BattleUse use)
{
	sfxt::game::DisarmLaunch(); // a launch an earlier entry left armed is stale
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::ArmLaunch(launch, use)) {
		return std::string("its match cannot be launched here: ") + sfxt::game::Describe(*refusal);
	}
	if (const std::optional<sfxt::game::EnterRefusal> refusal = sfxt::game::EnterVersus()) {
		sfxt::game::DisarmLaunch();
		return std::string("its match cannot start: ") + sfxt::game::Describe(*refusal);
	}
	battle_->Arm(launch.seed);
	return std::nullopt;
}

void ReplayPlayback::Poll()
{
	if (!playing_) return;
	Current& current = *playing_;
	sfxt::battle::NetplayBattle& battle = *battle_;
	if (battle.Phase() == BattlePhase::Armed && sfxt::game::TakeEnterFailed()) {
		sfxt::Log("replay: %s: Versus did not start", current.name.c_str());
		battle.Disarm();
	}
	if (battle.Phase() == BattlePhase::Loaded && !current.started) {
		current.started = true;
		std::string why;
		if (!battle.StartSession(current.seat, &why, sfxt::game::Lineup::Singles)) {
			sfxt::Log("replay: %s: the session did not start: %s", current.name.c_str(), why.c_str());
			battle.Leave(sfxt::game::LeaveReason::Aborted);
		}
	}
	using Exit = Current::Exit;
	if (current.started && controls_.Verifiable()) Compare(current);
	if (Stoppable()) {
		if (const auto target = controls_.TakeRestore()) {
			using Restore = sfxt::battle::NetplayBattle::Restore;
			switch (battle.RestoreReplay(*target)) {
			case Restore::Loaded:
				current.scanned = battle.Checkpoints().size();
				current.games = std::count_if(current.replay.games.begin(), current.replay.games.end(),
					[frame = Session().Frame()](const auto& result) { return result.stateFrame <= frame; });
				break;
			case Restore::Missing:
				// A jump must never start another battle. A lost practice anchor
				// cannot be resumed as a recorded match.
				if (controls_.CancelRestore() == ReplayControls::RestoreKind::Practice) current.exit = Exit::Stalled;
				break;
			case Restore::Failed: current.exit = Exit::Stalled; break;
			}
		} else if (controls_.SeekStalled(Session().Frame())) current.exit = Exit::Stalled;
		if (current.exit == Exit::Stalled) battle.Leave(sfxt::game::LeaveReason::Aborted);
	}

	// A battle may play several games in place; each result is logged at its frame.
	while (const std::optional<sfxt::battle::GameEvent> event = battle.TakeEvent()) {
		if (!controls_.FollowingFile()) continue;
		const auto* result = std::get_if<sfxt::battle::BattleResult>(&*event);
		if (!result) {
			++current.game;
			continue;
		}
		const auto index = current.games++;
		sfxt::Log("replay: %s: game %zu result at frame %d: winner side %d, rounds %d-%d", current.name.c_str(),
		          index + 1, result->stateFrame, result->winnerSide + 1, result->roundsWon[0], result->roundsWon[1]);
		if (index < current.replay.games.size()) {
			const auto& expected = current.replay.games[index];
			const bool match = result->stateFrame == expected.stateFrame && result->winnerSide == expected.winnerSide &&
			                   result->roundsWon[0] == expected.roundsWon[0] && result->roundsWon[1] == expected.roundsWon[1];
			sfxt::Log("replay: game %zu result %s the recording", index + 1, match ? "matches" : "differs from");
			if (!match && !current.apartFrom) current.apartFrom = result->stateFrame;
		}
	}
	if (const std::optional<sfxt::battle::Ending> ending = battle.TakeEnding()) current.ended = ending;
	// Over once the main menu is back, or at once for a battle that never loaded.
	if (current.ended && (sfxt::game::CurrentScreen() == sfxt::game::Screen::MainMenu || !current.started)) {
		played_ = Finish(current, *current.ended);
		playing_.reset();
		controls_ = {};
	}
}

ReplayPlayback::Progress ReplayPlayback::Position() const
{
	if (!playing_) return {.ended = true, .failed = !played_ || played_->outcome != sf4e::replay::WatchOutcome::Finished || played_->apartFrom.has_value()};
	const auto& current = *playing_;
	using Phase = sfxt::battle::BattlePhase;
	const bool running = current.started && (battle_->Phase() == Phase::Running || battle_->Phase() == Phase::Finished);
	return {current.game, current.replay.games.size(), running, current.ended.has_value(),
	        current.apartFrom.has_value() || current.exit != Current::Exit::Natural ||
	        (current.ended && (current.ended->kind == sfxt::battle::Ending::Kind::Failed || current.games < current.replay.games.size()))};
}

void ReplayPlayback::PollControls()
{
	if (!playing_) return;
	const bool armed = Stoppable();
	// The recorded stream is continuous, but the strip names the game's current round.
	const int round = armed && battle_->Phase() == BattlePhase::Running ? battle_->Round().value_or(1) - 1 : 0;
	controls_.Publish(playing_->started ? Session().Frame() : 0, armed, round);
}

bool ReplayPlayback::Stoppable() const
{
	if (!playing_ || !playing_->started || playing_->ended || playing_->exit != Current::Exit::Natural) return false;
	switch (battle_->Phase()) {
	case BattlePhase::Loaded:
	case BattlePhase::Synchronizing:
	case BattlePhase::Running:
	case BattlePhase::Finished: return true;
	case BattlePhase::Idle:
	case BattlePhase::Armed:
	case BattlePhase::Alone: return false;
	}
	return false;
}

void ReplayPlayback::Stop()
{
	if (!Stoppable()) return;
	playing_->exit = Current::Exit::Stop;
	sfxt::Log("replay: %s: stopped by the player at frame %d", playing_->name.c_str(), battle_->Session().Frame());
	battle_->Leave(sfxt::game::LeaveReason::ReplayStopped);
}

void ReplayPlayback::Compare(Current& current) const
{
	const std::span<const sfxt::netplay::Checkpoint> played = battle_->Checkpoints();
	const std::vector<sfxt::netplay::Checkpoint>& recorded = current.replay.checkpoints;
	for (; current.scanned < played.size(); ++current.scanned) {
		const sfxt::netplay::Checkpoint& checkpoint = played[current.scanned];
		const auto same = std::lower_bound(recorded.begin(), recorded.end(), checkpoint.frame,
		                                   [](const sfxt::netplay::Checkpoint& c, int frame) { return c.frame < frame; });
		if (same == recorded.end() || same->frame != checkpoint.frame) continue;
		++current.compared;
		if (current.apartFrom || same->hash == checkpoint.hash) continue;
		current.apartFrom = checkpoint.frame;
		sfxt::Log("replay: %s plays apart from its recording from checkpoint %d (%016llx here, %016llx recorded)", current.name.c_str(),
		          checkpoint.frame, static_cast<unsigned long long>(checkpoint.hash), static_cast<unsigned long long>(same->hash));
	}
}

ReplayPlayback::Played ReplayPlayback::Finish(const Current& current, const sfxt::battle::Ending& ending)
{
	sfxt::game::DisarmLaunch();
	const bool missedResult = current.exit == Current::Exit::Natural && current.games < current.replay.games.size();
	const bool failed = missedResult || current.exit == Current::Exit::Stalled ||
	                    !ending.sessionStarted || ending.kind == sfxt::battle::Ending::Kind::Failed;
	using Outcome = sf4e::replay::WatchOutcome;
	const auto outcome = current.exit == Current::Exit::Stop ? Outcome::Stopped : failed ? Outcome::Failed : Outcome::Finished;
	const Played played{battle_->Session().Frame(), current.apartFrom, outcome};
	sfxt::Log("replay: %s played to frame %d (%s%s, %zu checkpoints compared%s)", current.name.c_str(), played.frames,
	          sfxt::battle::Name(ending.kind), current.exit == Current::Exit::Stop ? ", stopped by the player" : "", current.compared,
	          current.apartFrom ? ", verification differed" : current.compared ? ", compared checkpoints match" : "");
	return played;
}

std::optional<ReplayPlayback::Played> ReplayPlayback::TakePlayed()
{
	return std::exchange(played_, std::nullopt);
}

} // namespace sfxte
