// The sidecar's battle sounds (net/SoundStubs.hxx, package AUDIO): stubs only inside a netplay simulated frame, the
// Actor's own sounds everywhere else, and a rollback that replays a sound keeps it playing instead of cutting it (the
// sync test's lost voices: a replay outside a netplay frame dropped the Play, and the restore had already stopped it).
#include "net/SoundStubs.hxx"
#include "test_support.hxx"

#include <vector>

using namespace sfxt::net;

namespace {

// The Actor: hands out real handles (category | player << 8 | serial << 16, player 0) and records every call.
struct FakeActor final : SoundBackend {
	std::vector<SoundArgs> plays;
	std::vector<uint32_t> stops;
	uint32_t serial = 0;
	uint32_t Play(const SoundArgs& args) override {
		plays.push_back(args);
		return static_cast<uint32_t>(args.category) | ++serial << 16;
	}
	void Stop(void*, uint32_t handle) override { stops.push_back(handle); }
};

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
	CHECK_EQ(actor.stops.size(), size_t{1});
	CHECK(sounds.RealSounds().empty());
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
	CHECK_EQ(sounds.State().serial, uint16_t{0});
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
	CHECK_EQ(actor.plays.size(), size_t{3});   // the voice is not started again
	CHECK_EQ(actor.stops.size(), size_t{1});   // only the second grunt the rollback took back
	CHECK_EQ(sounds.RealSounds().size(), size_t{2});
	CHECK_EQ(sounds.Tally().retaken, 1u);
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

} // namespace

int main() {
	OutsideAFrameEveryPlayIsReal();
	StubsOnlyWhileAFrameIsOpen();
	ANestedFrameKeepsTheOuterOneOn();
	AReplayOutsideAFrameDropsThePlay();
	ARollbackThatReplaysASoundKeepsIt();
	ARollbackThatTakesASoundBackStopsIt();
	TheSimsStopStopsTheRealSound();
	AStubHandleOutsideAFrameNeverReachesTheActor();
	EndingTheNetplayStopsTheRealSoundsAndForgetsTheStubs();
	AFullCategoryPushesOutItsOldestStub();
	AVoicePushedOutPlaysOnAndARollbackTakesItBack();
	AGoneActorAndANewBattleForgetEverything();
	return 0;
}
