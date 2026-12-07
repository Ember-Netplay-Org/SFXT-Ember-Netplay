// RollbackSession: the session's life (Start, Close, a failure), the outer
// frame (Step, Poll) and the frame machinery the roles share, with the link's
// readings. GGPO's callbacks live in RollbackSessionCallbacks.cxx; the roles in
// RollbackSessionFight.cxx, RollbackSessionWatch.cxx and RollbackSessionReplay.cxx.

#include "RollbackSession.hxx"

#include "ConfirmedPrompts.hxx"
#include "sf4e__RollbackDiagnostics.hxx"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

namespace sfxt::netplay {

namespace diag = sf4e::diag;

namespace {

constexpr std::uint64_t kWindowMs = 15000;

double SteadyMs()
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The countdown as SF4 Ember's HUD shows it: from the interruption's first
// report, on a 32-bit millisecond clock whose wrap between the readings counts.
int DisconnectCountdown(bool warned, std::uint32_t warnedAtMs, int timeoutMs, std::uint32_t nowMs)
{
	if (!warned || timeoutMs <= 0) return -1;
	const std::uint32_t elapsed = nowMs - warnedAtMs;
	return elapsed >= static_cast<std::uint32_t>(timeoutMs) ? 0 : static_cast<int>(static_cast<std::uint32_t>(timeoutMs) - elapsed);
}

} // namespace

// Publishes the session making a GGPO call to the static callbacks.
class RollbackSession::ActiveScope {
public:
	explicit ActiveScope(RollbackSession* session) : previous_(s_active) { s_active = session; }
	~ActiveScope() { s_active = previous_; }
	ActiveScope(const ActiveScope&) = delete;
	ActiveScope& operator=(const ActiveScope&) = delete;

private:
	RollbackSession* previous_;
};

std::uint64_t RollbackSession::NowMs()
{
	return static_cast<std::uint64_t>(SteadyMs());
}

RollbackSession::RollbackSession(BattleGame& game) : game_(game) {}

RollbackSession::~RollbackSession()
{
	Close();
}

std::unique_ptr<RollbackSession::Role> RollbackSession::RoleFor(const Seat& seat)
{
	if (const auto* fighter = std::get_if<FighterSeat>(&seat)) return FighterFor(*this, *fighter);
	if (const auto* watcher = std::get_if<WatcherSeat>(&seat)) return WatcherFor(*this, *watcher);
	if (const auto* replay = std::get_if<ReplaySeat>(&seat)) return ReplayFor(*this, *replay);
	return SyncTestFor(*this, std::get<SyncTestSeat>(seat));
}

bool RollbackSession::Start(const Config& config, std::string* error)
{
	const auto refuse = [&](std::string why) {
		if (error) *error = std::move(why);
		return false;
	};
	if (Live()) return refuse("a session is already running");
	if (std::optional<std::string> refused = netplay::Refusal(config.seat)) return refuse(std::move(*refused));
	std::string why;
	if (!game_.PrepareSlots(SavePool::kSlots, &why)) return refuse("the game cannot keep saves: " + why);

	config_ = config;
	run_ = Run{};
	run_.window.startMs = NowMs();
	role_ = RoleFor(config_.seat);
	pool_.ReleaseAll();
	diag::InitFromEnvironment();
	if (diag::Enabled()) diag::G().ResetForMatch(diag::NowMs());

	GGPOSessionCallbacks callbacks = Callbacks();
	ActiveScope active(this);
	if (const char* refused = role_->Open(callbacks)) {
		CloseNow();
		return refuse(refused);
	}
	life_ = Life::Live;
	run_.gate.OnSessionStarted();
	role_->Started();
	return true;
}

RollbackSession::StepResult RollbackSession::Step(const SfxtInput& local)
{
	if (!Live()) return Failed() ? StepResult::Failed : StepResult::NoSession;
	const double started = SteadyMs();
	StepResult result;
	SfxtInput input = local;
	// The intro's request goes out beside this machine's pads, from the pad update that saw Start until the fight.
	if (run_.introSkipAsked) input.prompt |= kPromptSkipIntro;
	{
		ActiveScope active(this);
		diag::ScopedTimer timer(diag::OP_DETOURED_BATTLE_UPDATE);
		result = role_->Step(input);
	}
	if (result == StepResult::Advanced) game_.AfterFrame();
	AfterGgpoCalls(SteadyMs() - started);
	return result;
}

std::optional<RollbackSession::StepResult> RollbackSession::AdvanceLive(const SfxtInput& local)
{
	const int frame = Frame();
	// A frame held for its inputs below already sent this machine's: GGPO takes one input per frame.
	if (run_.heldFrame != frame) {
		if (const std::optional<StepResult> stopped = role_->Begin(local)) return stopped;
		run_.sent.Sent(frame + (std::max)(role_->AppliedDelay(), 0), local.prompt);
	}
	// A frame this machine's prompt is up on plays on real words only (ConfirmedPrompts.hxx).
	if (run_.sent.Deciding(frame) && !role_->InputsIn(frame)) {
		run_.heldFrame = frame;
		++run_.stats.stalls;
		return StepResult::PredictionStall;
	}
	run_.heldFrame = -1;
	FrameSource source;
	if (const std::optional<StepResult> stopped = role_->Inputs(source)) return stopped;
	if (source.record) PlayRecorded(*source.record, FramePass::Live);
	else PlayFrame(source.synced, FramePass::Live);
	if (const std::optional<StepResult> stopped = role_->End(frame)) return stopped;
	++run_.stats.advanced;
	return std::nullopt;
}

void RollbackSession::PlayFrame(const FrameInputs& synced, FramePass pass)
{
	const bool ignored = game_.InputsIgnored();
	role_->TellInputsIgnored(ignored);
	run_.lastInputs = synced;
	// What the frame gives the game: the pads (zeros on an ignored frame) and the frame's decisions, a pure function of
	// its synced prompts (ConfirmedPrompts.hxx), so a replay or a watcher that holds the frame's record plays it alike.
	const BattleFrame played = BattleInputs(synced, ignored, DecidedBy(synced));
	PlayResolved(played, pass);
}

void RollbackSession::PlayRecorded(const FrameRecord& record, FramePass pass)
{
	run_.lastInputs = record.inputs;
	PlayResolved(ReplayFrame(record), pass);
}

void RollbackSession::PlayResolved(const BattleFrame& played, FramePass pass)
{
	// The frame as it was played, final when every machine's input for it is in (InputHistory).
	run_.inputs.Played(Frame(), RecordOf(played));
	diag::ScopedTimer timer(diag::OP_ENGINE_BATTLE_UPDATE);
	game_.Advance(played, pass);
}

void RollbackSession::Poll()
{
	if (!Live()) return;
	{
		ActiveScope active(this);
		role_->Poll();
	}
	AfterGgpoCalls(0.0);
}

bool RollbackSession::Idle(int diagOp)
{
	{
		diag::ScopedTimer timer(diagOp);
		ggpo_idle(session_, 0);
	}
	return !DrainPendingAbort();
}

std::optional<RollbackSession::StepResult> RollbackSession::Refusal(GGPOErrorCode result, const char* call, int diagCallSite)
{
	if (diag::Enabled()) diag::G().RecordGgpoResult(diagCallSite, static_cast<int>(result));
	if (DrainPendingAbort()) return StepResult::Failed;
	switch (sf4e::gate::ClassifyGgpoResult(result)) {
	case sf4e::gate::POLICY_CONTINUE:
		return std::nullopt;
	case sf4e::gate::POLICY_STALL_PREDICTION:
		run_.gate.OnPredictionThreshold();
		++run_.stats.stalls;
		if (diag::Enabled()) diag::G().RecordSkip(diag::SKIP_PREDICTION_THRESHOLD, diag::NowMs());
		return StepResult::PredictionStall;
	case sf4e::gate::POLICY_SKIP_NOT_SYNCED:
		return StepResult::Waiting;
	case sf4e::gate::POLICY_SKIP_OTHER:
		Logf(config_.log, "session: %s returned %d; frame skipped", call, static_cast<int>(result));
		return StepResult::Skipped;
	default: {
		char why[96];
		std::snprintf(why, sizeof(why), "%s returned %d", call, static_cast<int>(result));
		Fail(Failure::GgpoRefused, why);
		return StepResult::Failed;
	}
	}
}

void RollbackSession::AfterGgpoCalls(double stepMs)
{
	if (Live()) {
		const int confirmed = role_->LastConfirmed();
		run_.checkpoints.Confirm(confirmed);
		run_.inputs.Confirm(confirmed + 1);
		run_.stats.checkpoints = run_.checkpoints.Published();
	}
	run_.window.slowestStepMs = (std::max)(run_.window.slowestStepMs, stepMs);
	if (diag::Enabled()) diag::G().OnOuterFrame(diag::NowMs());
	const std::uint64_t now = NowMs();
	if (now - run_.window.startMs >= kWindowMs) LogWindow(now);
}

void RollbackSession::LogWindow(std::uint64_t nowMs)
{
	const Stats& s = run_.stats;
	const Stats& a = run_.window.atStart;
	const std::optional<Rift> rift = ReadRift();
	Logf(config_.log,
		"net: %llu s: ping %d ms, delay %d, %llu frames, %llu rollbacks (deepest %d, %llu replayed), %llu held, "
		"slowest step %.1f ms, rift %.2f frames",
		static_cast<unsigned long long>((nowMs - run_.window.startMs) / 1000), rift ? rift->pingMs : -1, role_->AppliedDelay(),
		static_cast<unsigned long long>(s.advanced - a.advanced), static_cast<unsigned long long>(s.rollbacks - a.rollbacks),
		run_.window.deepest, static_cast<unsigned long long>(s.resimulated - a.resimulated),
		static_cast<unsigned long long>(s.stalls - a.stalls), run_.window.slowestStepMs,
		rift ? (rift->remoteFramesBehind - rift->localFramesBehind) / 2.0 : 0.0);
	run_.window = {nowMs, run_.stats, 0, 0.0};
}

void RollbackSession::Abort(std::string_view reason)
{
	Fail(Failure::Aborted, reason);
}

void RollbackSession::Close()
{
	if (run_.latch.InCallback()) {
		Fail(Failure::Aborted, "closed from inside a GGPO callback");
		return;
	}
	CloseNow();
}

void RollbackSession::Forget()
{
	if (Live()) return;
	run_ = Run{};
	role_.reset();
}

void RollbackSession::Fail(Failure kind, std::string_view reason)
{
	if (run_.failure == Failure::None) {
		run_.failure = kind;
		run_.failureReason = reason;
		Logf(config_.log, "session: failed at frame %d: %s", Frame(), run_.failureReason.c_str());
	}
	run_.gate.OnFatal();
	if (life_ != Life::Closed) life_ = Life::Failing;
	if (run_.latch.Request(run_.failureReason.c_str())) return; // DrainPendingAbort completes it
	CloseNow();
}

bool RollbackSession::FailedByGame()
{
	const char* why = game_.StateFailure();
	if (!why) return false;
	Fail(Failure::StateLost, why);
	return true;
}

bool RollbackSession::DrainPendingAbort()
{
	char reason[256];
	if (!run_.latch.Take(reason, sizeof(reason))) return false;
	CloseNow();
	return true;
}

void RollbackSession::CloseNow()
{
	if (life_ == Life::Closed && !session_) return; // a backend that refused to open closes nothing more
	if (session_) {
		ActiveScope active(this);
		ggpo_close_session(session_); // hands back its saves through OnFree
		session_ = nullptr;
	}
	life_ = Life::Closed;
	pool_.ReleaseAll();
	run_.gate.OnSessionClosed();
	if (diag::Enabled()) diag::G().OnSessionEnded(diag::NowMs());
	const Stats& s = run_.stats;
	Logf(config_.log,
		"session: closed at frame %d: %llu frames played, %llu rollbacks (deepest %d, %llu replayed), %llu held, "
		"%llu checkpoints (%llu dropped)%s%s",
		Frame(), static_cast<unsigned long long>(s.advanced), static_cast<unsigned long long>(s.rollbacks), s.deepest,
		static_cast<unsigned long long>(s.resimulated), static_cast<unsigned long long>(s.stalls),
		static_cast<unsigned long long>(s.checkpoints), static_cast<unsigned long long>(run_.checkpoints.Dropped()),
		Failed() ? "; failed: " : "", run_.failureReason.c_str());
	role_->Closed();
}

int RollbackSession::LastConfirmedFrame() const
{
	return Live() ? role_->LastConfirmed() : -1;
}

bool RollbackSession::DrainWatchers()
{
	if (life_ != Life::Live || !role_->ServedWatchers()) return false;
	life_ = Life::Draining;
	Logf(config_.log, "session: kept for %zu watcher stream(s) after the fight", role_->ServedWatchers());
	return true;
}

int RollbackSession::WatchedBacklog() const
{
	return Live() ? role_->Backlog() : -1;
}

std::optional<RollbackSession::CatchUp> RollbackSession::WatcherCatchUp() const
{
	return role_ ? role_->Catching() : std::nullopt;
}

std::size_t RollbackSession::ServedWatchers() const
{
	return Live() ? role_->ServedWatchers() : 0;
}

std::vector<std::size_t> RollbackSession::TakeDroppedWatchers()
{
	return role_ ? role_->TakeDroppedWatchers() : std::vector<std::size_t>{};
}

std::optional<RollbackSession::Rift> RollbackSession::ReadRift() const
{
	return Live() ? role_->ReadRift() : std::nullopt;
}

RollbackSession::Link RollbackSession::LinkState() const
{
	Link link;
	if (!Live()) return link;
	link.warning = run_.gate.connectionWarningActive;
	link.stalled = run_.gate.predictionStalled;
	link.disconnectCountdownMs = DisconnectCountdown(link.warning, run_.gate.connectionWarningStartedAtMs,
		run_.disconnectTimeoutMs, static_cast<std::uint32_t>(NowMs()));
	link.appliedDelay = role_->AppliedDelay();
	if (const std::optional<Rift> rift = ReadRift()) link.pingMs = rift->pingMs;
	return link;
}

unsigned RollbackSession::RecentRollbackFrames() const
{
	return Live() ? run_.hud.Recent(NowMs()) : 0;
}

} // namespace sfxt::netplay
