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

std::optional<std::string> ReplayPlayback::Play(const std::filesystem::path& path, sfxt::netplay::LateSide late, bool meter)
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
	auto offer = ember::game::ReplayOffer(ember::game::Game().caps);
	offer.takeover = offer.takeover && armed.frames.front().inputs.machines == 2 && !late.frames;
	if (late.frames) offer.seek = false;
	current.lanes = std::make_shared<const sf4e::replaylane::Lanes>(sf4e::replaylane::Build(replays::RecordedInputs(armed)));
	if (auto error = Launch(armed.header.launch)) return refuse(*error);
	sfxt::Log("replay: playing %s: %zu frames, %zu checkpoints%s%s%s", name.c_str(), armed.frames.size(), armed.checkpoints.size(),
	          replay::EndedEarly(armed) ? ", ended early" : "", armed.stopped.empty() ? "" : "; the file stops: ", armed.stopped.c_str());
	controls_.Start(++sessions_, static_cast<int>(armed.frames.size()), offer, meter);
	current.seat = sfxt::netplay::ReplaySeat{std::move(current.replay.frames), late, &controls_};
	playing_ = std::move(current);
	return std::nullopt;
}

std::optional<std::string> ReplayPlayback::Launch(const sfxt::game::BattleLaunch& launch)
{
	sfxt::game::DisarmLaunch(); // a launch an earlier entry left armed is stale
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::ArmLaunch(launch)) {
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
		if (!battle.StartSession(current.seat, &why)) {
			sfxt::Log("replay: %s: the session did not start: %s", current.name.c_str(), why.c_str());
			battle.Leave(sfxt::game::LeaveReason::Aborted);
		}
	}
	if (current.started && !current.restarting && controls_.Verifiable()) Compare(current);
	if (Stoppable() && controls_.TakeRestore()) {
		current.restarting = true;
		battle.Leave(sfxt::game::LeaveReason::ReplayStopped);
	}

	// A battle may play several games in place; each result is logged at its frame.
	while (const std::optional<sfxt::battle::GameEvent> event = battle.TakeEvent()) {
		if (const auto* result = std::get_if<sfxt::battle::BattleResult>(&*event))
			sfxt::Log("replay: %s: game %zu result at frame %d: winner side %d, rounds %d-%d", current.name.c_str(),
			          ++current.games, result->stateFrame, result->winnerSide + 1, result->roundsWon[0], result->roundsWon[1]);
	}
	if (const std::optional<sfxt::battle::Ending> ending = battle.TakeEnding()) current.ended = ending;
	// Over once the main menu is back, or at once for a battle that never loaded.
	if (current.ended && (sfxt::game::CurrentScreen() == sfxt::game::Screen::MainMenu || !current.started)) {
		if (current.restarting) {
			if (auto error = Launch(current.replay.header.launch)) {
				sfxt::Log("replay: restart failed: %s", error->c_str());
			} else {
				current.started = current.restarting = false;
				current.ended.reset();
				current.compared = current.games = 0;
				return;
			}
		}
		played_ = Finish(current, *current.ended);
		playing_.reset();
		controls_ = {};
	}
}

void ReplayPlayback::PollControls()
{
	if (playing_) controls_.Publish(playing_->started ? Session().Frame() : 0, Stoppable());
}

bool ReplayPlayback::Stoppable() const
{
	if (!playing_ || !playing_->started || playing_->ended) return false;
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
	playing_->stopped = true;
	sfxt::Log("replay: %s: stopped by the player at frame %d", playing_->name.c_str(), battle_->Session().Frame());
	battle_->Leave(sfxt::game::LeaveReason::ReplayStopped);
}

void ReplayPlayback::Compare(Current& current) const
{
	const std::span<const sfxt::netplay::Checkpoint> played = battle_->Checkpoints();
	const std::vector<sfxt::netplay::Checkpoint>& recorded = current.replay.checkpoints;
	for (; current.compared < played.size(); ++current.compared) {
		const sfxt::netplay::Checkpoint& checkpoint = played[current.compared];
		const auto same = std::lower_bound(recorded.begin(), recorded.end(), checkpoint.frame,
		                                   [](const sfxt::netplay::Checkpoint& c, int frame) { return c.frame < frame; });
		if (current.apartFrom || same == recorded.end() || same->frame != checkpoint.frame || same->hash == checkpoint.hash) continue;
		current.apartFrom = checkpoint.frame;
		sfxt::Log("replay: %s plays apart from its recording from checkpoint %d (%016llx here, %016llx recorded)", current.name.c_str(),
		          checkpoint.frame, static_cast<unsigned long long>(checkpoint.hash), static_cast<unsigned long long>(same->hash));
	}
}

ReplayPlayback::Played ReplayPlayback::Finish(const Current& current, const sfxt::battle::Ending& ending)
{
	sfxt::game::DisarmLaunch();
	const Played played{battle_->Session().Frame(), current.apartFrom};
	sfxt::Log("replay: %s played to frame %d (%s%s, %zu checkpoints compared%s)", current.name.c_str(), played.frames,
	          sfxt::battle::Name(ending.kind), current.stopped ? ", stopped by the player" : "", current.compared,
	          current.apartFrom ? ", apart from its recording" : ", all as recorded");
	return played;
}

std::optional<ReplayPlayback::Played> ReplayPlayback::TakePlayed()
{
	return std::exchange(played_, std::nullopt);
}

} // namespace sfxte
