// The library's Battle for SFxT (RoomBattle.hxx).
#include "ember/RoomBattle.hxx"
#include "ember/RoomBattleInstall.hxx"

#include "ember/SfxtFightChat.hxx"

#include "ember/RoomLaunch.hxx"
#include "ember/RoomWatch.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "netplay/SfxtInput.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/Localization.hxx"
#include "session/MatchAuthority.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeSession.hxx"

#include <ggponet.h>
#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
using sfxt::battle::BattlePhase;
using sfxt::battle::Ending;
using sfxt::game::LeaveReason;

static_assert(sizeof(sfxt::netplay::SfxtInput) == sf4e::session::GgpoInputBytes, "one machine's input is the room's GGPO input");

// The room's current match as the session client holds it, null without one.
std::optional<RoomMatch> RoomMatchNow() {
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) return std::nullopt;
	const auto& lobby = netplay->client._lobbyData;
	const auto& match = netplay->client._matchData;
	RoomMatch room;
	room.fighters = static_cast<int>(match.Fighters()); // four at a table of pairs, in its pair play
	room.pairPlay = lobby.pairPlay;
	for (std::size_t slot = 0; slot < match.Fighters(); ++slot) {
		room.picks[slot] = sf4e::selection::FromNative(match.CharaOf(slot));
		room.payloads[slot] = match.PayloadOf(slot);
	}
	room.stage = match.stageID;
	room.rounds = lobby.roundCount;
	room.roundSeconds = lobby.roundTime.integral;
	room.seed = match.rngSeed;
	room.gameRule = lobby.gameRule;
	return room;
}

sf4e::room::MatchResult RoomResultOf(const sfxt::battle::BattleResult& result) {
	if (result.winnerSide < 0) return sf4e::room::MatchResult::Draw;
	return result.winnerSide == 0 ? sf4e::room::MatchResult::P1Win : sf4e::room::MatchResult::P2Win;
}

// The netplay layer's lines go to sfxt.log as they are.
void NetplayLine(std::string_view line) {
	sfxt::Log("%.*s", static_cast<int>(line.size()), line.data());
}

// The sound module's lines (its battle tallies and warnings; with the lab's detail, every play and real sound).
void SoundLine(const char* line) {
	sfxt::Log("%s", line);
}

const sfxt::battle::MatchFlow kGameFlow = {&sfxt::game::TakeLaunchedBattle, &sfxt::game::RequestLeaveBattle};

// This fighter's Rematch prompt bits for one frame (the library's, over the WIN the room holds).
unsigned PromptBits() {
	return facade::LocalRematchPromptBits();
}

// Whether this process's battle holds its WIN for the prompt (game/MenuFlow's UPDATE task asks it).
bool PromptHeld() {
	return RoomBattles().Holding();
}

} // namespace

bool RoomBattle::Install(sfxt::game::BattlePatches::MatchStarted matchStarted, const NetplayDevelopment& development,
                         const std::filesystem::path& dataDir) {
	replay_.SetDataDir(dataDir);
	std::string why;
	stack_ = sfxt::battle::BattleStack::Install(&NetplayLine, matchStarted, &why);
	if (!stack_) {
		sfxt::game::SetResultHold(nullptr);
		rematchAvailable_ = false;
		sfxt::Log("netplay: the rollback core is not installed (%s): room matches are refused", why.c_str());
		return false;
	}
	stack_->Sound().SetLog(&SoundLine, development.soundDetail);
	netplay_.emplace(stack_->Game(), kGameFlow, &NetplayLine);
	netplay_->SetPromptSource(&PromptBits);
	// The WIN of a game that may go on in place is this battle's to hold (game/MenuFlow's UPDATE task). The game's own
	// Restart needs its address row, which is the process's: the ask is answered here, before any battle is bound.
	rematchAvailable_ = netplay_->RestartAvailable();
	sfxt::game::SetResultHold(rematchAvailable_ ? &PromptHeld : nullptr);
	if (!rematchAvailable_)
		sfxt::Log("netplay: rematch in place is off: this game's Restart message table is not in the exe");
	if (stack_->Addresses().replay.padsPlayback.Present())
		playback_.Install(*netplay_, std::string(stack_->Game().BuildId()));
	netplay_->SetPadSource(development.pads);
	netplay_->SetLocalHold(&fightchat::FightHold);
	sfxt::battle::SaveWatch* watch = development.watchSaves ? development.watchSaves(stack_->Game()) : nullptr;
	netplay_->SetSaveWatch(watch);
	if (development.tuneBattle) development.tuneBattle(*netplay_);
	routeSession_ = development.routeSession;
	forcedDesyncFrom_ = development.desyncFrom;
	if (forcedDesyncFrom_ >= 0) sfxt::Log("netplay: a forced desync from GGPO frame %d (SFXT_DEV_DESYNC)", forcedDesyncFrom_);
	sfxt::game::SetBattleDriver(&*netplay_);
	sfxt::game::SetFrameEndClient(&*netplay_);
	sfxt::Log("netplay: the rollback core plays room matches%s%s%s", development.pads ? " (this machine's side: a bot)" : "",
	          watch ? " (saves watched: the lab's coverage line, SFXT_LAB_FRAMES, SFXT_PRESENT_PROBE)" : "", development.soundDetail ? " (every sound logged: SFXT_LAB_SOUND)" : "");
	return true;
}

ember::game::Battle::Entry RoomBattle::Enter() {
	using ember::game::EntryRefusal;
	if (!netplay_) {
		sfxt::Log("ember: the room's match cannot start: the rollback core is not installed");
		return Entry::Rejected(EntryRefusal::UnsupportedMatch);
	}
	const std::optional<RoomMatch> room = RoomMatchNow();
	if (!room) return Entry::Deferred();
	const RoomLaunch launch = BattleLaunchFromRoom(*room);
	if (const auto* refused = std::get_if<LaunchRefused>(&launch)) {
		sfxt::Log("ember: the room's match is not one this copy can launch: %s", refused->why.c_str());
		return Entry::Rejected(refused->reason);
	}
	if (!sfxt::game::MainMenuInFront() || netplay_->Phase() != BattlePhase::Idle || playback_.Playing()) return Entry::Deferred();
	sfxt::game::DisarmLaunch(); // a launch an earlier entry left armed is stale
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::ArmLaunch(std::get<sfxt::game::BattleLaunch>(launch))) {
		sfxt::Log("ember: the room's match cannot be armed: %s", sfxt::game::Describe(*refusal));
		return Entry::Rejected(EntryRefusal::UnsupportedMatch);
	}
	if (const std::optional<sfxt::game::EnterRefusal> refusal = sfxt::game::EnterVersus()) {
		sfxt::game::DisarmLaunch();
		sfxt::Log("ember: the room's match cannot start: %s", sfxt::game::Describe(*refusal));
		return Entry::Rejected(EntryRefusal::UnsupportedMatch);
	}
	netplay_->Arm(room->seed);
	heldResult_.reset();
	gamesInPlace_ = 0;
	launched_ = std::get<sfxt::game::BattleLaunch>(launch);
	replay_.Begin(*room, *launched_, stack_->Game().BuildId());
	// A new game starts clean, as SFV's RoomBattle::Bind does.
	facade::ClearBattleState();
	facade::CancelDeferredGgpoClose();
	facade::ResetGgpoBattleWatch();
	facade::ClearMatchNotice();
	entered_ = true;
	loadedTold_ = linkWarned_ = peerLossTold_ = false;
	ended_.reset();
	endpoints_ = {};
	seat_.reset();
	streamLossTold_ = false;
	gameResult_ = sf4e::room::MatchResult::Abort;
	telemetry_.Reset();
	phase_ = sf4e::GgpoSyncPhase::Starting; // as SFV's: the runtime hears Synchronizing first
	return Entry::Entered();
}

void RoomBattle::OnSessionSynced() {
	if (!netplay_ || !entered_) return;
	const auto leave = [this](const char* why) {
		sfxt::Log("netplay: the room's match leaves before its session: %s", why);
		netplay_->Leave(LeaveReason::Aborted);
	};
	if (!facade::GetRuntimeMatchEndpoints(endpoints_)) return leave("the runtime has no endpoints for it");
	std::string refused;
	seat_ = roomwatch::SeatFor(endpoints_, &refused);
	if (!seat_) return leave(refused.c_str());
	// The lab's route moves one link; a table of pairs' fighter has three and goes direct.
	if (routeSession_ && !sfxt::netplay::ChangeOneLink(*seat_, routeSession_))
		sfxt::Log("netplay: the lab's session route carries one link; this seat (%s) goes direct", sfxt::netplay::Label(*seat_).c_str());
	const sfxt::netplay::GgpoLink link = *sfxt::netplay::LinkOf(*seat_); // a room's seat always has one
	// The library's freeze diagnostics name this one end in their log (a table of pairs' other two are in the session's).
	facade::ReportGgpoTransport(link.remote.host.c_str(), link.remote.port);
	// The room's match session holds the local port until GGPO takes it.
	facade::ReleaseRuntimePortToGgpo();
	std::string why;
	if (!netplay_->StartSession(*seat_, &why)) {
		facade::PushAlert(sf4e::loc::T("runtime.authorized_connection_unavailable"));
		sfxt::Log("netplay: the session did not start: %s", why.c_str());
		netplay_->Leave(LeaveReason::Aborted);
		return;
	}
	facade::NoteRuntimeMatchStart(endpoints_);
	replay_.Session(*seat_);
	if (const sfxt::netplay::WatcherSeat* watcher = Watched()) {
		sfxt::Log("netplay: room match watched from slot %zu, local port %u, P1's port %u (the fighters' delay %d%s)",
		          endpoints_.localSlot, link.localPort, link.remote.port, watcher->fightersDelay, watcher->ownDelays ? ", their own" : "");
		return;
	}
	const auto& fighter = std::get<sfxt::netplay::FighterSeat>(*seat_);
	telemetry_.AppliedDelay(fighter.inputDelay, true);
	sfxt::Log("netplay: room match as %s (fighter %d of %d), local port %u, the fighter across's port %u, delay %d, %zu watcher(s)",
	          sfxt::netplay::Label(*seat_).c_str(), fighter.player + 1, fighter.machines, link.localPort, link.remote.port,
	          fighter.inputDelay, fighter.watchers.size());
}

void RoomBattle::Poll() {
	if (netplay_) publishedPhase_ = netplay_->Phase();
	if (netplay_) roomwatch::EndDroppedLinks(*netplay_); // P1's, also while its session stays for them
	playback_.Poll();
	if (!netplay_ || !entered_) return;
	sfxt::battle::NetplayBattle& battle = *netplay_;
	if (battle.Phase() == BattlePhase::Armed && sfxt::game::TakeEnterFailed()) {
		sfxt::Log("netplay: Versus did not start");
		battle.Disarm();
	}
	// The runtime's teardown of a failed match (or a closed room) aborts only a live session (Live) and drops only an
	// armed launch: a battle held for its session would wait forever, so it hears from here that the match is gone (the
	// runtime's own match session no longer live, as SFV Ember's RoomBattle asks before its session starts).
	if (!facade::IsRuntimeMatchLive()) battle.MatchGone();
	// Told once the battle is bound to the match and has not left it (a battle that left at once, Alone, is no load).
	const BattlePhase phase = battle.Phase();
	if (!loadedTold_ && phase != BattlePhase::Idle && phase != BattlePhase::Armed && phase != BattlePhase::Alone) {
		loadedTold_ = true;
		facade::NotifyRuntimeBattleLoaded();
		sfxt::Log("netplay: the room's battle has loaded; waiting for every member's");
	}
	if (battle.Phase() == BattlePhase::Synchronizing || battle.Phase() == BattlePhase::Running)
		NoteSyncPhase(battle.Session().Running() ? sf4e::GgpoSyncPhase::Running : sf4e::GgpoSyncPhase::Synchronizing);
	NoteLink();
	replay_.Follow(battle);
	// The battle's games, in order: a result, then the battle's own Restart (the frame's prompt decision in GameBattle's
	// Advance) that starts the next game, each once its frame is confirmed, so no rollback reports a game that was not
	// played or did not start.
	while (const std::optional<sfxt::battle::GameEvent> event = battle.TakeEvent()) {
		if (const auto* result = std::get_if<sfxt::battle::BattleResult>(&*event)) {
			replay_.Result(*result);
			NoteResult(*result);
		} else if (heldResult_ && !ended_) {
			ContinueInPlace();
		}
	}
	if (const std::optional<Ending> ending = battle.TakeEnding()) ended_ = ending;
	// The room hears the end once the main menu is back (the shell opens over it then), or at once for a match whose
	// Versus never started.
	if (ended_ && (sfxt::game::CurrentScreen() == sfxt::game::Screen::MainMenu || !loadedTold_)) Close(*ended_);
}

void RoomBattle::NoteSyncPhase(sf4e::GgpoSyncPhase phase) {
	if (phase == phase_) return;
	phase_ = phase;
	facade::NotifyGgpoSyncPhase(phase);
}

void RoomBattle::NoteLink() {
	const sfxt::netplay::RollbackSession& session = netplay_->Session();
	const bool finished = gameResult_ != sf4e::room::MatchResult::Abort; // a link lost after the result is no news
	if (Watched()) return roomwatch::NoteStreamLoss(session, finished, streamLossTold_);
	const bool warned = LiveSession() && session.LinkState().warning && !finished;
	if (warned != linkWarned_) {
		linkWarned_ = warned;
		if (warned) facade::PushAlert(sf4e::loc::T("runtime.connection_unstable_prediction"), sf4e::NoticeSeverity::Warning);
		else if (LiveSession()) facade::PushAlert(sf4e::loc::T("runtime.connection_restored"), sf4e::NoticeSeverity::Info);
	}
	const bool peerLost = session.GetFailure() == sfxt::netplay::RollbackSession::Failure::PeerLeft;
	if (peerLost && !peerLossTold_) {
		peerLossTold_ = true;
		if (!finished) facade::PushAlert(sf4e::loc::T("runtime.opponent_disconnected"), sf4e::NoticeSeverity::Error);
	}
}

void RoomBattle::Close(const Ending& ending) {
	// A result still held over its WIN is this match's last game: the room hears it as the match's end.
	if (heldResult_) ReportResult(*heldResult_, false);
	heldResult_.reset();
	replay_.Finish(ending, *netplay_);
	sfxt::game::DisarmLaunch();
	// The room hears the match's end while P1's session may still serve its watchers: the runtime then decides whether it
	// drains them (SetDrainingSpectators), and the session closes now when it does not.
	if (ending.sessionStarted) facade::NotifyMatchEnded();
	else facade::NotifyRuntimeBattleClosedWithoutSession();
	if (!draining_) netplay_->ReleaseWatchers();
	NoteSyncPhase(sf4e::GgpoSyncPhase::None);
	sfxt::Log("netplay: the room's match closed (%s): %s", sfxt::battle::Name(ending.kind),
	          ending.sessionStarted ? "the room hears the match's end" : "without a session");
	entered_ = false;
	ended_.reset();
}

void RoomBattle::DropNextBattle() {
	if (!netplay_ || netplay_->Phase() != BattlePhase::Armed) return;
	sfxt::game::DisarmLaunch();
	netplay_->Leave(LeaveReason::Aborted);
}

void RoomBattle::NoteResult(const sfxt::battle::BattleResult& result) {
	gameResult_ = RoomResultOf(result);
	// A watcher's battle goes on where its fighters do: the prompt's decision is their stream's, and any game that ends
	// may go on in place with them. A fighter's result is held only where the room offers the next game; the held result
	// is what lets this machine's runtime send its prompt bits (the decision reads nothing else of it).
	const bool offered = rematchAvailable_ && (Watched() || facade::RematchInPlaceOffered(gameResult_));
	if (!offered) {
		ReportResult(result, false);
		return;
	}
	heldResult_ = result;
	sfxt::Log("rematch: game %u over, its WIN held for the prompt (winner side %d, rounds %d-%d)", gamesInPlace_ + 1,
	          result.winnerSide + 1, result.roundsWon[0], result.roundsWon[1]);
}

void RoomBattle::ContinueInPlace() {
	const sfxt::battle::BattleResult result = *heldResult_;
	// The room hears this game now, as a game of the running match; a watcher counts what its stream showed.
	ReportResult(result, true);
	heldResult_.reset();
	// One file is the battle: its frames carry the restart, and its result records name every game it played.
	sfxt::Log("rematch: the next game starts in place (game %u)", gamesInPlace_ + 1);
}

void RoomBattle::ReportResult(const sfxt::battle::BattleResult& result, bool continued) {
	gameResult_ = RoomResultOf(result);
	if (Watched()) {
		if (continued) facade::NotifyRuntimeWatchedGame(gameResult_);
		return;
	}
	facade::NotifyRuntimeMatchResult(gameResult_, static_cast<std::uint64_t>(result.stateFrame),
	                                 static_cast<std::uint64_t>(result.confirmedInput), gamesInPlace_, continued);
	if (continued) ++gamesInPlace_;
}

bool RoomBattle::Holding() const {
	// A live session keeps the WIN: its frames decide the prompt, a room match's and a replay's alike. If another
	// fighter's machine goes, the battle leaves as it did before a rematch existed (the session alone never releases on its own).
	// Game thread: MenuFlow's UPDATE task.
	return netplay_ && netplay_->HoldsWin();
}

unsigned RoomBattle::RematchChoices() const {
	return heldResult_ && netplay_ ? netplay_->Prompt().Choices() : 0;
}

const sfxt::netplay::RollbackSession* RoomBattle::LiveSession() const {
	return netplay_ && netplay_->Session().Live() && !playback_.Playing() ? &netplay_->Session() : nullptr;
}

bool RoomBattle::Live() const {
	return LiveSession() != nullptr;
}

void RoomBattle::Retire(const char* label) {
	sfxt::Log("netplay: the runtime retires the match (%s)", label ? label : "");
	if (!netplay_) return;
	netplay_->Leave(LeaveReason::Aborted);
	netplay_->ReleaseWatchers();
}

void RoomBattle::Abort(const char* reason, sf4e::NoticeSeverity severity, bool left) {
	if (reason && *reason) facade::PushAlert(reason, severity);
	if (netplay_) netplay_->Leave(left ? LeaveReason::Aborted : LeaveReason::PeerLost);
}

void RoomBattle::Fail() {
	if (netplay_) netplay_->Leave(LeaveReason::Aborted);
}

ember::game::LinkSample RoomBattle::Sample() const {
	ember::game::LinkSample sample;
	const sfxt::netplay::RollbackSession* session = LiveSession();
	if (!session) return sample;
	const sfxt::netplay::RollbackSession::Link link = session->LinkState();
	sample.connectionWarning = link.warning;
	sample.predictionStalled = link.stalled;
	sample.disconnectCountdownMs = DisconnectCountdownMs();
	sample.pingMs = telemetry_.Ping(GetTickCount64());
	sample.appliedDelay = link.appliedDelay;
	// GGPO's players are the match's seats in order (the room's TableSeats), so each fighter's own link is its seat's.
	static_assert(sfxt::netplay::kMaxMachines == sf4e::MaxMatchSeats);
	for (std::size_t seat = 0; seat < sf4e::MaxMatchSeats; ++seat) sample.seats[seat] = {seatPings_[seat], link.interrupted[seat]};
	const sfxt::netplay::WatcherSeat* watcher = Watched();
	sample.localFighter = !watcher;
	if (watcher) {
		sample.spectator = true;
		sample.spectatorBacklog = session->WatchedBacklog();
		sample.appliedDelay = watcher->fightersDelay;
		sample.ownDelays = watcher->ownDelays;
	}
	return sample;
}

int RoomBattle::DisconnectCountdownMs() const {
	const sfxt::netplay::RollbackSession* session = LiveSession();
	return session && session->LinkState().warning ? session->LinkState().disconnectCountdownMs : -1;
}

unsigned RoomBattle::RecentRollbackFrames() const {
	const sfxt::netplay::RollbackSession* session = LiveSession();
	return session ? session->RecentRollbackFrames() : 0;
}

sf4e::RollbackHud::Totals RoomBattle::RollbackTotals() const {
	return netplay_ ? netplay_->Session().RollbackTotals() : sf4e::RollbackHud::Totals{};
}

void RoomBattle::PollTelemetry() {
	const sfxt::netplay::RollbackSession* session = LiveSession();
	if (!session) return;
	const std::uint64_t now = GetTickCount64();
	if (!telemetry_.PollDue(now)) return;
	const std::optional<sfxt::netplay::RollbackSession::Rift> rift = session->LinkState().warning ? std::nullopt : session->ReadRift();
	telemetry_.Sample(now, rift ? rift->pingMs : -1);
	seatPings_ = rift ? rift->pingByPlayer : sfxt::netplay::RollbackSession::Rift{}.pingByPlayer;
}

std::size_t RoomBattle::SpectatorStreams() const {
	return netplay_ ? netplay_->Session().ServedWatchers() : 0;
}

void RoomBattle::SetDrainingSpectators(bool draining) {
	draining_ = draining;
	if (!draining && netplay_) netplay_->ReleaseWatchers();
}

bool RoomBattle::SpectatorBacklog(int& frames) const {
	frames = netplay_ ? netplay_->Session().WatchedBacklog() : -1;
	return frames >= 0;
}

RoomBattle& RoomBattles() {
	static RoomBattle battle;
	return battle;
}

const char* RoomBattlePhaseName() {
	const BattlePhase phase = RoomBattles().PublishedPhase();
	return phase != BattlePhase::Idle ? sfxt::battle::Name(phase) : nullptr;
}

bool InstallRoomBattles(void (*matchStarted)(), const NetplayDevelopment& development, const std::wstring& dataDir) {
	return RoomBattles().Install(matchStarted, development, dataDir);
}

} // namespace sfxte
