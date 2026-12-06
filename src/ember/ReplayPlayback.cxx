// A replay played again (ReplayPlayback.hxx).
#include "ember/ReplayPlayback.hxx"

#include "ember/ReplayRecording.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace sfxte {

namespace {

namespace replay = sfxt::replay;
using sfxt::battle::BattlePhase;

// More than any replay holds: kMostFrames of frames that change every frame, with the header and the checkpoints.
constexpr std::uintmax_t kMostFileBytes = 64ull << 20;

// The file's bytes, or nothing (*why says why).
std::optional<std::string> ReadFile(const std::filesystem::path& path, std::string* why)
{
	std::error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);
	if (error) {
		*why = "the file cannot be read (" + error.message() + ")";
		return std::nullopt;
	}
	if (size > kMostFileBytes) {
		*why = "the file is larger than any replay";
		return std::nullopt;
	}
	std::ifstream file(path, std::ios::binary);
	std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	if (!file && !file.eof()) {
		*why = "the file cannot be read";
		return std::nullopt;
	}
	return bytes;
}

} // namespace

void ReplayPlayback::Install(sfxt::battle::NetplayBattle& battle, std::string battleId)
{
	battle_ = &battle;
	battleId_ = std::move(battleId);
}

std::optional<std::string> ReplayPlayback::Play(const std::filesystem::path& path)
{
	const std::string name = path.filename().string();
	const auto refuse = [&name](std::string why) -> std::optional<std::string> {
		sfxt::Log("replay: %s cannot be played: %s", name.c_str(), why.c_str());
		return why;
	};
	if (!battle_) return refuse("the rollback core is not installed");
	if (playing_) return refuse("a replay is already playing");
	if (battle_->Phase() != BattlePhase::Idle || !sfxt::game::MainMenuInFront()) return refuse("a replay plays from the main menu, with no match on");
	std::string why;
	const std::optional<std::string> bytes = ReadFile(path, &why);
	if (!bytes) return refuse(why);
	Current current{name};
	if (!replay::Decode(*bytes, &current.replay, &why)) return refuse("it is not a replay this build reads: " + why);
	if (const std::optional<std::string> unplayable = replay::Unplayable(current.replay, ThisCopy(battleId_))) return refuse(*unplayable);
	const sfxt::game::BattleLaunch& launch = current.replay.header.launch;
	sfxt::game::DisarmLaunch(); // a launch an earlier entry left armed is stale
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::ArmLaunch(launch)) {
		return refuse(std::string("its match cannot be launched here: ") + sfxt::game::Describe(*refusal));
	}
	if (const std::optional<sfxt::game::EnterRefusal> refusal = sfxt::game::EnterVersus()) {
		sfxt::game::DisarmLaunch();
		return refuse(std::string("its match cannot start: ") + sfxt::game::Describe(*refusal));
	}
	battle_->Arm(launch.seed);
	const replay::Replay& armed = current.replay;
	sfxt::Log("replay: playing %s: %zu frames, %zu checkpoints%s%s%s", name.c_str(), armed.frames.size(), armed.checkpoints.size(),
	          replay::EndedEarly(armed) ? ", ended early" : "", armed.stopped.empty() ? "" : "; the file stops: ", armed.stopped.c_str());
	playing_ = std::move(current);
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
		if (!battle.StartSession(sfxt::netplay::ReplaySeat{std::move(current.replay.frames)}, &why)) {
			sfxt::Log("replay: %s: the session did not start: %s", current.name.c_str(), why.c_str());
			battle.Leave(sfxt::game::LeaveReason::Aborted);
		}
	}
	Compare(current);
	if (const std::optional<sfxt::battle::BattleResult> result = battle.TakeResult()) {
		sfxt::Log("replay: %s: result at frame %d: winner side %d, rounds %d-%d", current.name.c_str(), result->stateFrame,
		          result->winnerSide + 1, result->roundsWon[0], result->roundsWon[1]);
	}
	if (const std::optional<sfxt::battle::Ending> ending = battle.TakeEnding()) current.ended = ending;
	// Over once the main menu is back, or at once for a battle that never loaded.
	if (current.ended && (sfxt::game::CurrentScreen() == sfxt::game::Screen::MainMenu || !current.started)) {
		Finish(current, *current.ended);
		playing_.reset();
	}
}

void ReplayPlayback::Compare(Current& current) const
{
	const std::span<const sfxt::netplay::Checkpoint> played = battle_->Checkpoints();
	const std::vector<sfxt::netplay::Checkpoint>& recorded = current.replay.checkpoints;
	for (; current.compared < played.size(); ++current.compared) {
		const sfxt::netplay::Checkpoint& checkpoint = played[current.compared];
		const auto same = std::lower_bound(recorded.begin(), recorded.end(), checkpoint.frame,
		                                   [](const sfxt::netplay::Checkpoint& c, int frame) { return c.frame < frame; });
		if (current.apart || same == recorded.end() || same->frame != checkpoint.frame || same->hash == checkpoint.hash) continue;
		current.apart = true;
		sfxt::Log("replay: %s plays apart from its recording from checkpoint %d (%016llx here, %016llx recorded)", current.name.c_str(),
		          checkpoint.frame, static_cast<unsigned long long>(checkpoint.hash), static_cast<unsigned long long>(same->hash));
	}
}

void ReplayPlayback::Finish(const Current& current, const sfxt::battle::Ending& ending)
{
	sfxt::game::DisarmLaunch();
	sfxt::Log("replay: %s played to frame %d (%s, %zu checkpoints compared%s)", current.name.c_str(), battle_->Session().Frame(),
	          sfxt::battle::Name(ending.kind), current.compared, current.apart ? ", apart from its recording" : ", all as recorded");
}

} // namespace sfxte
