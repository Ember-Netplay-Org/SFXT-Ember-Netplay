#include "battle/NetplayBattle.hxx"

#include "game/VersusRematch.hxx"

#include <chrono>
#include <utility>
#include <variant>

namespace sfxt::battle {

namespace {

using netplay::RollbackSession;
using StepResult = RollbackSession::StepResult;

// A pacing line every 15 s of frames, and one at the battle's end.
constexpr int kPaceLineFrames = 900;
// After the result, the other machine has left its battle once GGPO has held this one this many updates in a row (half a
// second; a lagging link's stalls are a few frames): the outro then plays on alone.
constexpr int kOutroStallFrames = 30;

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

game::LeaveReason LeaveFor(RollbackSession::Failure failure) {
	switch (failure) {
	case RollbackSession::Failure::PeerLeft:
	case RollbackSession::Failure::CannotSend: return game::LeaveReason::PeerLost;
	default: return game::LeaveReason::Aborted;
	}
}

} // namespace

const char* Name(BattlePhase phase) {
	switch (phase) {
	case BattlePhase::Idle: return "idle";
	case BattlePhase::Armed: return "armed";
	case BattlePhase::Loaded: return "loaded";
	case BattlePhase::Synchronizing: return "synchronizing";
	case BattlePhase::Running: return "running";
	case BattlePhase::Finished: return "finished";
	case BattlePhase::Alone: return "alone";
	}
	return "?";
}

const char* Name(Ending::Kind kind) {
	switch (kind) {
	case Ending::Kind::Finished: return "finished";
	case Ending::Kind::Failed: return "failed";
	case Ending::Kind::Left: return "left";
	case Ending::Kind::NotPlayed: return "not played";
	}
	return "?";
}

NetplayBattle::NetplayBattle(GameBattle& game, MatchFlow flow, netplay::LogSink log)
	: game_(game), flow_(flow), log_(std::move(log)), times_(log_), session_(game) {
	game_.SetStepClock(&times_);
}

NetplayBattle::~NetplayBattle() {
	CloseSession();
	game_.SetStepClock(nullptr);
	if (game_.Bound()) game_.Unbind();
}

void NetplayBattle::EndSaveWatch() {
	if (saveWatchOpen_) game_.Watch()->End();
	saveWatchOpen_ = false;
}

// The session closes, and a save watch's battle with it.
void NetplayBattle::CloseSession() {
	EndSaveWatch();
	session_.Close();
}

void NetplayBattle::EndSession() {
	EndSaveWatch();
	if (endKind_ != Ending::Kind::Finished || !session_.DrainWatchers()) session_.Close();
}

void NetplayBattle::ReleaseWatchers() {
	if (session_.Draining()) session_.Close();
}

bool NetplayBattle::Arm(std::uint32_t seed) {
	if (phase_ != BattlePhase::Idle) return false;
	seed_ = seed;
	phase_ = BattlePhase::Armed;
	endKind_.reset();
	ending_.reset();
	events_.clear();
	sessionStarted_ = false;
	stalledAfterResult_ = 0;
	// A new match ends the last one's drain of its watchers. Its session is then closed, but its run stays readable: its
	// failure would read as this match's (a peer lost there told again here, over the whole next match).
	ReleaseWatchers();
	session_.Forget();
	// The last match's intro ask and any Start press made before this one are not this match's.
	sceneRequest_ = {};
	game::TakeStartPress();
	netplay::Logf(log_, "netplay: armed for the next launched battle, seed %08x", seed);
	return true;
}

void NetplayBattle::Disarm() {
	if (phase_ != BattlePhase::Armed) return;
	End(Ending::Kind::NotPlayed);
}

bool NetplayBattle::StartSession(const netplay::Seat& seat, std::string* why, game::Lineup lineup) {
	if (phase_ != BattlePhase::Loaded) {
		*why = std::string("no battle waits for its session (") + Name(phase_) + ")";
		return false;
	}
	// A room knows its lineup. Machine count alone cannot distinguish co-op from singles.
	if (!game::ValidLineup(lineup)) {
		*why = "the session roster does not match the launch lineup";
		return false;
	}
	const int machines = netplay::MachinesOf(seat);
	const DirectorSlots slots = DirectorSlots::RoomSeats(lineup);
	if (!slots.Seats(lineup, machines)) {
		*why = "the session roster does not match the launch lineup";
		return false;
	}
	if (!session_.Start({seat, log_}, why)) return false;
	saveWatchOpen_ = game_.Watch() != nullptr;
	if (saveWatchOpen_) game_.Watch()->Begin(++sessions_, seat);
	sessionStarted_ = true;
	times_.Begin(); // after the session's start, which starts the diagnostics' counts over (ResetForMatch)
	game_.ConfigureLineup(lineup);
	// Do not turn a Start tap during loading or the barrier into a scene request.
	sceneRequest_ = {};
	game::TakeStartPress();
	if (const auto* replay = std::get_if<netplay::ReplaySeat>(&session_.SessionSeat()); replay && replay->NativeWatch())
		game_.WatchReplay(replay->frames);
	const auto* fighter = std::get_if<netplay::FighterSeat>(&seat);
	localSeat_ = netplay::Label(seat);
	localSlot_ = fighter ? slots.slotOf[static_cast<std::size_t>(fighter->player)] : 0;
	if (padSource_) padSource_->BeginBattle(game::SidePlayersOf(lineup));
	pacer_.Reset();
	phase_ = BattlePhase::Synchronizing;
	return true;
}

NetplayBattle::Restore NetplayBattle::RestoreReplay(int target) {
	if (phase_ != BattlePhase::Running && phase_ != BattlePhase::Finished) return Restore::Missing;
	const auto restored = session_.RestoreReplay(target);
	if (!restored) return session_.Failed() ? Restore::Failed : Restore::Missing;
	const int frame = *restored;
	sceneRequest_ = {};
	while (!checkpoints_.empty() && checkpoints_.back().frame > frame) checkpoints_.pop_back();
	for (auto& recent : recentParts_)
		if (recent.checkpoint.frame > frame) recent = {};
	events_.clear();
	phase_ = BattlePhase::Running;
	endKind_.reset();
	stalledAfterResult_ = 0;
	netplay::Logf(log_, "replay: restored frame %d in battle, target %d", frame, target);
	return Restore::Loaded;
}

void NetplayBattle::Leave(game::LeaveReason reason) {
	switch (phase_) {
	case BattlePhase::Idle: return;
	case BattlePhase::Armed:
		flow_.requestLeave(reason); // a Versus being entered for it leaves as soon as it can
		End(Ending::Kind::NotPlayed);
		return;
	case BattlePhase::Alone:
		if (!leave_) {
			leave_ = reason;
			flow_.requestLeave(reason);
		}
		return;
	case BattlePhase::Loaded:
	case BattlePhase::Synchronizing:
	case BattlePhase::Running:
		endKind_ = Ending::Kind::Left;
		[[fallthrough]];
	case BattlePhase::Finished:
		GoAlone(reason, game::Describe(reason));
		return;
	}
}

void NetplayBattle::MatchGone() {
	if (phase_ != BattlePhase::Loaded) return;
	netplay::Logf(log_, "netplay: the room's match is gone while its battle waits for the session");
	Leave(game::LeaveReason::Aborted);
}

std::optional<GameEvent> NetplayBattle::TakeEvent() {
	if (events_.empty()) return std::nullopt;
	const GameEvent event = events_.front();
	events_.pop_front();
	return event;
}

std::optional<Ending> NetplayBattle::TakeEnding() {
	return std::exchange(ending_, std::nullopt);
}

int NetplayBattle::Update(game::BattleUpdate& update) {
	if (phase_ == BattlePhase::Armed && flow_.takeLaunchedBattle()) Begin(update.System());
	if (!system_ || update.System() != system_) return update.RunOriginal();
	switch (phase_) {
	case BattlePhase::Loaded: return game_.LastUpdateResult(); // held until the session starts
	case BattlePhase::Synchronizing:
	case BattlePhase::Running:
	case BattlePhase::Finished: return Step();
	case BattlePhase::Alone:
	case BattlePhase::Idle:
	case BattlePhase::Armed: break;
	}
	return update.RunOriginal();
}

void NetplayBattle::Begin(void* system) {
	system_ = system;
	std::string why;
	if (!game_.Bind(system, seed_, &why)) {
		endKind_ = Ending::Kind::Failed;
		GoAlone(game::LeaveReason::Aborted, ("not playable under rollback: " + why).c_str());
		return;
	}
	phase_ = BattlePhase::Loaded;
	fought_ = false;
	checkpoints_.clear();
	recentParts_.fill(netplay::HashedCheckpoint{});
	nextPaceLine_ = kPaceLineFrames;
	// "battle System" starts a battle for tools/checkpoints.py.
	netplay::Logf(log_, "battle System %p: netplay, seed %08x; held until every member's battle has loaded", system, seed_);
}

int NetplayBattle::Step() {
	const int frame = session_.Frame();
	netplay::SfxtInput local;
	local.pad[0] = padSource_ ? padSource_->PadFor(localSlot_, frame) : game_.ReadLocalPad(kLocalPadSlot);
	if (localHold_) local.pad[0] = static_cast<std::uint16_t>(local.pad[0] & ~localHold_());
	local.prompt = LocalPrompt();
	const bool fightFrame = !game_.InputsIgnored();
	const auto started = std::chrono::steady_clock::now();
	const StepResult step = session_.Step(local);
	times_.Stepped(MsSince(started));
	if (step == StepResult::Advanced) {
		if (phase_ == BattlePhase::Synchronizing) {
			phase_ = BattlePhase::Running;
			netplay::Logf(log_, "netplay: the session runs; first frame %d", frame);
		}
		if (fightFrame && !fought_) {
			fought_ = true;
			netplay::Logf(log_, "netplay: first fight frame %d", frame);
		}
	}
	stalledAfterResult_ = phase_ == BattlePhase::Finished && step == StepResult::PredictionStall ? stalledAfterResult_ + 1 : 0;
	pacer_.Sample(session_);
	AfterGgpoCalls();
	if (session_.Frame() >= nextPaceLine_) {
		nextPaceLine_ += kPaceLineFrames;
		LogPacing("15 s");
	}
	// A replay's frames are all played: the battle leaves (finished when its result was taken on the way).
	if (step == StepResult::Ended) Leave(game::LeaveReason::ReplayEnded);
	return game_.LastUpdateResult();
}

std::uint32_t NetplayBattle::LocalPrompt() {
	if (!std::holds_alternative<netplay::FighterSeat>(session_.SessionSeat())) return 0;
	// Consume even during play: a mid-round press cannot skip a later demo.
	const auto current = game_.SkippableScene();
	if (current != sceneRequest_.Current()) {
		const char* name = current == netplay::Scene::Intro ? "IntroDemo" : current == netplay::Scene::Floor ? "FloorChangeDemo" : "ended";
		netplay::Logf(log_, "netplay: scene %s at frame %d", name, session_.Frame());
	}
	const auto scene = sceneRequest_.Sample(current, game::TakeStartPress());
	// The rematch prompt, from the result's WIN until the battle's own Restart or until a hold let go (PromptGates::Over:
	// nothing decides any more, so the words would only make the gates wait); the frame's decision reads it in the
	// simulation (GameBattle::Advance).
	return scene | (promptSource_ && !session_.PromptOver() ? promptSource_() : 0u);
}

void NetplayBattle::AfterGgpoCalls() {
	while (const std::optional<netplay::HashedCheckpoint> taken = session_.TakeConfirmedCheckpoint()) {
		recentParts_[checkpoints_.size() % kRecentParts] = *taken;
		checkpoints_.push_back(taken->checkpoint);
		netplay::Logf(log_, "checkpoint: %d %016llx", taken->checkpoint.frame, static_cast<unsigned long long>(taken->checkpoint.hash));
	}
	if (phase_ == BattlePhase::Running || phase_ == BattlePhase::Finished) {
		while (const std::optional<GameEvent> event = game_.TakeConfirmedEvent(session_.LastConfirmedFrame())) Follow(*event);
	}
	if (phase_ == BattlePhase::Finished && (session_.Failed() || stalledAfterResult_ > kOutroStallFrames)) {
		GoAlone(std::nullopt, session_.Failed() ? "the other machine went after the result" : "the other machine stopped after the result");
	} else if (session_.Failed() && (phase_ == BattlePhase::Synchronizing || phase_ == BattlePhase::Running)) {
		endKind_ = Ending::Kind::Failed;
		const std::string why(session_.FailureReason());
		GoAlone(LeaveFor(session_.GetFailure()), why.c_str());
	}
}

const netplay::PartSums* NetplayBattle::RecentParts(int frame) const {
	for (const netplay::HashedCheckpoint& recent : recentParts_) {
		if (recent.checkpoint.frame == frame && frame >= 0) return &recent.parts;
	}
	return nullptr;
}

void NetplayBattle::Follow(const GameEvent& event) {
	events_.push_back(event);
	if (const auto* result = std::get_if<BattleResult>(&event)) {
		endKind_ = Ending::Kind::Finished;
		phase_ = BattlePhase::Finished;
		netplay::Logf(log_, "netplay: result final at frame %d (confirmed input %d): winner side %d, rounds %d-%d", result->stateFrame,
		              result->confirmedInput, result->winnerSide + 1, result->roundsWon[0], result->roundsWon[1]);
		return;
	}
	// The battle's own Restart after the result: the next game runs in place, and its result is taken as the first one's
	// was (and the after-result stall rule no longer applies).
	endKind_.reset();
	phase_ = BattlePhase::Running;
	fought_ = false; // log each game's first playable frame, not just the first one in the session
	stalledAfterResult_ = 0;
	netplay::Logf(log_, "netplay: the next game runs in place from frame %d", std::get<GameRestarted>(event).frame);
}

void NetplayBattle::GoAlone(std::optional<game::LeaveReason> leave, const char* why) {
	if (leave) CloseSession();
	else EndSession();
	if (game_.Bound()) game_.Unbind();
	pacer_.Reset();
	phase_ = BattlePhase::Alone;
	leave_ = leave;
	if (leave_) flow_.requestLeave(*leave_);
	netplay::Logf(log_, "netplay: the battle goes on without its session (%s)%s", why, leave_ ? "; it leaves" : "");
}

void NetplayBattle::BattleGone(void* system) {
	if (!system_ || system != system_) return;
	LogPacing("battle");
	const RollbackSession::Stats& stats = session_.GetStats();
	netplay::Logf(log_, "netplay: battle over: %llu frames, %llu rollbacks (deepest %d, %llu replayed), %llu held, %zu checkpoints",
	              static_cast<unsigned long long>(stats.advanced), static_cast<unsigned long long>(stats.rollbacks), stats.deepest,
	              static_cast<unsigned long long>(stats.resimulated), static_cast<unsigned long long>(stats.stalls), checkpoints_.size());
	times_.LogBattle();
	EndSession();
	if (game_.Bound()) game_.Unbind();
	End(endKind_.value_or(Ending::Kind::Left));
}

void NetplayBattle::End(Ending::Kind kind) {
	ending_ = Ending{kind, sessionStarted_};
	netplay::Logf(log_, "netplay: the match ends: %s%s", Name(kind), sessionStarted_ ? "" : " (no session)");
	pacer_.Reset();
	phase_ = BattlePhase::Idle;
	system_ = nullptr;
	leave_.reset();
	endKind_.reset();
}

void NetplayBattle::BeforeLimiter() {
	if (!session_.Live()) return;
	const auto started = std::chrono::steady_clock::now();
	session_.Poll();
	times_.Polled(MsSince(started));
	AfterGgpoCalls();
}

double NetplayBattle::LimiterPeriodMs(double periodMs, double elapsedMs) {
	if (session_.Live()) times_.FrameWorked(session_.Frame(), periodMs, elapsedMs);
	return pacer_.LimiterPeriodMs(periodMs, elapsedMs);
}

void NetplayBattle::LimiterDone(double periodMs, double frameMs) {
	pacer_.LimiterDone(periodMs, frameMs);
}

void NetplayBattle::LogPacing(const char* when) const {
	if (!sessionStarted_) return;
	// The totals are the process's (a session's start resets the debt and the average only).
	const auto& c = pacer_.Controller();
	netplay::Logf(log_, "pace: %s: rift %+.2f frames (largest %.2f); totals slowed %.1f ms, sped up %.1f ms; debt %+.2f ms", when, c.riftFramesEma,
	              c.maxAbsRiftFrames, c.msSlowedTotal, c.msSpedUpTotal, c.outstandingMs);
}

} // namespace sfxt::battle
