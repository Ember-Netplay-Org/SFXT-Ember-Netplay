// RollbackSession: the session's life (Start, Close, a failure) and the outer
// frame (Step, Poll), with the link's readings. GGPO's callbacks live in
// RollbackSessionCallbacks.cxx.

#include "RollbackSession.hxx"

#include "GgpoDisconnectTolerance.hxx"
#include "InputDelay.hxx"
#include "sf4e__RollbackDiagnostics.hxx"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

namespace sfxt::netplay {

namespace diag = sf4e::diag;

namespace {

constexpr std::uint64_t kWindowMs = 15000;
constexpr char kGameName[] = "sfxt-ember";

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

bool RollbackSession::Start(const Config& config, std::string* error)
{
	const auto refuse = [&](std::string why) {
		if (error) *error = std::move(why);
		return false;
	};
	if (session_) return refuse("a session is already running");
	if (config.players != kMaxMachines) return refuse("this slice plays exactly two machines");
	if (config.localPlayer < 0 || config.localPlayer >= config.players) return refuse("local player out of range");
	const bool peer = config.mode == Config::Mode::Peer;
	const bool watch = config.mode == Config::Mode::Watch;
	if (peer && (config.inputDelay < 0 || config.inputDelay > sf4e::InputDelayWireCeiling)) {
		return refuse("input delay out of range");
	}
	if (config.mode == Config::Mode::GgpoSyncTest && config.syncTestDistance < 1) {
		return refuse("a synctest needs a distance of at least one frame");
	}
	const auto usable = [](const std::string& host, std::uint16_t port) {
		return port != 0 && !host.empty() && host.size() < sizeof(GGPOPlayer{}.u.remote.ip_address);
	};
	for (int p = 0; peer && p < config.players; ++p) {
		const Endpoint& remote = config.remotes[p];
		if (p != config.localPlayer && !usable(remote.host, remote.port)) return refuse("player " + std::to_string(p + 1) + " has no usable address");
	}
	if (watch && !usable(config.remotes[0].host, config.remotes[0].port)) return refuse("P1's stream has no usable address");
	for (const WatcherStreams::Watcher& watcher : config.watchers) {
		if (!usable(watcher.host, watcher.port)) return refuse("the watcher in slot " + std::to_string(watcher.slot) + " has no usable address");
	}
	std::string why;
	if (!game_.PrepareSlots(SavePool::kSlots, &why)) return refuse("the game cannot keep saves: " + why);

	config_ = config;
	run_ = Run{};
	run_.window.startMs = NowMs();
	pool_.ReleaseAll();
	diag::InitFromEnvironment();
	if (diag::Enabled()) diag::G().ResetForMatch(diag::NowMs());

	GGPOSessionCallbacks callbacks = Callbacks();
	ActiveScope active(this);
	const char* refused = peer ? StartPeer(callbacks) : watch ? StartWatch(callbacks) : StartSyncTest(callbacks);
	if (refused) {
		CloseNow();
		return refuse(refused);
	}
	run_.gate.OnSessionStarted();
	if (peer) {
		const int remote = 1 - config.localPlayer;
		Logf(config_.log, "session: started as P%d, port %u -> %s:%u, delay %d (%s), tolerance %d/%d ms, %zu watcher(s)",
			config.localPlayer + 1, config.localPort, config.remotes[remote].host.c_str(), config.remotes[remote].port,
			config.inputDelay, run_.appliedDelay < 0 ? "refused" : "taken", sf4e::GgpoDisconnectTolerance::TimeoutMs,
			sf4e::GgpoDisconnectTolerance::NotifyMs, run_.watchers.Count());
	} else if (watch) {
		Logf(config_.log, "session: watching, port %u <- P1 at %s:%u", config.localPort, config.remotes[0].host.c_str(),
			config.remotes[0].port);
	} else {
		Logf(config_.log, "session: GGPO synctest, %d frame(s) back", config.syncTestDistance);
	}
	return true;
}

const char* RollbackSession::StartPeer(GGPOSessionCallbacks& callbacks)
{
	if (ggpo_start_session(&session_, &callbacks, kGameName, config_.players, sizeof(SfxtInput), config_.localPort) !=
			GGPO_OK ||
		!session_) {
		session_ = nullptr;
		return "ggpo_start_session failed (is the local port free?)";
	}
	// Before the players: GGPO gives each link the settings current when it is added.
	sf4e::GgpoDisconnectTolerance::Apply(session_);
	for (int p = 0; p < config_.players; ++p) {
		GGPOPlayer player{};
		player.size = sizeof(player);
		player.player_num = p + 1;
		player.type = p == config_.localPlayer ? GGPO_PLAYERTYPE_LOCAL : GGPO_PLAYERTYPE_REMOTE;
		if (player.type == GGPO_PLAYERTYPE_REMOTE) {
			std::snprintf(player.u.remote.ip_address, sizeof(player.u.remote.ip_address), "%s", config_.remotes[p].host.c_str());
			player.u.remote.port = config_.remotes[p].port;
		}
		if (ggpo_add_player(session_, &player, &run_.handles[p]) != GGPO_OK) return "ggpo_add_player failed";
	}
	// Only P1 streams to the watchers, after both fighters.
	if (config_.localPlayer == 0) run_.watchers.Add(session_, config_.watchers, config_.watcherSyncDeadlineMs, NowMs(), config_.log);
	const GGPOErrorCode delayed = ggpo_set_frame_delay(session_, run_.handles[config_.localPlayer], config_.inputDelay);
	run_.appliedDelay = GGPO_SUCCEEDED(delayed) ? config_.inputDelay : -1;
	return nullptr;
}

const char* RollbackSession::StartSyncTest(GGPOSessionCallbacks& callbacks)
{
	char name[sizeof(kGameName)];
	std::snprintf(name, sizeof(name), "%s", kGameName); // the synctest's API takes a mutable name
	if (ggpo_start_synctest(&session_, &callbacks, name, config_.players, sizeof(SfxtInput), config_.syncTestDistance) !=
			GGPO_OK ||
		!session_) {
		session_ = nullptr;
		return "ggpo_start_synctest failed";
	}
	for (int p = 0; p < config_.players; ++p) {
		GGPOPlayer player{};
		player.size = sizeof(player);
		player.player_num = p + 1;
		player.type = GGPO_PLAYERTYPE_LOCAL;
		if (ggpo_add_player(session_, &player, &run_.handles[p]) != GGPO_OK) return "ggpo_add_player failed";
	}
	run_.appliedDelay = 0;
	return nullptr;
}

RollbackSession::StepResult RollbackSession::Step(const SfxtInput& local)
{
	if (!session_) return Failed() ? StepResult::Failed : StepResult::NoSession;
	const double started = SteadyMs();
	StepResult result;
	{
		ActiveScope active(this);
		diag::ScopedTimer timer(diag::OP_DETOURED_BATTLE_UPDATE);
		result = Source().Step(*this, local);
	}
	if (result == StepResult::Advanced) game_.AfterFrame();
	AfterGgpoCalls(SteadyMs() - started);
	return result;
}

// The fight's frames: GGPO's peer backend (and its synctest) takes this machine's input and answers with both
// fighters' inputs, predicting the other's; its advance saves the frame and may roll back.
class RollbackSession::PeerFrames final : public RollbackSession::FrameSource {
public:
	StepResult Step(RollbackSession& s, const SfxtInput& local) const override
	{
		// Inputs that arrived since the frame end's poll are used on this frame,
		// not the next (SF4 v0.8.7).
		if (!s.Idle(diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		s.run_.watchers.Poll(s.session_, NowMs(), s.config_.log);
		if (!s.run_.gate.CanAdvanceDeterministicFrame()) return StepResult::Waiting;
		if (const std::optional<StepResult> stopped = s.AdvanceLive(*this, local)) return *stopped;
		return StepResult::Advanced;
	}
	std::optional<StepResult> Begin(RollbackSession& s, const SfxtInput& local) const override
	{
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_ADD_LOCAL_INPUT);
			SfxtInput input = local; // GGPO's API takes a mutable pointer
			result = ggpo_add_local_input(s.session_, s.run_.handles[s.config_.localPlayer], &input, static_cast<int>(sizeof(input)));
		}
		if (const std::optional<StepResult> refused = s.Refusal(result, "add_local_input", diag::CALL_ADD_LOCAL_INPUT)) return refused;
		s.run_.gate.OnFrameAccepted();
		return std::nullopt;
	}
	std::optional<StepResult> Inputs(RollbackSession& s, FrameInputs& synced) const override
	{
		int disconnectFlags = 0;
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_SYNC_INPUT);
			result = ggpo_synchronize_input(s.session_, synced.machine.data(), static_cast<int>(sizeof(synced.machine)), &disconnectFlags);
		}
		return s.Refusal(result, "synchronize_input", diag::CALL_SYNC_INPUT);
	}
	void TellInputsIgnored(RollbackSession& s, bool ignored) const override
	{
		// GGPO's synctest backend has no ignored inputs: its answer is not an error
		// worth a word, and GameInputs keeps the frame alike either way.
		ggpo_set_inputs_ignored(s.session_, ignored);
	}
	std::optional<StepResult> End(RollbackSession& s, int) const override
	{
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_ADVANCE_FRAME_API);
			result = ggpo_advance_frame(s.session_); // saves the frame, and may roll back
		}
		if (const std::optional<StepResult> refused = s.Refusal(result, "advance_frame", diag::CALL_ADVANCE_FRAME)) return refused;
		if (diag::Enabled()) diag::G().OnFrameAdvanced(diag::NowMs());
		return std::nullopt;
	}
};

const RollbackSession::FrameSource& RollbackSession::PeerSource()
{
	static const PeerFrames source;
	return source;
}

std::optional<RollbackSession::StepResult> RollbackSession::AdvanceLive(const FrameSource& source, const SfxtInput& local)
{
	if (const std::optional<StepResult> stopped = source.Begin(*this, local)) return stopped;
	FrameInputs synced;
	if (const std::optional<StepResult> stopped = source.Inputs(*this, synced)) return stopped;
	const int frame = Frame();
	PlayFrame(synced, FramePass::Live);
	if (const std::optional<StepResult> stopped = source.End(*this, frame)) return stopped;
	++run_.stats.advanced;
	return std::nullopt;
}

void RollbackSession::PlayFrame(const FrameInputs& synced, FramePass pass)
{
	const bool ignored = game_.InputsIgnored();
	Source().TellInputsIgnored(*this, ignored);
	run_.lastInputs = synced;
	const FrameInputs played = GameInputs(synced, ignored);
	run_.inputs.Played(Frame(), played);
	diag::ScopedTimer timer(diag::OP_ENGINE_BATTLE_UPDATE);
	game_.Advance(played, pass);
}

void RollbackSession::Poll()
{
	if (!session_) return;
	{
		ActiveScope active(this);
		if (Idle(diag::OP_GGPO_IDLE)) run_.watchers.Poll(session_, NowMs(), config_.log);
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
	if (session_ && config_.mode != Config::Mode::GgpoSyncTest) {
		const int confirmed = LastConfirmedFrame();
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
		static_cast<unsigned long long>((nowMs - run_.window.startMs) / 1000), rift ? rift->pingMs : -1, run_.appliedDelay,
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
	if (!session_) run_ = Run{};
}

void RollbackSession::Fail(Failure kind, std::string_view reason)
{
	if (run_.failure == Failure::None) {
		run_.failure = kind;
		run_.failureReason = reason;
		Logf(config_.log, "session: failed at frame %d: %s", Frame(), run_.failureReason.c_str());
	}
	run_.gate.OnFatal();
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
	if (!session_) return;
	{
		ActiveScope active(this);
		ggpo_close_session(session_); // hands back its saves through OnFree
	}
	session_ = nullptr;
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
	if (Watching()) {
		Logf(config_.log, "session: watched %llu frames, %llu played catching up, largest backlog %d", static_cast<unsigned long long>(s.advanced),
			static_cast<unsigned long long>(s.caughtUp), s.largestBacklog);
	}
}

int RollbackSession::LastConfirmedFrame() const
{
	if (!session_) return -1;
	if (Watching()) return (std::max)(run_.timeline.Held() - 1, -1);
	int frame = -1;
	return ggpo_get_last_confirmed_frame(session_, &frame) == GGPO_OK ? frame : -1;
}

void RollbackSession::KeepForWatchers()
{
	if (!session_ || run_.keptForWatchers) return;
	run_.keptForWatchers = true;
	Logf(config_.log, "session: kept for %zu watcher stream(s) after the fight", run_.watchers.Count());
}

int RollbackSession::RemoteHandle() const
{
	return config_.mode == Config::Mode::Peer ? run_.handles[1 - config_.localPlayer] : GGPO_INVALID_HANDLE;
}

std::optional<RollbackSession::Rift> RollbackSession::ReadRift() const
{
	if (!session_ || RemoteHandle() == GGPO_INVALID_HANDLE) return std::nullopt;
	GGPONetworkStats stats{};
	if (ggpo_get_network_stats(session_, RemoteHandle(), &stats) != GGPO_OK) return std::nullopt;
	return Rift{static_cast<double>(stats.timesync.local_frames_behind),
		static_cast<double>(stats.timesync.remote_frames_behind), stats.network.ping};
}

RollbackSession::Link RollbackSession::LinkState() const
{
	Link link;
	if (!session_) return link;
	link.warning = run_.gate.connectionWarningActive;
	link.stalled = run_.gate.predictionStalled;
	link.disconnectCountdownMs = DisconnectCountdown(link.warning, run_.gate.connectionWarningStartedAtMs,
		run_.disconnectTimeoutMs, static_cast<std::uint32_t>(NowMs()));
	link.appliedDelay = run_.appliedDelay;
	if (const std::optional<Rift> rift = ReadRift()) link.pingMs = rift->pingMs;
	return link;
}

unsigned RollbackSession::RecentRollbackFrames() const
{
	return session_ ? run_.hud.Recent(NowMs()) : 0;
}

} // namespace sfxt::netplay
