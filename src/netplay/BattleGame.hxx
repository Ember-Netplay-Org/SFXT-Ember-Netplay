#pragma once

// The seam between the game-agnostic rollback core and one game's battle
// (docs/design/EMBER_ROLLBACK_CORE.md section 5.1), in the shape of SFV Ember's
// GameAdapter.
//
// battle/GameBattle implements it over SFxT's engine (its mementos, the gap
// list, the flow, the sim step); tests/netplay/MockBattle implements it over a
// small deterministic fighter, so RollbackSession, the synctest and the
// checkpoints are tested without the game.
//
// Everything here runs on the game thread, inside the session's GGPO calls or
// right after them. Saves live in the game's own preallocated slots: the
// session names a slot by its index (0 .. slots - 1 of PrepareSlots) and GGPO
// only ever holds a pointer to the session's SavePool entry for it.

#include "CheckpointParts.hxx"
#include "SfxtInput.hxx"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sfxt::netplay {

// Which pass runs a frame. The simulation is the same for all three; only
// presentation (sounds, effects that must not start twice) reads it.
enum class FramePass {
	Live,  // the newest frame, played once as the players see it
	Resim, // a frame GGPO replays after a rollback
	Check, // a frame the synctest replays to compare
};

// Which bytes a hash covers.
enum class HashScope {
	Local, // everything a restore writes but proven render-only bytes: the synctest's
	Peers, // what two machines playing the same frames agree on: the checkpoints'
};

class BattleGame {
public:
	virtual ~BattleGame() = default;

	// The game build and the state layout. Two machines play each other only
	// when these are equal.
	virtual std::string_view BuildId() const = 0;

	// Once per session, before the first Save: make `slots` save slots, so no
	// save allocates. False refuses the session, with the reason in *why.
	virtual bool PrepareSlots(int slots, std::string* why) = 0;

	// The session closed (watchers drained too): what PrepareSlots made that
	// only the session reads may be given back. Default: nothing is.
	virtual void ReleaseSlots() {}

	// The state before input `frame` (GGPO's state frame) into `slot`. False:
	// the state cannot be saved faithfully; StateFailure says why from then on.
	virtual bool Save(int slot, int frame) = 0;

	// Offline viewer: keep seek points independently of GGPO's rolling window. A practice branch
	// must not overwrite the recording. Games without retained points only need the current save.
	virtual bool CaptureReplay(int frame, bool /*followingFile*/, CheckpointHash* checkpoint)
	{
		if (!Save(0, frame)) return false;
		if (checkpoint) *checkpoint = HashCheckpoint(0);
		return true;
	}
	// Choose, load and branch the retained timeline together. Missing means restart from
	// the recording unless StateFailure reports that the game could not restore safely.
	virtual std::optional<int> RestoreReplay(int /*target*/) { return std::nullopt; }
	// A game with presentation paced by the outer loop must consume intermediate updates.
	virtual void BetweenReplayFrames() {}

	// Back to exactly what Save(slot) recorded. False: the restore was refused
	// before anything was written, or failed after; either way the battle can
	// no longer follow GGPO's timeline and the session aborts. StateFailure
	// says why.
	virtual bool Load(int slot) = 0;

	// Exactly one deterministic frame on these inputs, already shaped by
	// BattleInputs (no prompt bits; zero pads on an ignored frame), and the
	// frame's prompts (the rematch decision) and intro-skip decision
	// (IntroSkipPrompt.hxx).
	virtual void Advance(const BattleFrame& frame, FramePass pass) = 0;

	// Whether the next frame ignores the players' inputs, read from the state
	// it starts from (SFxT: every frame but a running round of Fight). GGPO is
	// told, so no rollback starts on such a frame.
	virtual bool InputsIgnored() const = 0;
	// Whether a Load of the state the next frame starts from is possible at all (the synctest's everyframe mode goes back
	// to frames GGPO never loads; SFxT: any frame of the Fight scene, intros and other scenes are refused by type).
	virtual bool Loadable() const { return !InputsIgnored(); }

	// The hash of what Save(slot) recorded, in `scope`. Called right after that
	// Save, before any other Save or Load.
	virtual std::uint64_t HashSlot(int slot, HashScope scope) const = 0;
	// A checkpoint's hash: HashSlot(slot, Peers) and the sums of the parts it
	// folds (CheckpointParts.hxx), called where that would be. A game that
	// names no parts hands the hash alone.
	virtual CheckpointHash HashCheckpoint(int slot) const
	{
		return {HashSlot(slot, HashScope::Peers), {}};
	}

	// After each outer frame the session advanced (never per replayed frame):
	// presentation catches up with what rollbacks changed (sound, HUD).
	virtual void AfterFrame() = 0;

	// Why the game can no longer keep its state faithful, latched for the rest
	// of the battle; null while it can. The session asks after every Save,
	// Load and Advance and aborts on a reason.
	virtual const char* StateFailure() const = 0;

	// Diagnostics for the synctest and desync dumps: keep what Save(slot)
	// recorded under `tag`, and name where two kept images differ.
	virtual void KeepImage(int slot, int tag)
	{
		(void)slot;
		(void)tag;
	}
	virtual std::string DescribeDifference(int tagA, int tagB) const
	{
		(void)tagA;
		(void)tagB;
		return {};
	}
};

} // namespace sfxt::netplay
