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
	// the session, before a state it can no longer restore is kept. A session
	// draining for P1's watchers has no battle to save.
	if (Inert() || FailedByGame()) return pool_.Inert();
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
	role_->Saved(slot->index, frame, checksum);
	return SavePool::BufferOf(*slot);
}

void RollbackSession::Role::Saved(int slot, int frame, int*)
{
	if (!s_.run_.checkpoints.Wants(frame)) return;
	diag::ScopedTimer hashTimer(diag::OP_SEMANTIC_HASH);
	s_.run_.checkpoints.Saved(frame, s_.game_.HashCheckpoint(slot));
}

bool RollbackSession::SaveForward(int frame)
{
	run_.timeline.Saved(frame);
	const int slot = frame % SavePool::kSlots;
	if (!game_.Save(slot, frame)) {
		if (!FailedByGame()) Fail(Failure::StateLost, "the game refused a save");
		return false;
	}
	if (run_.checkpoints.Wants(frame)) run_.checkpoints.Saved(frame, game_.HashCheckpoint(slot));
	return true;
}

bool RollbackSession::LoadForward(int frame)
{
	return LoadSaved(frame, frame % SavePool::kSlots);
}

bool RollbackSession::LoadSaved(int frame, int slot)
{
	const int from = Frame();
	if (!run_.timeline.Load(frame, [&] { return game_.Load(slot); })) {
		// The game may hold a half-restored state: playing on would desync.
		if (!FailedByGame()) Fail(Failure::StateLost, "the game could not restore a save");
		return false;
	}
	NoteLoad(from - frame);
	return true;
}

void RollbackSession::NoteLoad(int depth)
{
	++run_.stats.rollbacks;
	run_.stats.deepest = (std::max)(run_.stats.deepest, depth);
	run_.window.deepest = (std::max)(run_.window.deepest, depth);
	run_.hud.Begin(NowMs());
}

void RollbackSession::Resimulated()
{
	++run_.stats.resimulated;
	run_.hud.Replayed(NowMs());
}

bool RollbackSession::LoadFrame(const unsigned char* buffer)
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_LOAD_TOTAL);
	if (Inert()) return true; // a failing or draining session's rollback touches nothing
	if (FailedByGame()) return false;
	if (const char* refused = role_->RefusesLoad()) {
		Fail(Failure::GgpoRefused, refused);
		return false;
	}
	const SaveSlot* slot = pool_.Held(buffer);
	if (!slot) {
		const bool freed = pool_.Classify(buffer) == SavePool::Buffer::Free;
		Fail(Failure::StateLost, freed ? "GGPO loaded a save it had freed" : "GGPO loaded a save that is not the session's");
		return false;
	}
	return LoadSaved(slot->frame, slot->index);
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

GGPOErrorCode RollbackSession::Synchronize(FrameInputs& synced)
{
	synced = FrameInputs{};
	synced.machines = MachinesOf(config_.seat);
	int disconnectFlags = 0; // a dropped machine ends the session (the role's Disconnected), so its erased input is never played on
	return ggpo_synchronize_input(session_, synced.machine.data(), synced.machines * static_cast<int>(sizeof(SfxtInput)), &disconnectFlags);
}

void RollbackSession::AdvanceFromRollback()
{
	Scope scope(run_.latch);
	diag::ScopedTimer timer(diag::OP_ROLLBACK_CALLBACK);
	if (diag::Enabled()) diag::G().OnRollbackCallback(diag::NowMs());
	if (!Inert()) {
		FrameInputs synced;
		const GGPOErrorCode result = Synchronize(synced);
		if (GGPO_SUCCEEDED(result)) {
			PlayFrame(synced, FramePass::Resim);
			Resimulated();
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
	if (role_->TakeEvent(info)) return;
	switch (info.code) {
	case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER:
		Logf(config_.log, "session: synchronized with player handle %d", info.u.synchronized.player);
		break;
	case GGPO_EVENTCODE_RUNNING:
		run_.gate.OnRunning();
		Logf(config_.log, "session: running");
		break;
	case GGPO_EVENTCODE_CONNECTION_INTERRUPTED:
		if (run_.gate.OnConnectionInterrupted(static_cast<std::uint32_t>(NowMs()))) {
			run_.disconnectTimeoutMs = info.u.connection_interrupted.disconnect_timeout;
			Logf(config_.log, "session: connection interrupted (dropped in %d ms without a reply)", run_.disconnectTimeoutMs);
		}
		break;
	case GGPO_EVENTCODE_CONNECTION_RESUMED:
		if (run_.gate.OnConnectionResumed()) {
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
	default: // the other machine gone is the role's to judge (TakeEvent)
		break;
	}
}

} // namespace sfxt::netplay
