#pragma once

// Battle sounds under rollback (docs/design/EMBER_ROLLBACK_CORE.md sections 3.4, 4.8 and 5.2), the sidecar's SidecarSound.cxx
// re-homed. A simulated frame never starts a real sound: each Play becomes a stub (SoundStubs.hxx), the stubs are saved
// and restored with every frame, and after each outer frame Sync makes the real sounds follow the stubs, so a rollback
// neither cuts a sound nor plays it twice, a sound found late starts that far into itself, and the K.O. call is heard once.
// What the game does with a sound lives behind SoundGame (BattleSoundGame.cxx); the policy here runs on fakes in the tests.
//
// Order for the frame driver: BeginBattle once per netplay battle; per simulated frame a FrameScope around the update and
// BeginFrame inside it; Save(slot) and Restore(slot, frame) with the game state; Sync once after each OUTER frame (never
// per resimulated frame); EndBattle when the battle's netplay ends. Everything is on the game thread.
// Includes: Windows and Detours through HookSet; no GGPO, no netplay/.

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "../BattleAddresses.hxx"
#include "../HookSet.hxx"
#include "SoundLog.hxx"
#include "SoundStubs.hxx"

namespace sfxt::game {

constexpr unsigned kSoundCategories = 13; // the Actor's categories

// The callbacks a stub keeps for Sync to run on its real sound. 0: none (the build has no such callback).
struct SoundCallbacks {
	std::uint32_t voiceChain = 0, voice = 0, effect = 0, effectTracked = 0;
};

// Whether this build's voices are part of the simulation. Absent: the build lacks the voice addresses (Steam), so its
// stubs never end and no voice chain runs, and a room must not mix it with a build that has them. Patched: the voice
// human test was patched, both machines pick the same lines. PatchFailed: the build has the voice columns but the patch
// did not take, so its stub ends and voice chain still run and its simulation is neither a stock one's nor a patched one's.
enum class VoiceSim { Absent, Patched, PatchFailed };

enum class FollowResult { Ended, Followed, CallbackStopped };

// What a voice chain step did (log only): the partner that played, null when there was no partner voice.
struct ChainStep {
	void* voice = nullptr;
	void* partner = nullptr;
	int event = 0;
};

// The game, as BattleSound needs it: the Actor's own calls, its memory, the cue sheets and the voice chain. The real one is
// in BattleSoundGame.cxx, a test's a fake.
class SoundGame {
public:
	virtual ~SoundGame() = default;

	// The Actor's own Play and Stop (the trampolines, past the hooks).
	virtual std::uint32_t PlayReal(const net::SoundArgs& args) = 0;
	virtual int StopReal(void* actor, std::uint32_t handle) = 0;

	// The Actor's state. The Play of a silenced Actor fails; Capacity is a category's player count (0 for an unknown one);
	// a real sound is playing while its player has not ended.
	virtual bool PlayRefused(void* actor) const = 0;
	virtual std::size_t Capacity(void* actor, int category) const = 0;
	virtual bool IsPlaying(void* actor, std::uint32_t handle) const = 0;

	// The start time (ms) of a real sound's CRI player. False: nothing was written (no layout for the build, no player,
	// or 0 while no start time was ever set). Misses counts the players it could not reach, since the last call.
	virtual bool SetStartMs(void* actor, std::uint32_t handle, int ms) = 0;
	virtual unsigned TakeStartMisses() = 0;

	// A cue's length in ms from its cue sheet (0: unknown, looping or no cue sheets on this build).
	virtual std::uint32_t CueLengthMs(int sheet, int cue) const = 0;

	// The stub's position and callback on its real sound, as the Actor's tick would run them.
	virtual FollowResult Follow(const net::Sound& real) = 0;
	// The chain part of a voice's end, for the voice component whose line ended.
	virtual ChainStep RunVoiceChain(std::uint32_t voice) = 0;

	virtual SoundCallbacks Callbacks() const = 0;
	virtual VoiceSim Voices() const = 0;
};

class SoundAudit;

class BattleSound : private net::SoundBackend {
public:
	// The frame number a stub records (the log's, and a held sound waits for it): the GGPO frame once the battle fights,
	// before the first FIGHT the netplay frames run so far (no GGPO frame moves there).
	struct FrameInfo {
		int frame = 0;
		bool fight = false;
	};
	static constexpr int kAllConfirmed = INT_MAX; // Sync's argument when no sound is held for a confirmed frame

	// The game's own sounds, once InstallInto has run; or another game (the tests').
	BattleSound();
	explicit BattleSound(SoundGame& game);
	~BattleSound();
	BattleSound(const BattleSound&) = delete;
	BattleSound& operator=(const BattleSound&) = delete;

	// Adds the Actor's hooks to `hooks` and applies the voice patch, for the exe image loaded at `image`. The SetCallback,
	// SetPosition and StopCategories hooks only on a build with the stub callbacks (addresses.soundCallbacks); the voice
	// chain and stub ends only on one with the voice addresses (addresses.voiceChain). One installation per process: the
	// hooks reach this object through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
	VoiceSim Voices() const;

	void SetLog(SoundLog::Sink sink, bool detail);

	// A netplay battle starts: nothing carries over. It ends (EndBattle: the netplay ended, the rest is local): the real
	// sounds the stubs started stop and the stubs are forgotten, the sim's stub handles then read as ended sounds.
	void BeginBattle();
	void EndBattle();

	// RAII: a simulated frame, inside it every Play is a stub. Nests (the sync test's outer scope covers a whole step).
	class FrameScope {
	public:
		explicit FrameScope(BattleSound& sound) : frame_(sound.stubs_) {}

	private:
		net::SoundStubs::Frame frame_;
	};
	// Inside the scope, once per simulated frame, live or replayed: the frame it simulates, then the stubs that reached
	// their end end (their real sounds play out) and a voice chain's chain part runs here, in the sim.
	void BeginFrame(const FrameInfo& frame);
	// The frame driver replays frames (a rollback's, or a check's): a Play outside a frame scope then plays nothing.
	void SetReplaying(bool replaying) { replaying_ = replaying; }

	// The saved stubs, one per save slot: reserved once for `slots` slots (false for none). Save and Restore are the
	// frame's: Restore puts the stubs back and tells the announcer dedupe the outside calls from `frame` on are undone.
	bool PrepareSlots(int slots);
	void Save(int slot);
	void Restore(int slot, int frame);

	// After each outer frame, and any rollback before it: the real sounds follow the stubs. confirmedFrame: the newest frame
	// whose inputs every player has, when sounds are held for it (a stub of a later frame gets no real sound yet).
	void Sync(int confirmedFrame = kAllConfirmed);
	// An offline frame (log only): how long the game's own sounds play, the baseline the netplay lines are read against.
	void AuditOffline();

	const net::SoundStubs::Counts& Tally() const { return stubs_.Tally(); }

	// The hooks' answers, each for the game thread inside a call of the Actor. The glue calls the Actor's own where an
	// answer says it was not a stub's.
	std::uint32_t OnPlay(const net::SoundArgs& args);
	// Where the next call came from in the exe (preferred-base VAs, innermost first): a `sound: ... from` line with the
	// detail lines.
	struct CallerPath {
		std::array<std::uint32_t, 8> va{};
		std::size_t count = 0;
	};
	bool Detailed() const { return log_.Detailed(); }
	void NoteCaller(const char* call, const CallerPath& path) const;
	bool OnStop(void* actor, std::uint32_t handle);                       // true: a stub's, answered
	std::optional<int> OnPlaying(void* actor, std::uint32_t handle);      // nullopt: a real handle
	std::optional<int> OnCue(void* actor, std::uint32_t handle);
	bool OnSetCallback(void* actor, std::uint32_t handle, net::SoundCallback asked); // true: a stub's, kept
	bool OnSetPosition(void* actor, std::uint32_t handle, const float (&xyzw)[4]);   // true: a stub's, kept
	bool OnStopCategories(void* actor, int first, int end);               // true: the stubs', answered (inside a frame)
	void OnActorGone(void* actor);

private:
	// net::SoundBackend: what Sync, a stub's end and a late start ask of the Actor.
	std::uint32_t Play(const net::SoundArgs& args) override;
	void Stop(void* actor, std::uint32_t handle) override;
	void Follow(const net::Sound& real, bool started) override;
	std::uint32_t LengthFrames(const net::SoundArgs& args) override;
	void ChainEnded(const net::Sound& stub) override;
	bool StartLate(const net::Sound& real, std::uint32_t frames) override;

	// A netplay battle's calls from outside the frames: the scene flow's announcer calls (round, FIGHT, K.O.), real ones.
	// A rollback across a KO puts the scene back to Fight, the replay reaches the KO again and the Finish scene calls "K.O."
	// a second time over the first (heard twice, some 0.1 s apart). A call is tagged with the last simulated frame; a
	// rollback to that frame or before it has undone the scene switch that made it, so the same call again while the first
	// still plays is that one: its handle is the answer and nothing new starts. A call no rollback reached is the game's
	// own when it comes again (the result screen calls one cue twice in a frame). Calls before the first FIGHT are not
	// kept: no rollback runs there, and their tag is not a GGPO frame.
	struct OutsideCall {
		net::SoundArgs args;
		std::uint32_t handle = 0;
		int frame = 0;
		bool rolledBack = false; // stays set: a second rollback across the same KO is answered the same way
	};
	std::uint32_t PlayingOutsideCall(const net::SoundArgs& args) const;
	void RememberOutsideCall(const net::SoundArgs& args, std::uint32_t handle);

	void Bind(SoundGame& game);
	void NoteRealInFrame(std::uint32_t handle);
	void LogPlay(const char* how, const net::SoundArgs& args, std::uint32_t handle) const;
	void LogTally(const char* when);
	bool ValidSlot(int slot) const { return slot >= 0 && static_cast<std::size_t>(slot) < slots_.size(); }

	SoundGame* game_ = nullptr;
	std::unique_ptr<SoundGame> owned_;      // the game's own, made by InstallInto
	SoundLog log_;
	net::SoundStubs stubs_;
	std::unique_ptr<SoundAudit> audit_;
	SoundCallbacks callbacks_;
	FrameInfo frame_;
	bool replaying_ = false;
	bool netplay_ = false;
	std::vector<net::SoundStubState> slots_;
	std::array<OutsideCall, 4> outside_{};
	std::size_t outsideNext_ = 0;
	bool voiceNoLengthLogged_ = false;      // this battle's first voice without a length was logged
	bool realVoiceChainLogged_ = false;     // the first real voice chain in a netplay battle was logged (once per process)
	unsigned realInFrame_ = 0;              // log only: by-handle calls with a real handle inside a frame
};

} // namespace sfxt::game
