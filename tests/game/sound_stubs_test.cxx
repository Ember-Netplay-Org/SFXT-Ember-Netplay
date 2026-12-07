// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied from tests/sidecar/sound_stubs_test.cxx (commit c93e35f7); only the include
// of the header changed, to the copy in src/game/battle. The original stays with the sidecar copy.
// The sidecar's battle sounds (net/SoundStubs.hxx, package AUDIO): stubs only inside a netplay simulated frame, the
// Actor's own sounds everywhere else, and a rollback that replays a sound keeps it playing instead of cutting it (the
// sync test's lost voices: a replay outside a netplay frame dropped the Play, and the restore had already stopped it).
#include "game/battle/SoundStubs.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <vector>

using namespace sfxt::net;

namespace {

// The Actor: hands out real handles (category | player << 8 | serial << 16, player 0) and records every call.
struct FakeActor final : SoundBackend {
	struct Followed {
		Sound real;
		bool started, insideAFrame;
	};
	std::vector<SoundArgs> plays;
	std::vector<uint32_t> stops;
	std::vector<Followed> follows;
	const SoundStubs* stubs = nullptr; // to see whether a Follow comes inside a frame
	uint32_t stoppingCallback = 0;      // a callback that returns 0 (the tick then stops its sound)
	uint32_t serial = 0;
	uint32_t Play(const SoundArgs& args) override {
		plays.push_back(args);
		return static_cast<uint32_t>(args.category) | ++serial << 16;
	}
	void Stop(void*, uint32_t handle) override { stops.push_back(handle); }
	std::vector<uint32_t> late; // StartLate's frames, one per call
	bool StartLate(const Sound&, uint32_t frames) override { return late.push_back(frames), true; }
	void Follow(const Sound& real, bool started) override {
		follows.push_back({real, started, stubs && stubs->Stubbing()});
		if (stoppingCallback && real.callback.fn == stoppingCallback) Stop(real.args.actor, real.handle);
	}
	// The cue lengths (0: unknown or looping), by cue index (args.b).
	std::vector<uint32_t> lengths;
	uint32_t LengthFrames(const SoundArgs& args) override {
		return args.b >= 0 && static_cast<size_t>(args.b) < lengths.size() ? lengths[static_cast<size_t>(args.b)] : 0;
	}
	// The chains run: the stub, whether inside a frame, and what the chained voice event played (a SoundArgs to play
	// through the stubs, as the game's 0x8AAFE0 would through the Play hook).
	struct Chained {
		Sound stub;
		bool insideAFrame;
		SoundStubs::Played played;
	};
	std::vector<Chained> chains;
	SoundStubs* playing = nullptr;
	SoundArgs reply{};
	void ChainEnded(const Sound& stub) override {
		Chained c{stub, stubs && stubs->Stubbing(), {0, SoundStubs::How::Dropped}};
		if (playing) c.played = playing->Play(reply, 4, 0, false);
		chains.push_back(c);
	}
};

// The real sounds playing out after a push-out (SoundStubs::PlayingOutSounds, the released ones).
std::vector<Sound> Released(const SoundStubs& stubs) {
	std::vector<Sound> released;
	for (const SoundStubs::PlayingOut& p : stubs.PlayingOutSounds())
		if (p.why == SoundStubs::PlayingOut::Why::Released) released.push_back(p.sound);
	return released;
}

int g_actorObject;
void* const kActor = &g_actorObject;
const SoundArgs kVoice{kActor, 10, 9, 0, 0, 0};   // the intro voice of the sync test's log
const SoundArgs kHit{kActor, 5, 6, 0, 0, 0};

void OutsideAFrameEveryPlayIsReal() {
	FakeActor actor;
	SoundStubs sounds(actor);
	CHECK(!sounds.Stubbing());
	const SoundStubs::Played played = sounds.Play(kVoice, 4, 0, false);
	CHECK(played.how == SoundStubs::How::Real);
	CHECK(!IsStubHandle(played.handle));
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK(sounds.State().playing.empty());
	// Real handles always go to the Actor.
	CHECK(!sounds.Stop(kActor, played.handle));
	CHECK(!sounds.Playing(kActor, played.handle).has_value());
	CHECK(!sounds.Cue(kActor, played.handle).has_value());
	// Sync after an offline frame changes nothing.
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK(actor.stops.empty());
}

// A sound a rollback's replay brought up frames after its own starts that far into its cue; one synced right after its
// frame, and a delayed one still inside its delay, start from the beginning.
void ASoundFoundLateStartsThatFarIn() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundArgs delayed{kActor, 5, 6, 1, 0, 1}; // a delay of 1: the Actor starts it 2 frames on
	auto frame = [&](const SoundArgs* play) {
		const SoundStubs::Frame scope(sounds);
		sounds.BeginFrame();
		if (play) sounds.Play(*play, 4, 0, false);
	};
	frame(&kHit);
	sounds.Sync();
	CHECK(actor.late.empty()); // on its frame
	// A replay of three frames, synced once after them: the first frame's sounds are two frames late.
	frame(&kVoice);
	frame(&delayed);
	frame(nullptr);
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{3});
	CHECK_EQ(actor.late.size(), size_t{2}); // the delayed one too: the Actor counts its delay from the late Play
	CHECK_EQ(actor.late[0], 2u);
	CHECK_EQ(actor.late[1], 1u);
	CHECK_EQ(sounds.Tally().startedLate, 2u);
}

// A stub first synced after later frames ran (its frame replayed in a rollback) starts that far into its cue; one the
// sim stopped before any Sync never starts.
void ASoundFoundLateStartsLateAndAStoppedOneNever() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t stopped = 0;
	auto frame = [&](int number, const SoundArgs* play, bool stop) {
		const SoundStubs::Frame scope(sounds);
		sounds.BeginFrame();
		if (play) {
			const uint32_t handle = sounds.Play(*play, 4, number, false).handle;
			if (play == &kHit) stopped = handle;
		}
		if (stop) sounds.Stop(kActor, stopped);
	};
	frame(10, &kVoice, false);
	frame(11, &kHit, false);
	frame(12, nullptr, true); // the sim stops the hit before any Sync
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1}); // the voice, two frames in
	CHECK(actor.plays[0] == kVoice);
	CHECK_EQ(actor.late.size(), size_t{1});
	CHECK_EQ(actor.late[0], 2u);
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1}); // the stopped hit never starts
	CHECK(actor.stops.empty());
}

void StubsOnlyWhileAFrameIsOpen() {
	FakeActor actor;
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame frame(sounds);
		CHECK(sounds.Stubbing());
		const SoundStubs::Played played = sounds.Play(kVoice, 4, 7, false);
		CHECK(played.how == SoundStubs::How::Stub);
		CHECK(IsStubHandle(played.handle));
		CHECK(actor.plays.empty());   // nothing reaches the Actor inside the frame
		CHECK_EQ(sounds.Playing(kActor, played.handle).value_or(-1), 1);
		CHECK_EQ(sounds.Cue(kActor, played.handle).value_or(-2), 0);
	}
	CHECK(!sounds.Stubbing());
	sounds.Sync();   // the frame's sound starts once, after it
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK(actor.plays[0] == kVoice);
	// The next frame is a menu's or an offline battle's: real again.
	CHECK(sounds.Play(kHit, 4, 8, false).how == SoundStubs::How::Real);
	CHECK_EQ(actor.plays.size(), size_t{2});
}

// The sync test's frame holds one around its whole step, and each replay's update opens its own inside it.
void ANestedFrameKeepsTheOuterOneOn() {
	FakeActor actor;
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame outer(sounds);
		{
			const SoundStubs::Frame inner(sounds);
			CHECK(sounds.Stubbing());
		}
		CHECK(sounds.Stubbing());
		CHECK(sounds.Play(kVoice, 4, 0, false).how == SoundStubs::How::Stub);
	}
	CHECK(!sounds.Stubbing());
	CHECK(actor.plays.empty());
}

void AReplayOutsideAFrameDropsThePlay() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundStubs::Played played = sounds.Play(kVoice, 4, 0, true);
	CHECK(played.how == SoundStubs::How::Dropped);
	CHECK_EQ(played.handle, 0u);
	CHECK(actor.plays.empty());
}

// The sync test's case: the live frame plays the voice, GGPO rolls back to before it and replays the same frame. The
// voice must play once, from its start, and keep playing.
void ARollbackThatReplaysASoundKeepsIt() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundStubState before = sounds.State();
	uint32_t live = 0;
	{
		const SoundStubs::Frame frame(sounds);
		live = sounds.Play(kVoice, 4, 10, false).handle;
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before);   // GgpoLoad
		const uint32_t replayed = sounds.Play(kVoice, 4, 10, true).handle;
		CHECK_EQ(replayed, live);   // the same handle as the first pass: the sim cannot tell
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK(actor.stops.empty());
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});
}

void ARollbackThatTakesASoundBackStopsIt() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundStubState before = sounds.State();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kHit, 4, 3, false);
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before);   // the remote's real input: no hit on this frame
	}
	sounds.Sync();
	CHECK(sounds.RealSounds().empty());
	CHECK(actor.stops.empty()); // parked: a later rollback may bring the hit back
	for (int i = 1; i < SoundStubs::kParkedSyncs; ++i) sounds.Sync();
	CHECK(actor.stops.empty());
	sounds.Sync();
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK_EQ(actor.plays.size(), size_t{1});
}

// The real sounds no stub follows any more are one list with a typed state: one pushed out of a full category plays
// out (released), one a rollback took back is parked and stopped after kParkedSyncs Syncs; the end of the netplay stops
// the parked and lets the released play out.
void ThePlayingOutListHoldsTheReleasedAndTheParked() {
	FakeActor actor;
	actor.lengths = {600}; // a hit that ends by itself: released, it plays out (one without a length is kept and stopped)
	SoundStubs sounds(actor);
	const SoundStubState before = sounds.State();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kHit, 1, 3, false);
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kHit, 1, 4, false); // the category's one player: the first stub is pushed out
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{2});
	const uint32_t first = 5u | 1u << 16, second = 5u | 2u << 16; // the Actor's handles: category | serial << 16
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before); // a rollback takes both stubs back
	}
	sounds.Sync();
	using Why = SoundStubs::PlayingOut::Why;
	const auto& out = sounds.PlayingOutSounds();
	CHECK_EQ(out.size(), size_t{2});
	CHECK(out[0].why == Why::Released && out[0].sound.handle == first);
	CHECK(out[1].why == Why::Parked && out[1].sound.handle == second);
	for (int i = 0; i < SoundStubs::kParkedSyncs; ++i) sounds.Sync();
	CHECK((actor.stops == std::vector<uint32_t>{second}));
	CHECK_EQ(sounds.PlayingOutSounds().size(), size_t{1});
	CHECK(sounds.PlayingOutSounds()[0].why == Why::Released);
	sounds.EndNetplay();
	CHECK_EQ(actor.stops.size(), size_t{1}); // the released plays out
	CHECK(sounds.PlayingOutSounds().empty());
}

// Two rollbacks in a row (t2-k5-d0 B, frame 5430): the first takes the hit away (its prediction of the other side had
// no hit), the second brings it back. The real sound goes on; it is not started a second time, late.
void ASoundTakenBackAndBroughtBackPlaysOnce() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundStubState before = sounds.State();
	uint32_t live = 0;
	{
		const SoundStubs::Frame frame(sounds);
		live = sounds.Play(kHit, 4, 3, false).handle;
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before); // replayed without the hit
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before); // replayed again, with it
		CHECK_EQ(sounds.Play(kHit, 4, 3, true).handle, live);
	}
	sounds.Sync();
	for (int i = 0; i < 2 * SoundStubs::kParkedSyncs; ++i) sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK(actor.stops.empty());
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});
	CHECK_EQ(sounds.Tally().retaken, 1u);
	CHECK_EQ(sounds.Tally().restarted, 0u);
}

void TheSimsStopStopsTheRealSound() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		stub = sounds.Play(kVoice, 4, 1, false).handle;
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		CHECK(sounds.Stop(kActor, stub));
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 0);
	}
	sounds.Sync();
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK(sounds.RealSounds().empty());
}

// Render-time code, or a battle whose netplay ended, can hold a stub handle: the Actor never sees it, and the sim's
// stubs are not changed from outside a frame.
void AStubHandleOutsideAFrameNeverReachesTheActor() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		stub = sounds.Play({kActor, 9, 3, 38, 2, 0}, 4, 1, false).handle;
	}
	sounds.Sync();
	CHECK(sounds.Stop(kActor, stub));   // answered here
	CHECK(actor.stops.empty());
	CHECK_EQ(sounds.State().playing.size(), size_t{1});   // the sim's stub is untouched
	CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 0);   // as the Actor answers a handle that is not its
	CHECK_EQ(sounds.Cue(kActor, stub).value_or(-2), -1);
	{
		const SoundStubs::Frame frame(sounds);   // inside the next frame the sim sees its stub again
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 1);
		CHECK_EQ(sounds.Cue(kActor, stub).value_or(-2), 2);
		CHECK_EQ(sounds.Playing(kActor, stub + (1u << 16)).value_or(-1), 0);   // a stub handle that is gone
		CHECK_EQ(sounds.Cue(kActor, stub + (1u << 16)).value_or(-2), -1);
	}
	sounds.Sync();
	CHECK(actor.stops.empty());
}

// The netplay ended (session dropped, closed or never opened) with stubs playing: no Sync comes any more, so their real
// sounds are stopped at once and the stubs forgotten; the sim's handles read as ended, and the next sounds are real.
void EndingTheNetplayStopsTheRealSoundsAndForgetsTheStubs() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t voice = 0;
	{
		const SoundStubs::Frame frame(sounds);
		voice = sounds.Play(kVoice, 4, 1, false).handle;
		sounds.Play(kHit, 4, 1, false);
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{2});
	const std::vector<Sound> real = sounds.RealSounds();
	sounds.EndNetplay();
	CHECK_EQ(actor.stops.size(), size_t{2});
	CHECK_EQ(actor.stops[0], real[0].handle);
	CHECK_EQ(actor.stops[1], real[1].handle);
	CHECK(sounds.State().playing.empty());
	CHECK(std::all_of(sounds.State().serials.begin(), sounds.State().serials.end(), [](uint16_t serial) { return serial == 0; }));
	CHECK(sounds.RealSounds().empty());
	CHECK_EQ(sounds.Playing(kActor, voice).value_or(-1), 0);
	CHECK_EQ(sounds.Cue(kActor, voice).value_or(-2), -1);
	CHECK(sounds.Stop(kActor, voice));   // the local sim's stop of its old handle: nothing reaches the Actor
	CHECK_EQ(actor.stops.size(), size_t{2});
	CHECK(sounds.Play(kVoice, 4, 2, false).how == SoundStubs::How::Real);   // it plays the voice again, for real
	sounds.Sync();   // nothing left to follow
	CHECK_EQ(actor.plays.size(), size_t{3});
	CHECK_EQ(actor.stops.size(), size_t{2});
	// A stop the sim made before the end is not replayed by a later Sync.
	{
		const SoundStubs::Frame frame(sounds);
		const uint32_t hit = sounds.Play(kHit, 4, 3, false).handle;
		sounds.Stop(kActor, hit);
	}
	sounds.EndNetplay();
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{3});
	CHECK_EQ(actor.stops.size(), size_t{2});
}

void AFullCategoryPushesOutItsOldestStub() {
	FakeActor actor;
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kHit, 1, 1, false);
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play({kActor, 5, 7, 1, 0, 0}, 1, 2, false);   // same category, one player
	}
	sounds.Sync();
	CHECK_EQ(sounds.State().playing.size(), size_t{1});
	// BETA6: the pushed-out stub's real sound plays out (the Actor's own Play picks or steals its player), not cut.
	CHECK(actor.stops.empty());
	CHECK_EQ(actor.plays.size(), size_t{2});
	CHECK_EQ(sounds.Tally().pushedOut, 1u);
	// No player at all: Play fails as the Actor's would.
	const SoundStubs::Frame frame(sounds);
	CHECK_EQ(sounds.Play(kVoice, 0, 3, false).handle, 0u);
}

// A long voice line in a category of two keeps playing through the grunts after it (Beta 5 cut it at the second one),
// and a rollback that undoes the push takes the same real sound back instead of starting it again.
void AVoicePushedOutPlaysOnAndARollbackTakesItBack() {
	FakeActor actor;
	SoundStubs sounds(actor);
	const SoundArgs grunt{kActor, 10, 3, 0, 0, 0};
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kVoice, 2, 1, false);
		sounds.Play(grunt, 2, 1, false);
	}
	sounds.Sync();
	const SoundStubState before = sounds.State();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(grunt, 2, 2, false);   // pushes the voice's stub out
	}
	sounds.Sync();
	CHECK(actor.stops.empty());
	CHECK_EQ(actor.plays.size(), size_t{3});
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before);   // the remote's input: no second grunt
	}
	sounds.Sync();
	for (int i = 0; i < SoundStubs::kParkedSyncs; ++i) sounds.Sync(); // the taken-back grunt is parked that long
	CHECK_EQ(actor.plays.size(), size_t{3});   // the voice is not started again
	CHECK_EQ(actor.stops.size(), size_t{1});   // only the second grunt the rollback took back
	CHECK_EQ(sounds.RealSounds().size(), size_t{2});
	CHECK_EQ(sounds.Tally().retaken, 1u);
	CHECK_EQ(sounds.Tally().restarted, 0u);
}

void AGoneActorAndANewBattleForgetEverything() {
	FakeActor actor;
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kVoice, 4, 1, false);
	}
	sounds.Sync();
	sounds.ActorGone(kActor);
	CHECK(sounds.State().playing.empty());
	CHECK(sounds.RealSounds().empty());
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kHit, 4, 2, false);
	}
	sounds.Reset();
	CHECK(sounds.State().playing.empty());
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});   // the stub before Reset never started
}

// BETA13: the voice's callback (Pan, PDR_EFX) and the position the game sets right after Play reach its real sound,
// after the frame: at its start and once per Sync while it plays, never inside a frame.
constexpr uint32_t kVoicePan = 0x8AA010, kVoiceChain = 0x8AB680, kComponent = 0x2000;
void ACallbackAndPositionFollowTheRealSoundAfterTheFrame() {
	FakeActor actor;
	SoundStubs sounds(actor);
	actor.stubs = &sounds;
	const float at[4] = {1, 2, 3, 0};
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		stub = sounds.Play(kVoice, 4, 1, false).handle;
		CHECK(sounds.SetCallback(kActor, stub, {kVoicePan, kComponent}));
		CHECK(sounds.SetPosition(kActor, stub, at));
		CHECK(actor.follows.empty());   // nothing of the game's runs in the frame
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	CHECK_EQ(actor.follows.size(), size_t{1});
	CHECK(actor.follows[0].started);
	CHECK(!actor.follows[0].insideAFrame);
	CHECK_EQ(actor.follows[0].real.handle, sounds.RealSounds()[0].handle);
	CHECK(actor.follows[0].real.callback == (SoundCallback{kVoicePan, kComponent}));
	CHECK(actor.follows[0].real.position.set);
	CHECK_EQ(actor.follows[0].real.position.xyzw[2], 3.0f);
	{
		const SoundStubs::Frame frame(sounds);   // the next frame
	}
	sounds.Sync();
	CHECK_EQ(actor.follows.size(), size_t{2});
	CHECK(!actor.follows[1].started);
	CHECK(!actor.follows[1].insideAFrame);
	// Real handles go to the Actor; a stub outside a frame changes nothing.
	CHECK(!sounds.SetCallback(kActor, actor.follows[0].real.handle, {kVoicePan, kComponent}));
	CHECK(sounds.SetCallback(kActor, stub, {0x1234, kComponent}));
	sounds.Sync();
	CHECK(actor.follows.back().real.callback == (SoundCallback{kVoicePan, kComponent}));
	for (const auto& f : actor.follows) CHECK(!f.insideAFrame);
}

// The callback and position are the sim's: a rollback restores them with the stub, and the real sound follows the
// restored ones.
void ARollbackRestoresTheCallback() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		stub = sounds.Play(kHit, 4, 1, false).handle;
		sounds.SetCallback(kActor, stub, {0xBA6B30, kComponent});
	}
	sounds.Sync();
	const SoundStubState saved = sounds.State();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.SetCallback(kActor, stub, {0xBA6B50, kComponent});   // a predicted frame
	}
	sounds.Sync();
	CHECK_EQ(actor.follows.back().real.callback.fn, 0xBA6B50u);
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(saved);   // GgpoLoad
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});   // the same real sound
	CHECK_EQ(actor.follows.back().real.callback.fn, 0xBA6B30u);
	CHECK_EQ(sounds.State().playing[0].callback.fn, 0xBA6B30u);
}

// DETERMINISM: the voice chain (0x8AB680) fires the next voice event when the real sound ends, which differs per
// machine. It never reaches a real sound: its tail (0x8AA010, Pan and PDR_EFX) does. And whatever the real sound does
// (a callback that stops it, as the tick would), the sim's answers stay the stub's.
void TheVoiceChainNeverReachesARealSound() {
	FakeActor actor;
	SoundStubs sounds(actor);
	sounds.SwapCallback(kVoiceChain, kVoicePan);
	actor.stoppingCallback = kVoicePan;
	const SoundArgs line{kActor, 9, 3, 38, 2, 0};
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		stub = sounds.Play(line, 4, 1, false).handle;
		sounds.SetCallback(kActor, stub, {kVoiceChain, kComponent});
	}
	sounds.Sync();
	CHECK_EQ(sounds.Tally().swapped, 1u);
	CHECK_EQ(sounds.State().playing[0].callback.fn, kVoicePan);
	for (const auto& f : actor.follows) CHECK(f.real.callback.fn != kVoiceChain);
	CHECK_EQ(actor.stops.size(), size_t{1});   // the real sound "ended" at once
	{
		const SoundStubs::Frame frame(sounds);
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 1);   // the sim still sees its stub
		CHECK_EQ(sounds.Cue(kActor, stub).value_or(-2), 2);
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});   // and the real sound is not started again
}

// F-snd-2: a pushed-out sound plays out without its callback (its object may be freed by the sim once no stub of it is
// left), and a rollback that takes it back gives it the stub's callback again.
void APushedOutSoundIsNeverFollowedWithItsCallback() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t hit = 0;
	{
		const SoundStubs::Frame frame(sounds);
		hit = sounds.Play(kHit, 1, 1, false).handle;
		sounds.SetCallback(kActor, hit, {0xBA6B30, kComponent});
	}
	sounds.Sync();
	const SoundStubState before = sounds.State();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play({kActor, 5, 7, 1, 0, 0}, 1, 2, false);   // pushes the hit out
	}
	const size_t followed = actor.follows.size();
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
	}
	sounds.Sync();
	CHECK_EQ(Released(sounds).size(), size_t{1});
	CHECK(!Released(sounds)[0].callback.fn);
	for (size_t i = followed; i < actor.follows.size(); ++i) CHECK(actor.follows[i].real.stub != hit);
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Restore(before);   // the remote's input: no second hit
	}
	sounds.Sync();
	CHECK_EQ(sounds.Tally().retaken, 1u);
	CHECK_EQ(sounds.Tally().restarted, 0u);
	CHECK_EQ(actor.follows.back().real.stub, hit);
	CHECK_EQ(actor.follows.back().real.callback.fn, 0xBA6B30u);
}

// BETA13 ("17 taken back by a rollback" with no rollback): before FIGHT the frame number stood still, and a pushed-out
// stub's released sound was taken back for a new play of the same sound in the "same" frame, which never started.
void TwoPlaysOfOneSoundAreTwoSoundsEvenInOneFrame() {
	FakeActor actor;
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kVoice, 1, 7, false);
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kVoice, 1, 7, false);   // the same arguments and frame: pushes the first out
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{2});
	CHECK_EQ(sounds.Tally().retaken, 0u);
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});
	CHECK_EQ(Released(sounds).size(), size_t{1});
	// A stop names its own instance: stopping the second does not cut the first, playing out.
	{
		const SoundStubs::Frame frame(sounds);
		sounds.Stop(kActor, sounds.State().playing[0].handle);
	}
	sounds.Sync();
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK_EQ(actor.stops[0], uint32_t{10 | 2u << 16});   // the second real sound
	CHECK_EQ(Released(sounds).size(), size_t{1});
}

// RoundStart / MatchStart (0x87D9D0 -> 0x49BE30 for categories 1, 2, 5-8, 9-12): the stubs of those stop with the
// real players, so the sim no longer counts them as playing; category 4 (loops) plays on.
void ARoundStartStopsTheStubsOfItsCategories() {
	FakeActor actor;
	SoundStubs sounds(actor);
	CHECK(!sounds.StopCategories(kActor, 1, 2));   // outside a frame: the Actor's own
	uint32_t voice = 0, loop = 0, grunt = 0;
	{
		const SoundStubs::Frame frame(sounds);
		voice = sounds.Play({kActor, 9, 1, 0, 0, 0}, 1, 1, false).handle;
		sounds.Play({kActor, 5, 2, 0, 0, 0}, 1, 1, false);
		loop = sounds.Play({kActor, 4, 3, 0, 0, 0}, 1, 1, false).handle;
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds);
		grunt = sounds.Play({kActor, 5, 4, 0, 0, 0}, 1, 2, false).handle;   // pushes the first hit out: it plays out
	}
	sounds.Sync();
	CHECK_EQ(Released(sounds).size(), size_t{1});
	CHECK_EQ(actor.plays.size(), size_t{4});
	{
		const SoundStubs::Frame frame(sounds);
		CHECK(sounds.StopCategories(kActor, 1, 2));
		CHECK(sounds.StopCategories(kActor, 2, 3));
		CHECK(sounds.StopCategories(kActor, 5, 9));
		CHECK(sounds.StopCategories(kActor, 9, 13));
		CHECK_EQ(sounds.Playing(kActor, voice).value_or(-1), 0);
		CHECK_EQ(sounds.Playing(kActor, grunt).value_or(-1), 0);
		CHECK_EQ(sounds.Playing(kActor, loop).value_or(-1), 1);
	}
	sounds.Sync();
	CHECK_EQ(actor.stops.size(), size_t{3});   // the voice, the grunt and the hit playing out
	CHECK(Released(sounds).empty());
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});   // the loop
	CHECK_EQ(sounds.Tally().categoryStops, 4u);
}

} // namespace

// THE END (BETA13): a stub ends on the tick its cue's length says, the same on every machine: Playing and Cue then read
// an ended sound (so the voice's priority check lets the next line play), and its real sound plays out.
void AStubEndsOnItsEndFrame() {
	FakeActor actor;
	actor.lengths = {0, 3};
	SoundStubs sounds(actor);
	const SoundArgs line{kActor, 11, 15, 1, 5, 0};
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		stub = sounds.Play(line, 4, 1, false).handle;
		CHECK_EQ(sounds.State().playing[0].end, 4u);
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});
	for (int tick = 2; tick <= 3; ++tick) {
		const SoundStubs::Frame frame(sounds);
		sounds.BeginFrame();
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 1);
		CHECK_EQ(sounds.Cue(kActor, stub).value_or(-2), 5);
	}
	sounds.Sync();
	{
		const SoundStubs::Frame frame(sounds); // tick 4: it ended as the frame began
		sounds.BeginFrame();
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 0);
		CHECK_EQ(sounds.Cue(kActor, stub).value_or(-2), -1);
	}
	sounds.Sync();
	CHECK(actor.stops.empty());   // played out, not cut
	CHECK_EQ(Released(sounds).size(), size_t{1});
	CHECK_EQ(sounds.Tally().ended, 1u);
	CHECK(actor.chains.empty());  // no chain on it
}

// A real sound runs a few frames past its cue's length. Its stub has ended, so the sim lets the next line play, but the
// Actor refuses it while the tail's priority is above its own: the tail makes room. A sound pushed out by the count
// (its end not reached) is left alone.
void AnEndedSoundsTailMakesRoomForTheNextLine() {
	struct BusyActor final : SoundBackend {
		std::vector<uint32_t> busy, stops; // the one player's sound, if any
		uint32_t serial = 0, refused = 0;
		uint32_t Play(const SoundArgs& args) override {
			if (!busy.empty()) return ++refused, 0;
			busy.push_back(static_cast<uint32_t>(args.category) | ++serial << 16);
			return busy.back();
		}
		void Stop(void*, uint32_t handle) override {
			stops.push_back(handle);
			busy.erase(std::remove(busy.begin(), busy.end(), handle), busy.end());
		}
		void Follow(const Sound&, bool) override {}
		uint32_t LengthFrames(const SoundArgs& args) override { return args.b == 1 ? 3 : 0; }
		void ChainEnded(const Sound&) override {}
	} actor;
	SoundStubs sounds(actor);
	// {actor, category, sheet, cue index, priority, delay}: loud has a length (cue index 1) and priority 1.
	const SoundArgs loud{kActor, 11, 15, 1, 1, 0}, quiet{kActor, 11, 15, 2, 0, 0}, louder{kActor, 11, 15, 2, 1, 0};
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		sounds.Play(loud, 1, 1, false);
	}
	sounds.Sync();
	const uint32_t tail = actor.busy.at(0);
	for (int tick = 2; tick <= 4; ++tick) { // tick 4: the stub ended, its real sound still plays
		const SoundStubs::Frame frame(sounds);
		sounds.BeginFrame();
		if (tick == 4) sounds.Play(quiet, 1, 4, false);
	}
	sounds.Sync();
	CHECK_EQ(actor.refused, 1u);
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK_EQ(actor.stops.at(0), tail);
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});
	CHECK(sounds.RealSounds().at(0).handle != 0 && sounds.RealSounds().at(0).handle != tail);
	CHECK(Released(sounds).empty());
	CHECK_EQ(sounds.Tally().madeRoom, 1u);

	// Pushed out by the count while it plays: the Actor's refusal stands.
	{
		const SoundStubs::Frame frame(sounds); // tick 5: quiet (no length) is pushed out by the next one
		sounds.BeginFrame();
		sounds.Play(quiet, 1, 5, false);
	}
	sounds.Sync();
	CHECK_EQ(actor.refused, 2u);
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK_EQ(sounds.RealSounds().at(0).handle, 0u);
	CHECK_EQ(Released(sounds).size(), size_t{1});

	// One that ended long ago has stopped by itself: it is not the sound in the way, and is not stopped again.
	BusyActor late;
	SoundStubs later(late);
	for (int tick = 1; tick <= 40; ++tick) {
		const SoundStubs::Frame frame(later);
		later.BeginFrame();
		if (tick == 1) later.Play(loud, 1, 1, false); // ends at tick 4
		if (tick == 40) later.Play(quiet, 1, 40, false);
		if (tick == 1 || tick == 4) {
			later.Sync();
		}
	}
	later.Sync();
	CHECK_EQ(late.refused, 1u); // the fake's player is still busy: the refusal stands
	CHECK(late.stops.empty());

	// The window's edge: 29 ticks after the end it still makes room, 30 ticks after it no more.
	for (const int at : {33, 34}) {
		BusyActor edge;
		SoundStubs edged(edge);
		for (int tick = 1; tick <= at; ++tick) {
			const SoundStubs::Frame frame(edged);
			edged.BeginFrame();
			if (tick == 1) edged.Play(loud, 1, 1, false); // ends at tick 4
			if (tick == at) edged.Play(quiet, 1, at, false);
			if (tick == 1 || tick == 4) edged.Sync();
		}
		edged.Sync();
		CHECK_EQ(edge.stops.size(), size_t{at == 33 ? 1u : 0u});
		CHECK_EQ(edged.Tally().madeRoom, at == 33 ? 1u : 0u);
	}

	// A tail the Actor would have stolen itself (its priority is not above the new one's) is not what refused the Play:
	// it is left alone, and nothing counts as room made.
	BusyActor same;
	SoundStubs equal(same);
	for (int tick = 1; tick <= 4; ++tick) {
		const SoundStubs::Frame frame(equal);
		equal.BeginFrame();
		if (tick == 1) equal.Play(loud, 1, 1, false);
		if (tick == 4) equal.Play(louder, 1, 4, false);
		if (tick == 1) equal.Sync();
	}
	equal.Sync();
	CHECK_EQ(same.refused, 1u);
	CHECK(same.stops.empty());
	CHECK_EQ(equal.Tally().madeRoom, 0u);
}

// A delayed Play (e frames) starts after them, then plays its length.
void ADelayedStubEndsAfterItsDelay() {
	FakeActor actor;
	actor.lengths = {0, 3};
	SoundStubs sounds(actor);
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		sounds.Play({kActor, 11, 15, 1, 5, 2}, 4, 1, false);
	}
	CHECK_EQ(sounds.State().playing[0].end, 1u + 3u + 3u);
}

// The end and the tick are sim state: a rollback restores both, and the replay ends the stub on the same tick.
void TheEndIsSavedAndRestoredWithTheFrame() {
	FakeActor actor;
	actor.lengths = {0, 2};
	SoundStubs sounds(actor);
	const SoundArgs line{kActor, 11, 15, 1, 5, 0};
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		stub = sounds.Play(line, 4, 1, false).handle;
	}
	const SoundStubState saved = sounds.State();
	sounds.Sync();
	{ const SoundStubs::Frame frame(sounds); sounds.BeginFrame(); } // tick 2
	{ const SoundStubs::Frame frame(sounds); sounds.BeginFrame(); } // tick 3: ended
	sounds.Sync();
	CHECK(sounds.State().playing.empty());
	sounds.Restore(saved); // back to tick 1
	CHECK_EQ(sounds.State().tick, 1u);
	{
		const SoundStubs::Frame frame(sounds); // tick 2 again
		sounds.BeginFrame();
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 1);
	}
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), size_t{1});   // its released sound is taken back, not started again
	CHECK_EQ(sounds.RealSounds().size(), size_t{1});
	{
		const SoundStubs::Frame frame(sounds); // tick 3 again: ends again
		sounds.BeginFrame();
		CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 0);
	}
}

// An unknown or looping cue (length 0) never ends, as before.
void AnUnknownOrLoopingLengthNeverEnds() {
	FakeActor actor;
	SoundStubs sounds(actor);
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds);
		sounds.BeginFrame();
		stub = sounds.Play({kActor, 3, 2, 7, 0, 0}, 4, 1, false).handle;
	}
	CHECK_EQ(sounds.State().playing[0].end, 0u);
	sounds.BeginFrame(); // outside a frame: no tick
	CHECK_EQ(sounds.State().tick, 1u);
	for (int i = 0; i < 1000; ++i) { const SoundStubs::Frame frame(sounds); sounds.BeginFrame(); }
	const SoundStubs::Frame frame(sounds);
	sounds.BeginFrame();
	CHECK_EQ(sounds.Playing(kActor, stub).value_or(-1), 1);
	CHECK_EQ(sounds.Tally().ended, 0u);
}

// A voice chain's stub runs the chain inside the frame where it ends: the reply it plays is a stub of that frame (and,
// in the sidecar, draws the sim's random numbers: the frame is inside NetSimUpdate's RNG swap). A stopped chain stub
// (Stop, a push-out, a round start) runs none, as the game's (its callback sees the sound end only by itself).
void TheChainFiresInsideTheFrameWhereItsStubEnds() {
	FakeActor actor;
	actor.lengths = {2};
	SoundStubs sounds(actor);
	actor.stubs = &sounds;
	actor.playing = &sounds;
	actor.reply = {kActor, 12, 20, 4, 1, 0}; // the partner's reply
	sounds.SwapCallback(kVoiceChain, kVoicePan);
	uint32_t stub = 0, stopped = 0;
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		stub = sounds.Play({kActor, 11, 16, 0, 5, 0}, 4, 1, false).handle;
		sounds.SetCallback(kActor, stub, {kVoiceChain, kComponent});
		stopped = sounds.Play({kActor, 9, 16, 0, 5, 0}, 4, 1, false).handle;
		sounds.SetCallback(kActor, stopped, {kVoiceChain, kComponent});
		sounds.Stop(kActor, stopped);
	}
	CHECK(sounds.State().playing[0].chain);
	sounds.Sync();
	{ const SoundStubs::Frame frame(sounds); sounds.BeginFrame(); } // tick 2
	CHECK(actor.chains.empty());
	sounds.Sync();
	{ const SoundStubs::Frame frame(sounds); sounds.BeginFrame(); } // tick 3: the line ends, its chain runs
	CHECK_EQ(actor.chains.size(), size_t{1});
	CHECK_EQ(actor.chains[0].stub.handle, stub);
	CHECK_EQ(actor.chains[0].stub.callback.object, kComponent);
	CHECK(actor.chains[0].insideAFrame);
	CHECK(actor.chains[0].played.how == SoundStubs::How::Stub);
	CHECK(IsStubHandle(actor.chains[0].played.handle));
	CHECK_EQ(sounds.State().playing.size(), size_t{1});   // the reply's stub
	CHECK(sounds.State().playing[0].args == actor.reply);
	CHECK_EQ(sounds.Tally().chained, 1u);
	const size_t plays = actor.plays.size();
	sounds.Sync();
	CHECK_EQ(actor.plays.size(), plays + 1);   // the reply starts after the frame
}

// F-snd2-2: a rollback across a chain stub's end gives the stub back, and the replay ends it again and runs the chain
// again, inside the replayed frame (the sidecar restores the voice components' +0x170/+0x174 with the frame, so the
// replayed chain sees the next event the live one saw).
void ARollbackAcrossAChainEndRunsTheChainAgain() {
	FakeActor actor;
	actor.lengths = {2};
	SoundStubs sounds(actor);
	actor.stubs = &sounds;
	sounds.SwapCallback(kVoiceChain, kVoicePan);
	uint32_t stub = 0;
	{
		const SoundStubs::Frame frame(sounds); // tick 1
		sounds.BeginFrame();
		stub = sounds.Play({kActor, 11, 16, 0, 5, 0}, 4, 1, false).handle;
		sounds.SetCallback(kActor, stub, {kVoiceChain, kComponent});
	}
	sounds.Sync();
	const SoundStubState saved = sounds.State();
	for (int tick = 2; tick <= 4; ++tick) {
		const SoundStubs::Frame frame(sounds);
		sounds.BeginFrame();
	}
	sounds.Sync();
	CHECK_EQ(actor.chains.size(), size_t{1}); // live: ended on tick 3
	sounds.Restore(saved);                    // back to tick 1
	CHECK_EQ(sounds.State().playing.size(), size_t{1});
	CHECK(sounds.State().playing[0].chain);
	for (int tick = 2; tick <= 4; ++tick) {
		const SoundStubs::Frame frame(sounds);
		sounds.BeginFrame();
		CHECK_EQ(actor.chains.size(), static_cast<size_t>(tick >= 3 ? 2 : 1));
	}
	sounds.Sync();
	CHECK(actor.chains[1].insideAFrame);
	CHECK_EQ(actor.chains[1].stub.handle, stub);
	CHECK_EQ(actor.plays.size(), size_t{1}); // the line's real sound started once, and was not started again
}

// A voice's stub handle counts the voices only: how many sounds another category played (the stage's, an effect's, any
// presentation a graphics setting adds) never moves it, so the voice component's copy (E8) is the same on every machine.
void AStubSerialCountsItsOwnCategoryOnly() {
	const auto voiceHandle = [](int stageSounds) {
		FakeActor actor;
		SoundStubs sounds(actor);
		const SoundStubs::Frame frame(sounds);
		sounds.Play(kVoice, 4, 1, false);
		for (int i = 0; i < stageSounds; ++i) sounds.Play(SoundArgs{kActor, 3, 31, 2, 0, 0}, 8, 1, false);
		return sounds.Play(kVoice, 4, 1, false).handle;
	};
	CHECK_EQ(voiceHandle(0), voiceHandle(3));
	CHECK_EQ(voiceHandle(0) >> 16, uint32_t{2}); // the second voice of the battle
}

int main() {
	AStubSerialCountsItsOwnCategoryOnly();
	OutsideAFrameEveryPlayIsReal();
	StubsOnlyWhileAFrameIsOpen();
	ASoundFoundLateStartsThatFarIn();
	ASoundFoundLateStartsLateAndAStoppedOneNever();
	ANestedFrameKeepsTheOuterOneOn();
	AReplayOutsideAFrameDropsThePlay();
	ARollbackThatReplaysASoundKeepsIt();
	ARollbackThatTakesASoundBackStopsIt();
	ASoundTakenBackAndBroughtBackPlaysOnce();
	TheSimsStopStopsTheRealSound();
	AStubHandleOutsideAFrameNeverReachesTheActor();
	EndingTheNetplayStopsTheRealSoundsAndForgetsTheStubs();
	AFullCategoryPushesOutItsOldestStub();
	AVoicePushedOutPlaysOnAndARollbackTakesItBack();
	AGoneActorAndANewBattleForgetEverything();
	ACallbackAndPositionFollowTheRealSoundAfterTheFrame();
	ARollbackRestoresTheCallback();
	TheVoiceChainNeverReachesARealSound();
	APushedOutSoundIsNeverFollowedWithItsCallback();
	TwoPlaysOfOneSoundAreTwoSoundsEvenInOneFrame();
	ARoundStartStopsTheStubsOfItsCategories();
	AStubEndsOnItsEndFrame();
	AnEndedSoundsTailMakesRoomForTheNextLine();
	ADelayedStubEndsAfterItsDelay();
	TheEndIsSavedAndRestoredWithTheFrame();
	AnUnknownOrLoopingLengthNeverEnds();
	TheChainFiresInsideTheFrameWhereItsStubEnds();
	ARollbackAcrossAChainEndRunsTheChainAgain();
	ThePlayingOutListHoldsTheReleasedAndTheParked();
	return 0;
}
