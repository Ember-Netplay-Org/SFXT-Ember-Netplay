// Item 24 (loops that never stopped online, 2026-12-07): the Actor never takes the player of a sound with a priority below 0
// (the chainsaw stance and Pandora's loop play at -2), a released sound that cannot end is never let go of, and a stop reaches
// the real sound wherever it is. The rest of the stubs' rules are in sound_stubs_test.cxx; this file is its second half.
#include "game/battle/SoundStubs.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <vector>

using namespace sfxt::net;

namespace {

// The Actor: hands out real handles (category | serial << 16) and records every call. Every cue is endless (no length)
// except the ones listed in `lengths` by cue index (args.b).
struct FakeActor final : SoundBackend {
	std::vector<SoundArgs> plays;
	std::vector<uint32_t> stops;
	std::vector<uint32_t> lengths;
	uint32_t serial = 0;
	uint32_t Play(const SoundArgs& args) override {
		plays.push_back(args);
		return static_cast<uint32_t>(args.category) | ++serial << 16;
	}
	void Stop(void*, uint32_t handle) override { stops.push_back(handle); }
	void Follow(const Sound&, bool) override {}
	uint32_t LengthFrames(const SoundArgs& args) override {
		return args.b >= 0 && static_cast<size_t>(args.b) < lengths.size() ? lengths[static_cast<size_t>(args.b)] : 0;
	}
	void ChainEnded(const Sound&) override {}
};

std::vector<Sound> Released(const SoundStubs& stubs) {
	std::vector<Sound> released;
	for (const SoundStubs::PlayingOut& p : stubs.PlayingOutSounds())
		if (p.why == SoundStubs::PlayingOut::Why::Released) released.push_back(p.sound);
	return released;
}

bool Has(const std::vector<uint32_t>& handles, uint32_t handle) {
	return std::find(handles.begin(), handles.end(), handle) != handles.end();
}

int g_actorObject;
void* const kActor = &g_actorObject;
const SoundArgs kLoop{kActor, 5, 2, 2, -2, 0};      // Alisa's chainsaw stance: category 5, priority -2, no length
const SoundArgs kEndless{kActor, 5, 6, 0, 0, 0};    // a sound with no known length, priority 0
const SoundArgs kShort{kActor, 5, 7, 1, 0, 0};      // lasts 100 frames

// One frame of the sim: its Plays and Stops, then the Sync after it. Returns the stub handle of the last Play.
struct Sim {
	FakeActor actor;
	SoundStubs sounds{actor};
	int frame = 0;
	uint32_t play(const SoundArgs& args, size_t capacity) {
		const SoundStubs::Frame scope(sounds);
		return sounds.Play(args, capacity, ++frame, false).handle;
	}
	void stop(uint32_t handle) {
		const SoundStubs::Frame scope(sounds);
		sounds.Stop(kActor, handle);
	}
	Sim() { actor.lengths = {0, 100}; }
};

void RematchesRetireOldLoopsWithoutReusingHandles() {
	Sim sim;
	sim.play({kActor, 0, 0, 0, 0, 0}, 1);
	sim.sounds.Sync();
	const auto music = sim.sounds.RealSounds().front().handle;
	auto previous = sim.play(kLoop, 1);
	sim.sounds.Sync();
	for (int game = 1; game <= 6; ++game) {
		const auto loop = sim.sounds.RealSounds().back().handle;
		sim.sounds.RestartGame();
		const auto next = sim.play(kLoop, 1);
		CHECK(next && next != previous);
		sim.stop(previous);
		CHECK(!Has(sim.actor.stops, loop)); // no real call during simulation
		sim.sounds.Sync();
		CHECK(Has(sim.actor.stops, loop) && !Has(sim.actor.stops, music));
		CHECK_EQ(sim.sounds.RealSounds().size(), size_t{2});
		CHECK_EQ(sim.sounds.RealSounds().back().stub, next);
		previous = next;
	}
}

void TheRuleIsOnePriorityBelowZero() {
	static_assert(HoldsItsPlayer(SoundArgs{nullptr, 5, 2, 2, -2, 0}));
	static_assert(HoldsItsPlayer(SoundArgs{nullptr, 5, 2, 2, -1, 0}));
	static_assert(!HoldsItsPlayer(SoundArgs{nullptr, 5, 2, 2, 0, 0}));
	static_assert(!HoldsItsPlayer(SoundArgs{nullptr, 5, 2, 2, 3, 0}));
}

// The loop is the oldest stub of its category but the Actor never takes its player: the oldest hit is pushed out instead,
// and the game's later Stop of the loop reaches its real sound.
void ALoopThatHoldsItsPlayerIsNeverPushedOut() {
	Sim sim;
	const uint32_t loop = sim.play(kLoop, 4);
	sim.sounds.Sync();
	const uint32_t loopReal = sim.sounds.RealSounds().at(0).handle;
	uint32_t hits[4] = {};
	for (int i = 0; i < 4; ++i) {
		SoundArgs hit = kEndless;
		hit.b = 10 + i;
		hits[i] = sim.play(hit, 4);
		sim.sounds.Sync();
	}
	CHECK(IsStubHandle(loop));
	CHECK_EQ(sim.sounds.Tally().pushedOut, 1u);
	const auto& playing = sim.sounds.State().playing;
	CHECK_EQ(playing.size(), size_t{4});
	CHECK(std::any_of(playing.begin(), playing.end(), [&](const Sound& s) { return s.handle == loop; }));
	CHECK(std::none_of(playing.begin(), playing.end(), [&](const Sound& s) { return s.handle == hits[0]; })); // the oldest hit went
	CHECK(sim.actor.stops.empty());
	CHECK_EQ(sim.sounds.Playing(kActor, loop).value_or(-1), 0); // outside a frame a stub reads as ended
	{
		const SoundStubs::Frame scope(sim.sounds);
		CHECK_EQ(sim.sounds.Playing(kActor, loop).value_or(-1), 1);
	}
	sim.stop(loop);
	sim.sounds.Sync();
	CHECK((sim.actor.stops == std::vector<uint32_t>{loopReal}));
}

// A category whose players are all held fails the new Play as the Actor's own does, and keeps the loop.
void AFullCategoryOfHeldPlayersRefusesTheNextPlay() {
	Sim sim;
	const uint32_t loop = sim.play(kLoop, 1);
	sim.sounds.Sync();
	{
		const SoundStubs::Frame scope(sim.sounds);
		const SoundStubs::Played refused = sim.sounds.Play(kEndless, 1, 2, false);
		CHECK_EQ(refused.handle, 0u);
		CHECK(refused.how == SoundStubs::How::Stub);
		// Another category of the same actor has its own players.
		CHECK(IsStubHandle(sim.sounds.Play({kActor, 6, 1, 0, 0, 0}, 1, 2, false).handle));
	}
	sim.sounds.Sync();
	CHECK_EQ(sim.sounds.Tally().pushedOut, 0u);
	CHECK_EQ(sim.sounds.Tally().stubs, 2u);   // the loop and the other category's sound, not the refused one
	CHECK_EQ(sim.actor.plays.size(), size_t{2});
	CHECK(std::any_of(sim.sounds.State().playing.begin(), sim.sounds.State().playing.end(), [&](const Sound& s) { return s.handle == loop; }));
	CHECK(sim.actor.stops.empty());
	// A refused Play takes no serial.
	CHECK_EQ(sim.sounds.State().serials[5], uint16_t{1});
}

// A sound pushed out by a later one plays out; the game's Stop of its handle, in a later frame or in the frame that pushed
// it, still stops that real sound.
void AStopOfAPushedOutStubStopsItsReleasedSound() {
	Sim sim;
	const uint32_t first = sim.play(kEndless, 1);
	sim.sounds.Sync();
	const uint32_t firstReal = sim.sounds.RealSounds().at(0).handle;
	sim.play(kShort, 1);   // pushes the first out
	sim.sounds.Sync();
	CHECK(sim.actor.stops.empty());
	CHECK_EQ(Released(sim.sounds).size(), size_t{1});
	sim.stop(first);
	sim.sounds.Sync();
	CHECK((sim.actor.stops == std::vector<uint32_t>{firstReal}));
	CHECK(Released(sim.sounds).empty());
	CHECK_EQ(sim.sounds.Tally().stopped, 1u);
	// Stopped once: the same stop again, and a stop of a handle nothing ever had, change nothing.
	sim.stop(first);
	sim.stop(5u | 0xFF00u | 99u << 16);
	sim.sounds.Sync();
	CHECK_EQ(sim.actor.stops.size(), size_t{1});
}

void AStopInTheFrameThatPushedAStubOutStopsItsRealSound() {
	Sim sim;
	const uint32_t first = sim.play(kEndless, 1);
	sim.sounds.Sync();
	const uint32_t firstReal = sim.sounds.RealSounds().at(0).handle;
	{
		const SoundStubs::Frame scope(sim.sounds);
		sim.sounds.Play(kShort, 1, 2, false);   // pushes the first out
		sim.sounds.Stop(kActor, first);          // the game stops it in the same frame
	}
	sim.sounds.Sync();
	CHECK((sim.actor.stops == std::vector<uint32_t>{firstReal}));
	CHECK(Released(sim.sounds).empty());
	CHECK_EQ(sim.sounds.RealSounds().size(), size_t{1});   // the pushing sound plays
}

// A rollback to before the push-out brings the stub back, and its replay stops it: the released real sound it followed is
// the one stopped.
void ARollbackThatStopsAReleasedSoundsStubStopsIt() {
	Sim sim;
	const uint32_t first = sim.play(kEndless, 1);
	sim.sounds.Sync();
	const uint32_t firstReal = sim.sounds.RealSounds().at(0).handle;
	const SoundStubState before = sim.sounds.State();
	sim.play(kShort, 1);   // pushes the first out; Sync releases its real sound
	sim.sounds.Sync();
	CHECK_EQ(Released(sim.sounds).size(), size_t{1});
	sim.sounds.Restore(before);
	sim.stop(first);   // the replay stops it
	sim.sounds.Sync();
	CHECK(Has(sim.actor.stops, firstReal));
	CHECK(Released(sim.sounds).empty());
}

// An endless real sound that was pushed out is not dropped from the released list when many more releases follow.
// Returns the real handle of the endless one (the released sounds that end by themselves are the 39 after it).
uint32_t AnEndlessReleaseBehindManyEndingOnes(Sim& sim) {
	sim.play(kEndless, 1);
	sim.sounds.Sync();
	const uint32_t endlessReal = sim.sounds.RealSounds().at(0).handle;
	for (int i = 0; i < 40; ++i) {
		sim.play(kShort, 1);   // each pushes out the one before it
		sim.sounds.Sync();
	}
	return endlessReal;
}

void AnEndlessReleasedSoundIsNeverLetGo() {
	Sim sim;
	const uint32_t endlessReal = AnEndlessReleaseBehindManyEndingOnes(sim);
	CHECK(sim.actor.stops.empty());
	const std::vector<Sound> released = Released(sim.sounds);
	CHECK_EQ(released.size(), size_t{33});   // the newest 32 that end by themselves, and the endless one
	CHECK(std::any_of(released.begin(), released.end(), [&](const Sound& s) { return s.handle == endlessReal; }));
	// A round start's category cut reaches it.
	{
		const SoundStubs::Frame scope(sim.sounds);
		CHECK(sim.sounds.StopCategories(kActor, 5, 9));
	}
	sim.sounds.Sync();
	CHECK(Has(sim.actor.stops, endlessReal));
	CHECK(Released(sim.sounds).empty());
}

void EndingTheNetplayStopsAnEndlessReleasedSound() {
	Sim sim;
	const uint32_t endlessReal = AnEndlessReleaseBehindManyEndingOnes(sim);
	CHECK(sim.actor.stops.empty());
	sim.sounds.EndNetplay();
	// The playing sound that follows a stub and the endless one; the released that end by themselves play out.
	CHECK_EQ(sim.actor.stops.size(), size_t{2});
	CHECK(Has(sim.actor.stops, endlessReal));
	CHECK(sim.sounds.PlayingOutSounds().empty());
}

// Past kEndlessKept (16) the oldest endless released sound is stopped, as the Actor would steal its player: the list of
// sounds that never end stays bounded.
void TheOldestEndlessReleasedPastTheCapIsStopped() {
	Sim sim;
	std::vector<uint32_t> reals;
	for (int i = 0; i < 18; ++i) {
		sim.play(kEndless, 1); // each pushes out the one before it
		sim.sounds.Sync();
		reals.push_back(sim.sounds.RealSounds().at(0).handle);
	}
	// 17 released (every one but the newest, which still follows its stub): the oldest went over the cap.
	CHECK((sim.actor.stops == std::vector<uint32_t>{reals[0]}));
	CHECK_EQ(Released(sim.sounds).size(), size_t{16});
}

// Two consecutive corrections can first erase a sound and then place it a frame later. The replay still names
// the same event, unless it changed the cue or the original sound has already been stopped.
void ACorrectedPlayKeepsOnlyItsOwnLiveSound() {
	for (const bool sameCue : {true, false}) {
		Sim sim;
		const auto before = sim.sounds.State();
		const auto stub = sim.play(kShort, 4);
		sim.sounds.Sync();
		const auto first = sim.sounds.RealSounds().front().handle;
		sim.sounds.Restore(before);
		sim.sounds.Sync();
		CHECK_EQ(sim.sounds.PlayingOutSounds().size(), size_t{1});
		sim.sounds.Restore(before);
		CHECK_EQ(sim.play(sameCue ? kShort : kEndless, 4), stub);
		sim.sounds.Sync();
		CHECK_EQ(sim.sounds.RealSounds().size(), size_t{1});
		const auto& live = sim.sounds.RealSounds().front();
		CHECK_EQ(live.frame, 2);
		CHECK_EQ(live.handle == first, sameCue);
		CHECK_EQ(sim.actor.plays.size(), sameCue ? size_t{1} : size_t{2});
		for (int i = 0; i < SoundStubs::kParkedSyncs; ++i) sim.sounds.Sync();
		CHECK_EQ(Has(sim.actor.stops, first), !sameCue);
	}
}

} // namespace

int main() {
	RematchesRetireOldLoopsWithoutReusingHandles();
	ACorrectedPlayKeepsOnlyItsOwnLiveSound();
	TheRuleIsOnePriorityBelowZero();
	ALoopThatHoldsItsPlayerIsNeverPushedOut();
	AFullCategoryOfHeldPlayersRefusesTheNextPlay();
	AStopOfAPushedOutStubStopsItsReleasedSound();
	AStopInTheFrameThatPushedAStubOutStopsItsRealSound();
	ARollbackThatStopsAReleasedSoundsStubStopsIt();
	AnEndlessReleasedSoundIsNeverLetGo();
	EndingTheNetplayStopsAnEndlessReleasedSound();
	TheOldestEndlessReleasedPastTheCapIsStopped();
	return 0;
}
