// RollbackSession: GGPO's callbacks and what they reach: the save pool (save,
// load, free), a rollback's replayed frames and GGPO's events. Every body runs
// inside the abort latch's scope, so a failure in it is completed only once
// the GGPO call that made the callback has returned.

#include "RollbackSession.hxx"

#include "sf4e__RollbackDiagnostics.hxx"

#include <algorithm>
#include <cassert>
#include <string>

namespace sfxt::netplay {

namespace diag = sf4e::diag;
using Scope = sf4e::gate::AbortLatch::Scope;

RollbackSession* RollbackSession::s_active = nullptr;

RollbackSession& RollbackSession::Active()
{
	// Every GGPO call the session makes publishes it first (ActiveScope).
	assert(s_active && "a GGPO callback outside the session's own calls");
	return *s_active;
}

GGPOSessionCallbacks RollbackSession::Callbacks()
{
	GGPOSessionCallbacks callbacks{};
	callbacks.begin_game = OnBeginGame;
	callbacks.save_game_state = OnSave;
	callbacks.load_game_state = OnLoad;
	callbacks.log_game_state = OnLogState;
	callbacks.free_buffer = OnFree;
	callbacks.advance_frame = OnAdvance;
	callbacks.on_event = OnEvent;
	return callbacks;
}

bool __cdecl RollbackSession::OnBeginGame(const char*)
{
	return true;
}

bool __cdecl RollbackSession::OnLogState(char*, unsigned char*, int)
{
	return true;
}

bool __cdecl RollbackSession::OnSave(unsigned char** buffer, int* len, int* checksum, int frame)
{
	*len = 1;      // GGPO asserts on a zero length and never reads the bytes
	*checksum = 0; // only the synctest backend reads it (SaveFrame sets it there)
	*buffer = Active().SaveFrame(frame, checksum);
	return true;
}

bool __cdecl RollbackSession::OnLoad(unsigned char* buffer, int)
{
	return Active().LoadFrame(buffer);
}

void __cdecl RollbackSession::OnFree(void* buffer)
{
	Active().FreeBuffer(buffer);
}

bool __cdecl RollbackSession::OnAdvance(int)
{
	Active().AdvanceFromRollback();
	return true;
}

bool __cdecl RollbackSession::OnEvent(GGPOEvent* info)
{
	if (info) Active().Event(*info);
	return true;
}

unsigned char* RollbackSession::SaveFrame(int frame, int* checksum)
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_SAVE_TOTAL);
	run_.timeline.Saved(frame);
	// A failed session's saves are the inert token: GGPO still needs a buffer
	// per frame. GGPO saves after every frame it advances, replays included,
	// so this is also where a failure the game latched while advancing ends
	// the session, before a state it can no longer restore is kept.
	if (Failed() || FailedByGame()) return pool_.Inert();
	SaveSlot* slot = pool_.Acquire(frame);
	if (!slot) {
		Fail(Failure::StateLost, "rollback buffer full: GGPO holds more saves than it can load");
		return pool_.Inert();
	}
	if (!game_.Save(slot->index, frame)) {
		pool_.Release(SavePool::BufferOf(*slot));
		if (!FailedByGame()) Fail(Failure::StateLost, "the game refused a save");
		return pool_.Inert();
	}
	if (config_.mode == Config::Mode::GgpoSyncTest) {
		*checksum = static_cast<int>(game_.HashSlot(slot->index, HashScope::Local));
	} else if (run_.checkpoints.Wants(frame)) {
		diag::ScopedTimer hashTimer(diag::OP_SEMANTIC_HASH);
		run_.checkpoints.Saved(frame, game_.HashSlot(slot->index, HashScope::Peers));
	}
	return SavePool::BufferOf(*slot);
}

bool RollbackSession::LoadFrame(const unsigned char* buffer)
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_LOAD_TOTAL);
	if (Failed()) return true; // a failed session's rollback touches nothing
	if (FailedByGame()) return false;
	const SaveSlot* slot = pool_.Held(buffer);
	if (!slot) {
		const bool freed = pool_.Classify(buffer) == SavePool::Buffer::Free;
		Fail(Failure::StateLost, freed ? "GGPO loaded a save it had freed" : "GGPO loaded a save that is not the session's");
		return false;
	}
	const int from = Frame();
	if (!run_.timeline.Load(slot->frame, [&] { return game_.Load(slot->index); })) {
		// The game may hold a half-restored state: playing on would desync.
		if (!FailedByGame()) Fail(Failure::StateLost, "the game could not restore a save");
		return false;
	}
	const int depth = from - slot->frame;
	++run_.stats.rollbacks;
	run_.stats.deepest = (std::max)(run_.stats.deepest, depth);
	run_.window.deepest = (std::max)(run_.window.deepest, depth);
	run_.hud.Begin(NowMs());
	return true;
}

void RollbackSession::FreeBuffer(const void* buffer)
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_FREE_TOTAL);
	switch (pool_.Release(buffer)) {
	case SavePool::Buffer::Held:
	case SavePool::Buffer::Inert:
		break;
	case SavePool::Buffer::Free:
		Logf(config_.log, "session: GGPO freed a save twice; ignored");
		break;
	case SavePool::Buffer::Foreign:
		Logf(config_.log, "session: GGPO freed a buffer that is not the session's; ignored");
		break;
	}
}

void RollbackSession::AdvanceFromRollback()
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_ROLLBACK_CALLBACK);
	if (diag::Enabled()) diag::G().OnRollbackCallback(diag::NowMs());
	if (!Failed()) {
		FrameInputs synced;
		const GGPOErrorCode result = Synchronize(synced);
		if (GGPO_SUCCEEDED(result)) {
			PlayFrame(synced, FramePass::Resim);
			++run_.stats.resimulated;
			run_.hud.Replayed(NowMs());
		} else {
			Fail(Failure::GgpoRefused, "synchronize_input failed in a rollback");
		}
	}
	// Failed or not, GGPO counts the replayed frames back to where the rollback
	// started and ends the process if they fall short.
	ggpo_advance_frame(session_);
}

void RollbackSession::Event(const GGPOEvent& info)
{
	Scope scope(run_.latch);
	switch (info.code) {
	case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER:
		Logf(config_.log, "session: synchronized with player handle %d", info.u.synchronized.player);
		break;
	case GGPO_EVENTCODE_RUNNING:
		run_.gate.OnRunning();
		Logf(config_.log, "session: running");
		break;
	case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER: {
		run_.disconnectTimeoutMs = 0;
		// GGPO's send-errors patch: a send that failed for good disconnects the
		// endpoint that sent, so the other machine may never have left.
		// Any machine dropped ends the session (a 2v2 plays on for nobody: EMBER_2V2.md section 2.4).
		const std::string who = "player handle " + std::to_string(info.u.disconnected.player);
		int sendError = 0;
		if (ggpo_get_send_error(session_, info.u.disconnected.player, &sendError) == GGPO_OK && sendError) {
			Fail(Failure::CannotSend, "this machine could not send to " + who + " (Winsock error " + std::to_string(sendError) + ")");
		} else {
			Fail(Failure::PeerLeft, "the other machine (" + who + ") stopped answering");
		}
		break;
	}
	// With more than one other machine the link is interrupted while any of them is: the gate hears the first
	// interruption and the last resumption.
	case GGPO_EVENTCODE_CONNECTION_INTERRUPTED: {
		const bool first = run_.interrupted.none();
		if (const int p = PlayerOf(info.u.connection_interrupted.player); p >= 0) run_.interrupted.set(static_cast<std::size_t>(p));
		if (first && run_.gate.OnConnectionInterrupted(static_cast<std::uint32_t>(NowMs()))) {
			run_.disconnectTimeoutMs = info.u.connection_interrupted.disconnect_timeout;
			Logf(config_.log, "session: connection interrupted with player handle %d (dropped in %d ms without a reply)",
				info.u.connection_interrupted.player, run_.disconnectTimeoutMs);
		}
		break;
	}
	case GGPO_EVENTCODE_CONNECTION_RESUMED:
		if (const int p = PlayerOf(info.u.connection_resumed.player); p >= 0) run_.interrupted.reset(static_cast<std::size_t>(p));
		if (run_.interrupted.none() && run_.gate.OnConnectionResumed()) {
			run_.disconnectTimeoutMs = 0;
			Logf(config_.log, "session: connection resumed");
		}
		break;
	case GGPO_EVENTCODE_TIMESYNC:
		// A fresh estimate, not a delta; FramePacer paces from the rift instead.
		++run_.stats.timesyncEvents;
		run_.stats.timesyncFramesAhead = info.u.timesync.frames_ahead;
		Logf(config_.log, "session: GGPO timesync: %d frame(s) ahead", run_.stats.timesyncFramesAhead);
		break;
	default:
		break;
	}
}

} // namespace sfxt::netplay
