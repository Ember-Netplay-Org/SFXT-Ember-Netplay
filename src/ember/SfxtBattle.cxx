// The library's Battle for SFxT (SfxtBattle.hxx).
#include "ember/SfxtBattle.hxx"

#include "ember/LocalMatch.hxx"
#include "ember/RoomLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include "sf4e/sf4e__RuntimeEvents.hxx"
#include "sf4e/sf4e__RuntimeSession.hxx"

#include <variant>

namespace sfxte {

namespace {

using namespace ember::game;
using sfxt::game::LeaveReason;

LocalMatch s_local;

// The room's current match as the session client holds it, null without one.
std::optional<RoomMatch> RoomMatchNow()
{
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) return std::nullopt;
	const auto& lobby = netplay->client._lobbyData;
	const auto& match = netplay->client._matchData;
	RoomMatch room;
	room.picks[0] = sf4e::selection::FromNative(match.chara[0]);
	room.picks[1] = sf4e::selection::FromNative(match.chara[1]);
	room.stage = match.stageID;
	room.rounds = lobby.roundCount;
	room.roundSeconds = lobby.roundTime.integral;
	room.seed = match.rngSeed;
	return room;
}

class SfxtBattle final : public Battle {
public:
	Entry Enter() override
	{
		if (!LocalMatch::Enabled()) {
			sfxt::Log("ember: the room's match cannot start here yet: SFxT Ember plays a room's match only with SFXT_LOCAL_MATCH=1 (developer)");
			return Entry::Rejected(EntryRefusal::UnsupportedMatch);
		}
		const std::optional<RoomMatch> room = RoomMatchNow();
		if (!room) return Entry::Deferred();
		const RoomLaunch launch = BattleLaunchFromRoom(*room);
		if (const auto* refused = std::get_if<LaunchRefused>(&launch)) {
			sfxt::Log("ember: the room's match is not one this copy can launch: %s", refused->why.c_str());
			return Entry::Rejected(refused->reason);
		}
		if (!sfxt::game::MainMenuInFront()) return Entry::Deferred();
		if (const std::optional<EntryRefusal> refusal = s_local.Enter(std::get<sfxt::game::BattleLaunch>(launch)))
			return Entry::Rejected(*refusal);
		return Entry::Entered();
	}
	void OnSessionSynced() override { s_local.OnSessionSynced(); }
	void DropNextBattle() override { s_local.Drop(); }
	bool Live() const override { return s_local.Live(); }
	void Retire(const char*) override { s_local.Leave(LeaveReason::Aborted); }
	void Abort(const char* reason, sf4e::NoticeSeverity severity, bool left) override
	{
		if (reason && *reason) sf4e::NetplayFacade::PushAlert(reason, severity);
		s_local.Leave(left ? LeaveReason::Aborted : LeaveReason::PeerLost);
	}
	void Fail() override { s_local.Leave(LeaveReason::Aborted); }
	bool ResultHeld() const override { return false; }
	bool ResultScreenShown() const override { return false; }
	sf4e::room::MatchResult GameResult() const override { return s_local.Result(); }
	unsigned RematchChoices() const override { return 0; }
	unsigned RematchDeclines() const override { return 0; }
	unsigned GamesPlayedInPlace() const override { return 0; }
	LinkSample Sample() const override { return {}; }
	int DisconnectCountdownMs() const override { return -1; }
	unsigned RecentRollbackFrames() const override { return 0; }
	sf4e::GamePing::Summary PingSummary() const override { return {}; }
	sf4e::RollbackHud::Totals RollbackTotals() const override { return {}; }
	void PollTelemetry() override {}
	void ResetPacing() override {}
	std::size_t SpectatorStreams() const override { return 0; }
	bool DrainingSpectators() const override { return false; }
	void SetDrainingSpectators(bool) override {}
	bool SpectatorBacklog(int&) const override { return false; }
	int VerificationHeldAt() const override { return -1; }
	void ClearVerification() override {}
};

SfxtBattle s_battle;

} // namespace

Battle& RoomBattleSide()
{
	return s_battle;
}

void PollBattle()
{
	s_local.Poll();
}

} // namespace sfxte
