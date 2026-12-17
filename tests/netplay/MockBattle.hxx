#pragma once

// A small deterministic battle that implements BattleGame, so the rollback
// session, the synctest and the checkpoints are tested without SFxT (ported from
// SFV Ember's testbed/MockFighter). Machine p plays fighter p, on side p % 2,
// against fighter p ^ 1: a 1v1 plays fighters 0 and 1 (2 and 3 stand idle), a
// 2v2 of four machines both duels; a side's rounds are won on its fighters' health.
//
// Its state is three regions, as the game's is many: "world" (the fight,
// hashed), "flow" (the round flow's KO latch, hashed) and "presentation" (an
// animation clock: saved and restored, never hashed). Like SFxT's battle it
// has an intro and a break after each KO whose frames ignore the players'
// inputs (InputsIgnored), and a round flow that reacts to a KO two frames late.
// A frame's rematch decision changes its world as the game's does: a held
// frame does not count the round timer down, End starts the round again, so two machines that
// decided a frame differently publish different checkpoints.
//
// Its bugs can be switched on, one per class of real problem a game's save
// can have:
//
// * StateOutsideSave: a value the simulation reads and writes that no save
//   holds (the sidecar's input director counters).
// * ReadsNonInput: the simulation reads something that is neither state nor
//   input (a per-process call count).
// * UnmaskedPointer: a heap address kept in the state and hashed, so two
//   processes hash differently while playing identically.
// * FlowOutsideSave: the round flow is not saved (FlowState's E10), so a KO
//   on guessed inputs stays latched after the rollback that undoes it.
// * UnmaskedClock: a per-process clock kept in the state and hashed for peers:
//   one process replays it exactly, so only peers see it differ.
//
// Failure injection drives the session's abort paths: a refused save, a
// failed load, an abort from inside a frame (OnAdvance).

#include "netplay/BattleGame.hxx"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace sfxt::netplay::testbed {

enum MockBug : unsigned {
	kBugNone = 0,
	kBugStateOutsideSave = 1u << 0,
	kBugReadsNonInput = 1u << 1,
	kBugUnmaskedPointer = 1u << 2,
	kBugFlowOutsideSave = 1u << 3,
	kBugUnmaskedClock = 1u << 4,
	// Not a bug: every frame reads the inputs (no intro or KO break ignores them), so GGPO's ignored-inputs path never
	// runs; the mesh test's control for it.
	kInputsNeverIgnored = 1u << 5,
};

// The pad bits the mock reads.
enum MockPad : std::uint16_t {
	kBack = 1u << 0,    // away from the opponent
	kForward = 1u << 1, // toward the opponent
	kUp = 1u << 2,
	kPunch = 1u << 3,
};

class MockBattle final : public BattleGame {
public:
	static constexpr int kIntroFrames = 45;      // a round's frames before its fight reads inputs
	static constexpr int kKoBreakFrames = 90;    // from a KO to the next round's intro
	static constexpr int kFighters = kMaxMachines, kSides = 2;
	static constexpr const char* kSaveRefused = "the mock refused a save";
	static constexpr const char* kLoadFailed = "the mock could not restore a save";

	explicit MockBattle(unsigned bugs = kBugNone);

	// BattleGame
	std::string_view BuildId() const override { return "mockbattle-1"; }
	bool PrepareSlots(int slots, std::string* why) override;
	bool Save(int slot, int frame) override;
	bool Load(int slot) override;
	void Advance(const BattleFrame& frame, FramePass pass) override;
	bool InputsIgnored() const override {
		return !(bugs_ & kInputsNeverIgnored) && (world_.frame < world_.fightFrom || world_.koAt >= 0);
	}
	Scene openingScene = Scene::Intro;
	Scene SkippableScene() const override {
		return InputsIgnored() && world_.frame < world_.fightFrom ? openingScene : Scene::None;
	}
	std::uint64_t HashSlot(int slot, HashScope scope) const override;
	void AfterFrame() override { ++calls_.afterFrames; }
	const char* StateFailure() const override { return stateFailure_; }
	void KeepImage(int slot, int tag) override { kept_[tag] = slots_.at(static_cast<std::size_t>(slot)); }
	std::string DescribeDifference(int tagA, int tagB) const override;

	// From battle frame `frame` on, this copy's P1 loses a point of health a
	// frame: a real desync, which only peers can see.
	void DesyncFrom(int frame) { desyncFrom_ = frame; }
	// The save of state frame `frame` is refused (StateFailure latches).
	void RefuseSaveOf(int frame) { refuseSaveOf_ = frame; }
	// The first restore once the live battle has passed `frame` fails.
	void FailLoadAfter(int frame) { failLoadAfter_ = frame; }
	// Called at the start of every Advance with the battle frame and the pass.
	void OnAdvance(std::function<void(int frame, FramePass pass)> hook) { onAdvance_ = std::move(hook); }

	struct Calls {
		int saves = 0, loads = 0, advances = 0, resimulated = 0, afterFrames = 0;
	};
	const Calls& CallCount() const { return calls_; }
	int Frame() const { return world_.frame; }
	int Health(int player) const { return world_.fighters[player].health; }
	int RoundsWon(int side) const { return world_.roundsWon[side]; }
	// Frames that were handed pads while their inputs are ignored, or prompt
	// bits at all: what BattleInputs exists to prevent.
	int InputViolations() const { return inputViolations_; }
	// The frames one decision was played on: how many live (re-simulations
	// differ per machine; decisions do not), and the first frame on any pass.
	struct Decided {
		int live = 0;
		int first = -1;
		void Note(int frame, FramePass pass);
		bool operator==(const Decided&) const = default;
	};
	const Decided& IntroSkips() const { return introSkips_; }
	const Decided& RematchHolds() const { return rematchHolds_; }
	const Decided& RematchEnds() const { return rematchEnds_; }
	// The live state's hash, as a save of it would hash.
	std::uint64_t LiveHash(HashScope scope) const;
	// The inputs each battle frame was last played with (a replay replaces the first play's): what the machines must
	// agree on frame for frame once it is confirmed.
	const std::vector<FrameInputs>& PlayedInputs() const { return played_; }

private:
	struct Fighter {
		std::int32_t x, y, vx, vy;
		std::int32_t health;
		std::int32_t attackFrames;
		std::int32_t hitstun;
		std::int32_t facing;
	};
	struct World {
		std::int32_t frame;
		std::uint32_t rng;
		Fighter fighters[kFighters];
		std::uint64_t owner;        // a heap address: differs between processes
		std::int32_t roundTimer;
		std::int32_t koAt;          // the battle frame of this round's KO, -1 before
		std::int32_t clock;         // read once, at construction: differs between two copies
		std::int32_t fightFrom;     // the first frame of this round that reads inputs
		std::int32_t roundsWon[kSides];
	};
	static_assert(sizeof(World) == 168, "no padding in the world: every byte is hashed");
	struct Presentation {
		float animationClock; // advances with frames; restored, never hashed
	};
	// One save, or one kept image: every region.
	struct Image {
		World world{};
		std::int32_t flowKoFrame = -1;
		Presentation presentation{};
	};

	Image Capture() const;
	std::uint64_t Hash(const Image& image, HashScope scope) const;
	void Simulate(const FrameInputs& inputs);
	void StartRound();

	unsigned bugs_;
	World world_{};
	std::int32_t flowKoFrame_ = -1; // the round flow, outside the save with kBugFlowOutsideSave
	Presentation presentation_{};
	std::int32_t comboCounter_ = 0; // outside every save (kBugStateOutsideSave)
	std::int32_t callsSinceStart_ = 0; // never state (kBugReadsNonInput)
	std::unique_ptr<int> heapMarker_;
	std::vector<Image> slots_;
	std::map<int, Image> kept_;
	std::vector<FrameInputs> played_;
	Calls calls_;
	int inputViolations_ = 0;
	Decided introSkips_, rematchHolds_, rematchEnds_;
	int desyncFrom_ = -1, refuseSaveOf_ = -1, failLoadAfter_ = -1;
	std::function<void(int, FramePass)> onAdvance_;
	const char* stateFailure_ = nullptr;
};

} // namespace sfxt::netplay::testbed
