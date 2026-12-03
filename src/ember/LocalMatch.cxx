// The developer's local battle from a room's match (LocalMatch.hxx).
#include "ember/LocalMatch.hxx"

#include "sfxt/Sfxt.hxx"

#include "sf4e/sf4e__RuntimeEvents.hxx"

#include <windows.h>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
using sfxt::game::Screen;

sf4e::room::MatchResult ResultOf(const std::optional<sfxt::game::BattleOutcome>& outcome) {
	if (!outcome || !outcome->known) return sf4e::room::MatchResult::Abort;
	if (outcome->winnerSide < 0) return sf4e::room::MatchResult::Draw;
	return outcome->winnerSide == 0 ? sf4e::room::MatchResult::P1Win : sf4e::room::MatchResult::P2Win;
}

const char* Name(sf4e::room::MatchResult result) {
	switch (result) {
	case sf4e::room::MatchResult::P1Win: return "P1 wins";
	case sf4e::room::MatchResult::P2Win: return "P2 wins";
	case sf4e::room::MatchResult::Draw: return "a draw";
	default: return "no result";
	}
}

} // namespace

bool LocalMatch::Enabled() {
	static const bool enabled = [] {
		char value[8] = {};
		return GetEnvironmentVariableA("SFXT_LOCAL_MATCH", value, sizeof value) && value[0] == '1';
	}();
	return enabled;
}

std::optional<ember::game::EntryRefusal> LocalMatch::Enter(const sfxt::game::BattleLaunch& launch) {
	sfxt::game::DisarmLaunch(); // a launch an earlier entry left armed is stale
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::ArmLaunch(launch)) {
		sfxt::Log("ember: the local battle cannot be armed: %s", sfxt::game::Describe(*refusal));
		return ember::game::EntryRefusal::UnsupportedMatch;
	}
	if (const std::optional<sfxt::game::EnterRefusal> refusal = sfxt::game::EnterVersus()) {
		sfxt::game::DisarmLaunch();
		sfxt::Log("ember: the local battle cannot start: %s", sfxt::game::Describe(*refusal));
		return ember::game::EntryRefusal::UnsupportedMatch;
	}
	// A new game starts clean, as SFV's RoomBattle::Bind does.
	facade::ClearBattleState();
	facade::CancelDeferredGgpoClose();
	facade::ResetGgpoBattleWatch();
	facade::ClearMatchNotice();
	phase_ = Phase::Entering;
	synced_ = live_ = false;
	result_ = sf4e::room::MatchResult::Abort;
	sfxt::Log("ember: the room's match starts a local battle (SFXT_LOCAL_MATCH: no netplay, each copy plays its own)");
	return std::nullopt;
}

void LocalMatch::OnSessionSynced() {
	sfxt::Log("ember: every member's battle has loaded");
	synced_ = true;
}

void LocalMatch::Drop() {
	if (phase_ != Phase::Entering) return;
	sfxt::game::DisarmLaunch();
	sfxt::game::RequestLeaveBattle(sfxt::game::LeaveReason::Aborted);
}

void LocalMatch::Leave(sfxt::game::LeaveReason reason) {
	if (phase_ == Phase::Idle) return;
	sfxt::game::RequestLeaveBattle(reason);
}

void LocalMatch::Poll() {
	if (phase_ == Phase::Idle) return;
	const Screen screen = sfxt::game::CurrentScreen();
	switch (phase_) {
	case Phase::Idle: return;
	case Phase::Entering:
		if (sfxt::game::TakeEnterFailed()) return Close("Versus did not start");
		if (screen != Screen::BattleRunning && screen != Screen::BattleFinished && screen != Screen::LeavingBattle) return;
		facade::NotifyRuntimeBattleLoaded();
		phase_ = Phase::Loaded;
		sfxt::Log("ember: the local battle has loaded; waiting for every member's");
		return;
	case Phase::Loaded:
	case Phase::Running:
		if (phase_ == Phase::Loaded && synced_) {
			// The rollback session's place: the runtime's start window ends when a battle is live and RUNNING.
			live_ = true;
			facade::NotifyGgpoSyncPhase(sf4e::GgpoSyncPhase::Running);
			phase_ = Phase::Running;
		}
		if (screen == Screen::BattleFinished) {
			result_ = ResultOf(sfxt::game::LastOutcome());
			sfxt::Log("ember: the local battle finished: %s", Name(result_));
			if (live_ && result_ != sf4e::room::MatchResult::Abort) facade::NotifyRuntimeMatchResult(result_, 0, 0, 0, false);
			phase_ = Phase::Returning;
		} else if (screen == Screen::LeavingBattle || screen == Screen::MainMenuLoading || screen == Screen::MainMenu) {
			phase_ = Phase::Returning;
		}
		return;
	case Phase::Returning:
		if (screen == Screen::MainMenu) Close("back at the main menu");
		return;
	}
}

void LocalMatch::Close(const char* why) {
	sfxt::game::DisarmLaunch();
	const bool ended = live_;
	if (ended) facade::NotifyMatchEnded();
	else facade::NotifyRuntimeBattleClosedWithoutSession();
	live_ = false;
	facade::NotifyGgpoSyncPhase(sf4e::GgpoSyncPhase::None);
	sfxt::Log("ember: the local battle closed (%s): %s", why, ended ? "the room hears the match's end" : "without a session");
	phase_ = Phase::Idle;
}

} // namespace sfxte
