#pragma once

// SFxT's side of the rollback seam (docs/design/EMBER_ROLLBACK_CORE.md sections 2.3, 4.4, 4.8 and 5.3; package B4):
// netplay::BattleGame over one bound battle System, composed of the state graft (the engine's memento rings, the gap
// list, the flow), the simulation step, and the presentation modules that follow a rollback (sounds, HUD, effects).
//
// THE ORDER (the state-graft engineer's, design 2.3 and 4.8), each step timed for a StepClock:
//   Save(slot, frame)  Mementos (the key kept in the slot; HudUndo notes the frame's record), Rings (once per battle),
//                      Extras, Flow, Stream, Sound, Effects (last)
//   Load(slot)         Hold (every director's ring still has the key), FlowBefore (back into Fight across a KO),
//                      EffectsBefore (the frame's late-stamped Vfx objects kept), RestoreMementos (inside a HudUndo::Rewind to
//                      the slot's frame), RestoreExtras, RestoreFlow, RestoreStream, RestoreSound,
//                      RestoreEffects (last: after the containers' restore killed what was born after the frame)
//   Advance            Update: SimFrame::Run, one call of the game's update (under the frame's intro-skip decision)
//   AfterFrame         AfterFrame: once per outer frame, the sounds catch up
// A load never reads the spawn clock again: the extras put it back (E1). Any failing step latches a typed failure; from
// then on no call reaches the game (Save and Load answer false, Advance does nothing) and the session aborts. Effects and
// sounds never fail a step: they are presentation, their results are counted and logged.
//
// Ownership: the modules that hold hooks (PadIo, BattleSound, HudUndo, BattleEffects, BattlePatches, DemoSkips) and the
// engine calls live for the process and are lent here; the graft (BattleExtras, FlowState), the step (SimFrame), the hash
// and the slot records are this object's, sized at Bind and kept across battles. No allocation per frame. Game thread only
// (asserted in debug builds).

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "battle/BattleImages.hxx"
#include "battle/CheckpointImages.hxx"
#include "battle/DirectorSlots.hxx"
#include "battle/InPlaceGames.hxx"
#include "battle/NativeReplay.hxx"
#include "battle/SaveWatch.hxx"
#include "game/BattleAddresses.hxx"
#include "game/BattleDriver.hxx"
#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattleExtras.hxx"
#include "game/battle/BattlePatches.hxx"
#include "game/battle/BattleSound.hxx"
#include "game/battle/DemoSkips.hxx"
#include "game/battle/EngineCalls.hxx"
#include "game/battle/FlowState.hxx"
#include "game/battle/GameplayHash.hxx"
#include "game/battle/HudUndo.hxx"
#include "game/battle/MementoStore.hxx"
#include "game/battle/PadIo.hxx"
#include "game/battle/RollbackWindow.hxx"
#include "game/battle/SimFrame.hxx"
#include "netplay/BattleGame.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {

enum class BattleStep : std::uint8_t {
	Mementos, Rings, Extras, Flow, Stream, Sound, Effects,
	EffectsBooks, EffectsLinks, EffectsTraces, EffectsPools, // Effects' parts (within it, not added to a save's sum)
	Hold, FlowBefore, EffectsBefore, RestoreMementos, RestoreExtras, RestoreFlow, RestoreStream, RestoreSound, RestoreEffects,
	Update, Hash, AfterFrame,
};
const char* Name(BattleStep step);

// Where each step's time goes (design X12: the per-part costs of a save, a load and a frame).
class StepClock {
public:
	virtual ~StepClock() = default;
	virtual void Timed(BattleStep step, double ms) = 0;
};

// Why the battle can no longer follow GGPO's timeline, latched for the rest of the battle.
enum class GameFailure : std::uint8_t {
	NotBound, BadSlot,
	ReplayUnavailable,
	NoDirectorRings, RingUninitialised, RingTooShallow, ExtrasTooMany,
	NotSaved, RingLostFrame, NotAFightFrame, NoFightScene, SceneSwitchFailed, ExtrasNotSaved, RequestOnHeap,
};
const char* Describe(GameFailure failure);

// Whether Cross Gauge refills to full on every playable (readsInputs) simulation frame.
enum class GaugePolicy : std::uint8_t { Standard, Full };

// The process's hook-holding modules, installed by the composition root and lent to every battle.
struct GameModules {
	game::EngineCalls& engine;
	game::PadIo& pads;
	game::BattleSound& sound;
	game::HudUndo& hud;
	game::BattleEffects& effects;
	game::BattlePatches& patches;
	game::DemoSkips& demoSkips;
};

class GameBattle final : public netplay::BattleGame {
public:
	// The save slots any session may ask for (GGPO's 10, the synctest's distance + 2).
	static constexpr int kMaxSlots = static_cast<int>(game::kRollbackWindowFrames);

	GameBattle(const game::BattleAddresses& addresses, GameModules modules, netplay::LogSink log, const void* image = game::MainImage());
	~GameBattle() override;
	GameBattle(const GameBattle&) = delete;
	GameBattle& operator=(const GameBattle&) = delete;

	// A netplay battle on `system` with the room's `seed`: the graft bound, the modules' battles begun, the patches on.
	// False refuses netplay for this battle (the reason in *why; nothing stays bound). A second Bind ends the first.
	bool Bind(void* system, std::uint32_t seed, std::string* why);
	// Its netplay ends (the session closed, or the System went): patches off, the modules' battles ended, its end line.
	void Unbind();
	bool Bound() const { return system_ != nullptr; }

	// The game's result of the last frame Advance ran (what the update detour returns for an outer frame).
	int LastUpdateResult() const { return lastUpdate_; }

	// This machine's pad for director slot `slot`, read before the frame (PadIo::ReadLocal). 0 unbound.
	std::uint16_t ReadLocalPad(int slot);
	// The gauge policy implied by a battle lineup (practice lineups refill Cross Gauge on playable frames).
	static constexpr GaugePolicy GaugePolicyOf(game::Lineup lineup) {
		const game::LineupSpec* spec = game::SpecOf(lineup);
		return spec && spec->practice ? GaugePolicy::Full : GaugePolicy::Standard;
	}
	// The agreed launch controls both pad routing and practice gauge refill.
	void ConfigureLineup(game::Lineup lineup) {
		Configure(DirectorSlots::RoomSeats(lineup), GaugePolicyOf(lineup));
	}
	// Explicit pad routing and gauge policy (e.g. synctest lab identity mapping or SFXT_LAB_GAUGE=full).
	void Configure(DirectorSlots slots, GaugePolicy gauge) {
		directorSlots_ = slots;
		gaugePolicy_ = gauge;
	}
	void WatchReplay(std::span<const netplay::FrameRecord> frames);
	// The battle's pads for a frame's inputs, through the map.
	game::SlotPads PadsFor(const netplay::FrameInputs& inputs) const;

	// The battle's next game event once GGPO's last confirmed input confirms its frame (InPlaceGames): a game's result
	// (taking it lets the game's held save start, R39), then the Restart that starts the next game in place, and so on,
	// in order and each once.
	std::optional<GameEvent> TakeConfirmedEvent(int lastConfirmedInput);
	// The round of the match the live state is in (ResultWatch::Round), for a desync's report.
	std::optional<int> Round() const;

	void SetStepClock(StepClock* clock) { clock_ = clock; }
	// A developer's watch on the saves and fed inputs (lab builds; null: none). Set before a session starts.
	void SetSaveWatch(SaveWatch* watch) { watch_ = watch; }
	SaveWatch* Watch() const { return watch_; }
	std::optional<GameFailure> Failure() const { return failure_; }

	// The lab's view (lab/): the key a slot's save recorded its mementos under, the kept images (with their bytes when
	// asked for before the session prepares its slots: the hunting mode, a copy of every hashed byte per save).
	game::FrameKey SavedKey(int slot) const { return slots_.at(static_cast<std::size_t>(slot)).key; }
	void KeepImageBytes(bool keep) { images_.KeepBytes(keep); }
	const BattleImages& Images() const { return images_; }
	// The lab's reference record (lab/FrameRecord): a slot's sim stream, and its save hashed as HashSlot hashes it in
	// `scope`, every part told to `parts` when given (an image of its own: NewImage, keeping at most `byteRoom` bytes).
	// Right after the Save. The bound
	// battle as the lab reads it (its seed audit).
	std::uint32_t SavedStream(int slot) const { return slots_.at(static_cast<std::size_t>(slot)).stream; }
	std::uint64_t HashSlotParts(int slot, netplay::HashScope scope, game::HashPartSink* parts) const;
	SaveImage NewImage(std::size_t byteRoom = SaveImage::kMaxBytes) const { return SaveImage(hash_, image_, byteRoom); }
	game::BattleSystem View() const { return game::BattleSystem(system_, *addresses_, image_); }
	// The effects module, for the lab's audits (read only).
	const game::BattleEffects& Effects() const { return modules_.effects; }
	// The lab's coverage of a battle, a synctest's or a room's: the signals and messages the battle posts to the stage on
	// live frames (null: none watched).
	void SetSignalWatch(game::BattleEffects::SignalWatch* watch) { modules_.effects.SetSignalWatch(watch); }

	// The rematch prompt over the WIN of a game that may go on in place: what the frames' prompt words decided.
	const netplay::RematchPrompt& Prompt() const { return games_.Prompt(); }
	// The game's address row for the Restart is present: the WIN may be held for it. The row belongs to this process's
	// address table, not to a bound battle (a room asks it at install, before any battle has loaded). Absent, the offer
	// is off (logged once) and the game's own Restart would be refused.
	bool RestartAvailable() const { return addresses_ && addresses_->objects.systemMessage.Present(); }
	// The game's WIN (or DRAW) screen is up: asked for over a counted result since the last Restart, and down again once a
	// Restart is posted (InPlaceGames). The room's post-match prompt opens with it.
	bool ResultScreenUp() const { return games_.ResultScreenUp(); }

	// netplay::BattleGame
	std::string_view BuildId() const override;
	bool PrepareSlots(int slots, std::string* why) override;
	// The checkpoint saves a desync report reads, held until the session (and its watchers' drain) is over.
	void ReleaseSlots() override;
	bool Save(int slot, int frame) override;
	bool CaptureReplay(int frame, bool followingFile) override;
	bool Load(int slot) override;
	std::optional<int> RestoreReplay(int target) override;
	void BetweenReplayFrames() override { sim_.AdvanceAnnouncement(); }
	void Advance(const netplay::BattleFrame& frame, netplay::FramePass pass) override;
	bool InputsIgnored() const override;
	netplay::Scene SkippableScene() const override;
	bool Loadable() const override;
	std::uint64_t HashSlot(int slot, netplay::HashScope scope) const override;
	netplay::CheckpointHash HashCheckpoint(int slot) const override;
	// The name of part `part` of HashCheckpoint's sums (game::GameplayHash::PartName), for a desync report.
	std::string CheckpointPartName(std::size_t part) const { return hash_.PartName(part); }
	// One of the latest checkpoints' saves as HashCheckpoint read it, bytes and all (CheckpointImages), for a desync report.
	const CheckpointImages& CheckpointImagesKept() const { return checkpointImages_; }
	void AfterFrame() override;
	const char* StateFailure() const override;
	void KeepImage(int slot, int tag) override;
	std::string DescribeDifference(int tagA, int tagB) const override;

private:
	struct Slot {
		game::FrameKey key{};
		int frame = -1;
		int replayRound = -1; // the shared native reader is outside the director memento
		std::uint32_t stream = 0;
		bool saved = false;
		bool fight = false;
		bool clean = false; // no live Vfx links to revive
	};
	class Timed;
	template <class F> decltype(auto) Step(BattleStep step, F&& run);

	bool Fail(GameFailure failure);
	void NoteScore(int frame);
	bool SaveReplayPoint(int slot, int frame);
	// The prompt decided End over a finished battle: the game's own Restart message goes to the System before this
	// frame's update, and the next game begins (InPlaceGames::Restarted). A refused Restart ends the hold with a line.
	void RestartInPlace();
	Slot* SlotAt(int slot);
	// A slot's save hashed in `scope` (HashSlot, HashCheckpoint, HashSlotParts), every part told to `parts` when given.
	game::HashedSave HashSave(int slot, netplay::HashScope scope, game::HashPartSink* parts) const;
	void NoteEffects(game::SaveResult result);
	void NoteEffects(game::RestoreResult result);
	void AssertGameThread() const;

	const game::BattleAddresses* addresses_;
	GameModules modules_;
	netplay::LogSink log_;
	const void* image_;
	game::BattleExtras extras_;
	game::FlowState flow_;
	game::SimFrame sim_;
	std::optional<NativeReplay> replay_;
	mutable game::GameplayHash hash_; // its gap list grows as classes are met: hashing a const save still notes them
	mutable BattleImages images_;     // HashSlot (Local) keeps the parts of the save it hashes, for DescribeDifference
	mutable CheckpointImages checkpointImages_; // HashCheckpoint keeps the save it hashes, bytes and all, for a desync report
	InPlaceGames games_;

	void* system_ = nullptr;
	std::array<Slot, kMaxSlots> slots_{};
	int slotCount_ = 0;
	// The last slot is reserved for practice. Cycle through the others, at most one
	// retained point every two seconds, restarting the cycle at a restored anchor.
	struct ReplayAnchors {
		int next = 0, due = 0;
		void Kept(int index, int frame, int capacity) {
			if (index < capacity) next = (index + 1) % capacity;
			due = frame + 120;
		}
	} anchors_;
	DirectorSlots directorSlots_;                  // where each machine's pad goes (Configure / ConfigureLineup)
	GaugePolicy gaugePolicy_ = GaugePolicy::Standard;
	int held_ = 0;                 // the GGPO frame whose state the battle holds
	int lastRestorable_ = 0;       // the newest frame played that reads the players' inputs (a load may target it)
	bool fought_ = false;          // a frame with the players' inputs has run (the sounds' frame numbering)
	bool ringsChecked_ = false;
	int lastUpdate_ = 0;
	std::optional<GameFailure> failure_;
	StepClock* clock_ = nullptr;
	SaveWatch* watch_ = nullptr;
	std::thread::id thread_;

	// Counted for the battle's end line; the first of each kind is logged at once.
	struct Counts {
		unsigned saves = 0, loads = 0, frames = 0, ownersGone = 0, liveWordsKept = 0, seedsMoved = 0;
		unsigned effectsNotSaved = 0, effectsNotRestored = 0, noSoundActor = 0;
		std::size_t hashGapsLogged = 0;
	} counts_;
};

} // namespace sfxt::battle
