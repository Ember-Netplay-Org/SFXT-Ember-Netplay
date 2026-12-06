#pragma once

// lab/SyncTestLab: the rollback core's in-game lab (docs/design/EMBER_ROLLBACK_CORE.md sections 4.10, 5.4 and 7, rung R2;
// docs/design/EMBER_ROLLBACK_INGAME.md). Under SFXT_SYNCTEST (lab/LabOptions.hxx) it is the process's battle driver and
// builds on the process's battle stack (battle/BattleStack: the one composition of the core's hooks and GameBattle, the
// product's too), committed in ONE transaction after the port base's (the sidecar's own netcode hooks are not installed
// in this process: src/sfxt/Sidecar.cxx, ChooseBattleOwner); then its own probe, clock and record over GameBattle.
//
// A lab battle is the one the caller's predicate claims (the forced Versus of SFXT_FORCE_PICKS: the sidecar's
// TakeForcedBattle, true once per started battle, a rematch included). On its first update the lab binds GameBattle to
// it (the room seed: SFXT_LAB_SEED; the fighters' seed base is the launch's, SFXT_FORCE_SEED) and plays it frame by frame through the SyncTester with LabBot's pads for both
// slots: each frame played, saved and, when a check is due, restored and replayed with the same inputs, compared by the
// Local hash; at depth 0 the reference run (every frame played and saved, none restored). After each outer
// frame GameBattle's AfterFrame (sounds, HUD) and the confirmed result (every input is confirmed in one process).
// Every other battle, and the rest of a lab battle after a mismatch, runs the game's own update.
//
// On a mismatch: the frame, the depth, the differing parts by name, with SFXT_LAB_BYTES their byte ranges and two state
// dumps (lab/StateDump) of the first-played and the replayed image in the data folder; the battle then runs on
// unbound. At the battle's end (its System's destructor, or a rematch) one summary: frames, checks and replayed frames
// per depth, mismatches, the time lines (LabClock), then GameBattle's own end lines.
//
// No debug registers anywhere (R61). Game thread only.

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "battle/BattleStack.hxx"
#include "battle/GameBattle.hxx"
#include "game/BattleDriver.hxx"
#include "lab/Coverage.hxx"
#include "lab/FrameRecord.hxx"
#include "lab/LabBot.hxx"
#include "lab/LabClock.hxx"
#include "lab/LabInstall.hxx"
#include "lab/LabOptions.hxx"
#include "lab/LabProbe.hxx"
#include "netplay/NetplayLog.hxx"
#include "netplay/SyncTester.hxx"

namespace sfxt::lab {

class SyncTestLab final : public game::BattleDriver {
public:
	// InstallSyncTestLab (lab/LabInstall.hxx): the lab, hooked, or null.
	static SyncTestLab* Install(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle,
	                            MatchStarted matchStarted, std::filesystem::path dataDir, std::string* why);

	int Update(game::BattleUpdate& update) override;
	void BattleGone(void* system) override;

private:
	SyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle, std::filesystem::path dataDir,
	            std::unique_ptr<battle::BattleStack> stack);
	void Begin(void* system);
	void End(const char* why);
	void Summary();
	int Frame();
	void Mismatch();
	void AfterFrame(std::int32_t clockBefore, double ms);
	void WatchClock(std::int32_t before, std::int32_t after);
	void WatchControl();
	void WatchRequest();
	void Discover();
	void WaitForShot();
	void RequestStream();
	std::uint8_t* TimeState() const;
	std::uint32_t BattleSeed() const; // this battle's seeds (each battle of a run its own)
	std::uint32_t BotSeed() const;
	static constexpr std::size_t kFloor = 0xA8; // the time state's floor
	game::BattleSystem View() const { return game::BattleSystem(system_, *addresses_); }

	LabOptions options_;
	netplay::LogSink log_;
	TakeLabBattle takeLabBattle_;
	std::filesystem::path dataDir_;
	std::unique_ptr<battle::BattleStack> stack_;
	const game::BattleAddresses* addresses_;
	game::BattleEffects& effects_;
	battle::GameBattle* game_;
	LabClock clock_;
	std::optional<LabProbe> probe_;
	Coverage coverage_{log_};
	std::optional<FrameRecord> record_; // SFXT_LAB_FRAMES
	game::HookSet traceHooks_;               // the effect trace's, committed after the stack's
	std::optional<EffectTrace> effectTrace_; // SFXT_LAB_TRACE's lines and the effects line's counts
	ArenaWatch arenaWatch_{log_, options_.trace}; // SFXT_LAB_TRACE's watch: lines

	// The battle the lab plays now (null: none).
	void* system_ = nullptr;
	std::optional<netplay::SyncTester> tester_;
	std::optional<LabBot> bot_;
	int frame_ = 0;          // outer frames played in this battle (the synctest's and the reference's frame)
	int introSkipAsked_ = -1; // SFXT_LAB_INTRO_SKIP: the frame the players' asks are stamped with
	int fightFrames_ = 0;    // of them, frames that read the players' inputs
	std::size_t nextDiscovery_ = 0;
	std::uint32_t control_[2] = {};
	std::array<std::uint8_t, 0x1C> request_{}; // the scene machine's request (+0x74), as last logged
	int vfxListed_ = 0;      // SFXT_LAB_VFX: the live Vfx objects after the last frame
	std::vector<std::uintptr_t> vfxClasses_; // the Vfx object classes met in the containers' lists (logged once each)
	unsigned battles_ = 0, mismatches_ = 0, hitches_ = 0;
	std::optional<int> winner_; // the match's winning side (-1 a draw), once its result is final
};

} // namespace sfxt::lab
