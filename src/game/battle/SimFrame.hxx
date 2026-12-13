#pragma once

// THE simulation step (docs/design/EMBER_ROLLBACK_CORE.md section 4.5; R16, R17, R28, R44): the one function that runs
// one frame of the battle, the same for the live frame, a rollback's replayed frames and the synctest's checks. There is
// no second path: two of the sidecar's bugs were its three paths disagreeing (R28).
//
// Around exactly one call of the game's own System::Update (BattleDriver's trampoline, never the detour), in order:
//   1. x87 control word 0x027F and MXCSR 0x1F80 (R16: D3D9 leaves 24-bit precision and the sound code switches to
//      53-bit on live frames only; same inputs, 1 ULP apart, a desync);
//   2. the EmRandom singleton's seed swapped with the sim stream (R17: per-render code such as the HUD draws the same
//      seed between two simulated frames, differently on each machine). EmEffect's seed is not touched (R18: the effect
//      pools restore it);
//   3. the sounds stubbed for the frame (BattleSound::FrameScope, BeginFrame: R44-R48);
//   4. the effects' frame (BattleEffects::UpdateScope: the reclaim's frame, the stage effect guard);
//   5. the frame's pads injected into the input director's read (PadIo::InjectScope);
//   6. the battle's job lists run on this thread, in list order (the job scheduler's worker switch, +0x40, cleared):
//      the game hands each list's jobs of one order key to its worker threads and runs them at once (IDA, Steam
//      JobList_RunWithWorkers 0x7A4EF0), so their order is a race between threads (the in-game synctest, 2026-12-03:
//      two Vfx objects spawned in one update took each other's slots in a replay), and under Wine every hand-off is a
//      PulseEvent and a Sleep(0) spin;
// and everything put back in reverse order, the stream kept. The stream starts from the room's seed (StartBattle) and is
// saved and restored with the frame by the caller (Stream, SetStream); nothing holds it at a constant.
//
// THE REPLAYING STATE, which SimFrame owns and hands to the modules that act on it. From a load (Rewound) until the next
// live frame starts the battle replays: the sounds play nothing outside a frame (BattleSound::SetReplaying: a load's
// scene switch back into Fight must not call FIGHT again). Inside a replayed or checked frame the effects skip the pure decor (BattleEffects'
// UpdateScope). A live frame clears it. Game thread only.

#include <cstdint>

#include "game/BattleAddresses.hxx"
#include "game/BattleDriver.hxx"
#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattleSound.hxx"
#include "game/battle/PadIo.hxx"

namespace sfxt::game {

enum class SimPass {
	Live,  // the newest frame, as the players see it
	Resim, // a frame a rollback replays
	Check, // a frame the synctest replays to compare
};

// One frame to run: the battle's input director (BattleExtras::InputDetail), the GGPO frame whose state it starts from,
// whether the battle has fought yet (the sounds' frame numbering: BattleSound::FrameInfo), the pads every director slot
// reads, the pass, and whether a load may still put the battle back before this frame (a frame that reads the players'
// inputs ran within a rollback's reach: BattleEffects' stage effect guard trips only then).
class ReplayFeed;
struct SimStep {
	std::uint8_t* inputDirector = nullptr;
	int frame = 0;
	bool fought = false;
	SlotPads pads;
	SimPass pass = SimPass::Live;
	bool rewindable = true;
	ReplayFeed* replay = nullptr;
};

class SimFrame {
public:
	// `image` is the loaded exe the EmRandom singleton's seed resolves in.
	SimFrame(const BattleAddresses& addresses, PadIo& pads, BattleSound& sound, BattleEffects& effects,
	         const void* image = MainImage());
	SimFrame(const SimFrame&) = delete;
	SimFrame& operator=(const SimFrame&) = delete;

	// A netplay battle starts: the stream from the room's seed, nothing replaying.
	void StartBattle(std::uint32_t seed);

	// The frame: one call of update.RunOriginal() inside the scopes above. Returns the game's result.
	int Run(BattleUpdate& update, const SimStep& step);

	// Between batched replay steps only: the next battle update overwrites the movie's pending tick.
	void AdvanceAnnouncement();

	// A load put the battle back: it replays until the next live frame.
	void Rewound();

	std::uint32_t Stream() const { return stream_; }
	void SetStream(std::uint32_t stream) { stream_ = stream; }

private:
	void SetReplaying(bool replaying);

	PadIo& pads_;
	BattleSound& sound_;
	BattleEffects& effects_;
	void* const* announceMovie_;
	void* advanceAnnounce_;
	std::uint32_t* seed_;     // the EmRandom singleton's seed
	std::uint32_t& workers_;  // the job scheduler's worker switch (+0x40)
	std::uint32_t stream_ = 0;
	bool replaying_ = false;
};

} // namespace sfxt::game
