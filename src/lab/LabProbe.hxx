#pragma once

// lab/LabProbe: the lab's view of every save and load the synctest makes (docs/design/EMBER_ROLLBACK_CORE.md sections
// 2.2 "X1 in the first in-game synctest", 4.10 and 7). It is the BattleGame the SyncTester drives: each call goes to
// GameBattle unchanged, and the probe measures around the two it watches:
//   - the whole save and the whole load, timed (LabClock), beside GameBattle's per-step times;
//   - with X1 on, the frame key's lines (the state-graft engineer's list): per save `x1: save F key {lo,hi} vfx N
//     stamped-after K` (K: live Vfx objects with a spawn id above hi), per load `x1: restore F killed K kept M dangling D`
//     (D: live Vfx objects with a spawn id above the restored key's hi, which must stay 0), from game::CountVfx, and
//     after a save that follows an update, a line when a container's slots go out of balance or come back
//     (game::AccountStack), and each hashed std::vector triple of the saved entries that is not one (VectorAudit);
//   - after every load, the orphan audit (game::AuditEvaOwners: every live Eva effect has exactly one owner): an `eva:`
//     line for each of the first unclean restores, and the battle's count in its summary (OwnersLine).
// Reads the game, never writes it. Game thread only.

#include <array>
#include <vector>
#include <cstdint>
#include <mutex>
#include <string>

#include "battle/GameBattle.hxx"
#include "lab/ArenaWatch.hxx"
#include "lab/EffectTrace.hxx"
#include "lab/FrameRecord.hxx"
#include "lab/LabClock.hxx"
#include "lab/ReplayAudit.hxx"
#include "lab/VectorAudit.hxx"
#include "netplay/BattleGame.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

// The effects' events no battle acts on (BattleEffects::Trace), from any thread: the Vfx reclaims run outside a frame or
// off the update's thread, and the getter's "dead" answers outside a reclaim with their callers (the hunt for a reclaim
// path the hold misses: EMBER_ROLLBACK_INGAME.md Results, 2026-12-03).
class VfxTraceLog final : public game::BattleEffects::Trace {
public:
	struct Counts {
		std::uint32_t reclaimsOutsideFrames = 0, reclaimsOffThread = 0, deadOutsideReclaims = 0;
		bool operator==(const Counts&) const = default;
	};
	struct Caller {
		std::uintptr_t returnAddress = 0;
		bool inUpdate = false, gameThread = false;
	};
	static constexpr std::size_t kCallers = 8;

	void DeadOutsideReclaim(std::uintptr_t returnAddress, bool inUpdate, bool gameThread) override;
	void Reclaim(bool inUpdate, bool gameThread) override;
	Counts Read() const;
	// The callers met since the last call (each distinct one once).
	std::vector<Caller> TakeNewCallers();

private:
	mutable std::mutex lock_;
	Counts counts_;
	std::array<Caller, kCallers> callers_{};
	std::size_t callerCount_ = 0, callersTaken_ = 0;
};

class LabProbe final : public netplay::BattleGame {
public:
	LabProbe(battle::GameBattle& game, game::BattleEffects& effects, LabClock& clock, netplay::LogSink log, bool x1);
	~LabProbe();
	LabProbe(const LabProbe&) = delete;
	LabProbe& operator=(const LabProbe&) = delete;

	// A battle on `system` is bound (GameBattle::Bind succeeded): what the probe remembers starts over.
	void Begin(void* system, const game::BattleAddresses& addresses);
	// The key of the live save before the newest one (a round restart's check: once the clock is back at 0 it must no
	// longer be held).
	game::FrameKey PreviousLiveKey() const { return liveKeys_[0]; }
	// With X1 on, after each outer frame: the effects' trace when it moved (counts, reclaims through the hold, new
	// callers), attributed to `frame`.
	void LogEffectsTrace(int frame);
	// The orphan audit's battle line (R2's `eva: orphans 0`): restores audited, the unclean ones and the worst counts. At
	// the battle's end the live state is audited once more.
	std::string OwnersLine();
	// The periodic effects line: the live effects and orphans now (one orphan audit), the battle's peak, the deaths held,
	// and since the last such line the Vfx spawns and Eva creations asked and refused, the kills and the effects destroyed.
	std::string EffectsLine(int frame);
	// SFXT_LAB_FRAMES: every frame's first save and the inputs fed before it go to the record too (null: none).
	void SetRecord(FrameRecord* record) { record_ = record; }
	// SFXT_LAB_TRACE: told which frame each update and load starts from (null: none).
	void SetEffectTrace(EffectTrace* trace) { effectTrace_ = trace; }
	// SFXT_LAB_TRACE: the Vfx arenas' words each traced update and restore changed (null: none).
	void SetArenaWatch(ArenaWatch* watch) { arenaWatch_ = watch; }
	// SFXT_LAB_GAUGE=full: every update, the first play's and the replay's, starts with full gauges (TeamWatch).
	void SetGaugeFull(bool full) { gaugeFull_ = full; }

	// netplay::BattleGame
	std::string_view BuildId() const override { return game_.BuildId(); }
	bool PrepareSlots(int slots, std::string* why) override { return game_.PrepareSlots(slots, why); }
	void ReleaseSlots() override { game_.ReleaseSlots(); }
	bool Save(int slot, int frame) override;
	bool Load(int slot) override;
	void Advance(const netplay::BattleFrame& frame, netplay::FramePass pass) override;
	bool InputsIgnored() const override { return game_.InputsIgnored(); }
	bool Loadable() const override { return game_.Loadable(); }
	std::uint64_t HashSlot(int slot, netplay::HashScope scope) const override { return game_.HashSlot(slot, scope); }
	void AfterFrame() override { game_.AfterFrame(); }
	const char* StateFailure() const override { return game_.StateFailure(); }
	void KeepImage(int slot, int tag) override { game_.KeepImage(slot, tag); }
	std::string DescribeDifference(int tagA, int tagB) const override { return game_.DescribeDifference(tagA, tagB); }

private:
	game::BattleSystem View() const { return game::BattleSystem(system_, *addresses_); }

	battle::GameBattle& game_;
	game::BattleEffects& effects_;
	LabClock& clock_;
	netplay::LogSink log_;
	bool x1_;
	FrameRecord* record_ = nullptr;
	EffectTrace* effectTrace_ = nullptr;
	ArenaWatch* arenaWatch_ = nullptr;
	bool gaugeFull_ = false;
	int lastSaved_ = -1; // the frame of the newest save: the next update starts from it
	void* system_ = nullptr;
	const game::BattleAddresses* addresses_ = nullptr;
	bool liveFrame_ = false;                   // the last frame played was a live one (its save is the live save)
	bool afterLoad_ = false;                   // nothing advanced since the last load
	bool rolledBack_ = false;                  // a load since the last live update
	VectorAudit vectors_; // the hashed vectors' triples after each save (x1)
	ReplayAudit replay_{log_}; // what a replay must reproduce beyond the hash (x1)
	std::array<game::FrameKey, 2> liveKeys_{}; // the last two live saves' keys, newest last
	unsigned danglingLogged_ = 0;
	VfxTraceLog trace_;
	VfxTraceLog::Counts traceLogged_{};
	std::uint32_t reclaimsLogged_ = 0;
	bool unreadableLogged_ = false;
	void CheckStacks(const char* when, int frame);
	std::array<bool, 32> unbalanced_{}; // per container, in the System's order: out of balance at the last check
	struct Owners {
		unsigned audits = 0, unclean = 0, logged = 0;
		int orphans = 0, shared = 0, dangling = 0, live = 0; // the worst of each
	};
	void AuditOwners(const char* when, int frame);
	Owners owners_;
};

} // namespace sfxt::lab
