#pragma once

// The one-process rollback self-test over the BattleGame seam
// (docs/design/EMBER_ROLLBACK_CORE.md section 4.10), ported from SFV Ember's
// core/SyncTest: game-agnostic, no GGPO, no threads, no clock, no debug
// registers.
//
// SyncTester plays one frame per Step and saves the state at the start of
// every frame. When a check is due it restores a few frames back and replays
// them with the inputs they were first played with, comparing the `Local`
// hash of every replayed frame with the hash recorded the first time. A
// difference means some state the simulation depends on is missing from the
// game's save, or the simulation reads something that is not its inputs. The
// report gives the frame, how far back the check went, and the game's own
// account of the differing regions (BattleGame::DescribeDifference).
//
// Distance 0 checks nothing: every frame is played and saved, none restored
// (the in-game lab's reference run, the frames a checked run must equal).
// Checks come every `distance` frames and go back `distance` frames, or, with
// a schedule seed, as a network's rollbacks do: each 1..distance frames after
// the last, 1..distance frames deep, so every depth starts on every kind of
// frame and checks overlap (the same seed gives the same schedule).
//
// Two rules follow GGPO. A check never restores to a frame that ignores the
// players' inputs (BattleGame::InputsIgnored), since a session never
// mispredicts one, but it still replays across such frames. And every pass
// asks the game again, from the state it is in, whether the frame ignores its
// inputs (BattleInputs), because a replay that changes the course of the battle
// changes which frames do.
//
// Mispredict mode plays each stretch twice: first with perturbed inputs, then
// restored and replayed with the true ones, as a rollback does after a wrong
// guess. State a wrong timeline leaves behind outside the save shows up as a
// difference, which a replay with the same inputs never produces.
//
// Compared images: hashes only see what a game hashes. With `compareImages`
// the restore check also asks the game to name differences between the saved
// image and the restored state (BattleGame::KeepImage, DescribeDifference),
// which catches state a restore leaves behind that the hash does not cover. It
// costs a full image copy per check, so the in-game lab turns it on only when
// hunting.
//
// A synctest runs in one process, so it cannot see what only differs between
// two (a heap address or a clock in a hashed region): that is the two-session
// tests' job.
//
// Allocation: everything is sized in the constructor; a Step allocates only
// once it has failed, to build the report.

#include "BattleGame.hxx"
#include "ConfirmedPrompts.hxx"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sfxt::netplay {

class SyncTester {
public:
	// GGPO predicts at most 8 frames ahead.
	static constexpr int kMaxDistance = 8;
	// The tags the two images of a mismatch are kept under (BattleGame::KeepImage): the first play's and the other one
	// (the replay's, or the restored state's).
	static constexpr int kSavedTag = 0;
	static constexpr int kReplayedTag = 1;

	struct Config {
		int distance = kMaxDistance;      // 0 (no checks) .. kMaxDistance; outside it is clamped
		std::uint32_t scheduleSeed = 0;   // 0: a check every `distance` frames; else random spacing and depth
		bool mispredict = false;          // replay once with perturbed inputs (pads, rematch answers) before each true replay
		std::uint32_t perturbSeed = 1;    // which wrong inputs the perturbed replay plays
		bool compareImages = false;       // also compare the restored image, not only its hash
		// Also go back to frames that ignore the inputs but the game can load (BattleGame::Loadable: KOs, slow motion,
		// Ready), which GGPO never loads: the lab's proof of the restore itself there.
		bool inputsIgnoredToo = false;
	};

	enum class Verdict {
		Clean,           // nothing found yet
		ReplayMismatch,  // a replayed frame hashes differently from its first play
		RestoreMismatch, // the restored state is not what was saved
		GameFailure,     // the game refused a save or load, or latched a StateFailure
		GateLost,        // a frame's prompt gate was not kept (PromptGates::Decide)
	};

	struct Report {
		Verdict verdict = Verdict::Clean;
		int frame = -1;       // the state frame whose hash (or image) differs
		int depth = 0;        // frames the failing check rolled back
		std::string detail;   // the differing regions by name, or the game's failure reason
	};

	struct Stats {
		int checks = 0;                 // rollbacks run
		std::uint64_t compared = 0;     // replayed frames compared, restores included
		int deepest = 0;                // the deepest check run
		int introSkips = 0;             // frames played with the intro's skip decided
		int firstIntroSkip = -1;        // the first of them
		std::array<int, kMaxDistance + 1> checksAt{}; // checks per depth (a mispredicted check counts once)
	};

	// Prepares the game's slots; a refusal is reported at once (Step returns false).
	SyncTester(BattleGame& game, const Config& config);

	// One frame, then a check when one is due. False once something was found:
	// the first report stays and later Steps do nothing.
	bool Step(const FrameInputs& inputs);

	const Report& FirstMismatch() const { return report_; }
	const Stats& Statistics() const { return stats_; }
	// The frame the next Step plays.
	int Frame() const { return frame_; }

private:
	// What is known of the state at the start of a frame.
	struct Entry {
		std::uint64_t hash = 0;
		FrameInputs inputs;      // the players' input for the frame starting from this state
		bool restorable = false; // that frame reads inputs: a rollback may start here
	};

	int RingSlot(int frame) const { return frame % ringSize_; }
	int ScratchSlot() const { return ringSize_; }
	Entry& At(int frame) { return ring_[static_cast<std::size_t>(RingSlot(frame))]; }

	bool SaveFrame(int frame);
	bool SaveTo(int slot, int frame, int depth);
	bool Restore(int frame, int depth);
	bool Healthy(int frame, int depth);
	bool Refused(int frame, int depth, const char* what);
	int OldestRestorable(int now, int depth);
	void ScheduleNextCheck();
	int Random(int from, int to); // inclusive
	bool Play(const FrameInputs& inputs, int frame, FramePass pass);
	bool Check(int from, int now);
	bool CheckRestore(int from, int depth);
	bool CheckReplay(int from, int now);
	std::string Differences(int firstSlot, int otherSlot);
	bool Fail(Verdict verdict, int frame, int depth, std::string detail);
	static FrameInputs Perturbed(const FrameInputs& inputs, int frame, std::uint32_t seed);

	BattleGame& game_;
	Config config_;
	int ringSize_;
	int frame_ = 0;
	std::uint32_t schedule_;
	int nextCheck_ = 0;
	int nextDepth_ = 0;
	std::vector<Entry> ring_;
	PromptGates gates_; // each gate's decisions, as the session keeps them
	Report report_;
	Stats stats_;
};

} // namespace sfxt::netplay
