// BattleSound's own logic over a fake game (src/game/battle/BattleSound.hxx): the stubs saved and restored per slot, the
// sound of a taken-back frame, the K.O. call across a rollback, a late start, the voices of a build that has none, and the
// log lines the audio runs read. SoundStubs' own behaviour is tested in sound_stubs_test.cxx.

#include <map>
#include <string>
#include <vector>

#include "game/battle/BattleSound.hxx"
#include "game/battle/PresentationActors.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt::net::Sound;
using sfxt::net::SoundArgs;
using sfxt::net::SoundCallback;

namespace {

int g_actorObject;
constexpr void* kActor = &g_actorObject;

constexpr SoundCallbacks kCallbacks{0x100, 0x200, 0x300, 0x400}; // chain, voice tail, effect, tracked effect

// The Actor: real handles are category | index << 8 | serial << 16, every call is recorded.
class FakeGame final : public SoundGame {
public:
	struct Real {
		SoundArgs args;
		std::uint32_t handle;
		bool playing;
	};
	struct Start {
		std::uint32_t handle;
		int ms;
	};
	std::vector<Real> reals;
	std::vector<std::uint32_t> stops;
	std::vector<Start> starts;
	std::vector<Sound> follows;
	std::vector<std::uint32_t> chains;
	std::map<std::pair<int, int>, std::uint32_t> lengthMs; // by (sheet, cue)
	VoiceSim voices = VoiceSim::Absent;
	std::uint32_t serial = 0;

	std::uint32_t PlayReal(const SoundArgs& args) override {
		const std::uint32_t handle = static_cast<std::uint32_t>(args.category) | static_cast<std::uint32_t>(reals.size() & 0x7F) << 8 | ++serial << 16;
		reals.push_back({args, handle, true});
		return handle;
	}
	int StopReal(void*, std::uint32_t handle) override {
		stops.push_back(handle);
		Find(handle).playing = false;
		return 0;
	}
	bool PlayRefused(void*) const override { return false; }
	std::size_t Capacity(void*, int) const override { return 4; }
	bool IsPlaying(void*, std::uint32_t handle) const override {
		for (const Real& real : reals)
			if (real.handle == handle) return real.playing;
		return false;
	}
	bool SetStartMs(void*, std::uint32_t handle, int ms) override {
		starts.push_back({handle, ms});
		return true;
	}
	unsigned TakeStartMisses() override { return 0; }
	std::uint32_t CueLengthMs(int sheet, int cue) const override {
		const auto at = lengthMs.find({sheet, cue});
		return at == lengthMs.end() ? 0 : at->second;
	}
	FollowResult Follow(const Sound& real) override {
		if (!IsPlaying(nullptr, real.handle)) return FollowResult::Ended;
		follows.push_back(real);
		return FollowResult::Followed;
	}
	ChainStep RunVoiceChain(std::uint32_t voice) override {
		chains.push_back(voice);
		return {};
	}
	SoundCallbacks Callbacks() const override { return kCallbacks; }
	VoiceSim Voices() const override { return voices; }

	std::size_t Playing() const {
		std::size_t n = 0;
		for (const Real& real : reals) n += real.playing;
		return n;
	}

private:
	Real& Find(std::uint32_t handle) {
		for (Real& real : reals)
			if (real.handle == handle) return real;
		CHECK(false);
		return reals.front();
	}
};

// One simulated frame: the scope, BeginFrame, then what the game plays in it.
template <typename Plays>
void RunFrame(BattleSound& sound, int frame, Plays&& plays) {
	BattleSound::FrameScope scope(sound);
	sound.BeginFrame({frame, true});
	plays();
}
void RunFrame(BattleSound& sound, int frame) {
	RunFrame(sound, frame, [] {});
}

constexpr SoundArgs kGrunt{kActor, 5, 1, 2, 0, 0};
constexpr SoundArgs kHit{kActor, 6, 1, 3, 0, 0};
constexpr SoundArgs kKo{kActor, 3, 7, 1, 0, 0};

std::vector<std::string> g_lines;
void Capture(const char* line) {
	g_lines.emplace_back(line);
}
bool Logged(const std::string& part) {
	for (const std::string& line : g_lines)
		if (line.find(part) != std::string::npos) return true;
	return false;
}

void TheStubSetSurvivesASaveAndARestore() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	std::uint32_t first = 0, second = 0;
	RunFrame(sound, 1, [&] { first = sound.OnPlay(kGrunt); });
	CHECK(sfxt::net::IsStubHandle(first));
	sound.Save(1);
	RunFrame(sound, 2, [&] { second = sound.OnPlay(kHit); });
	sound.Save(2);
	{
		BattleSound::FrameScope scope(sound);
		CHECK_EQ(sound.OnPlaying(kActor, first).value(), 1);
		CHECK_EQ(sound.OnPlaying(kActor, second).value(), 1);
	}
	sound.Restore(1, 1);
	{
		BattleSound::FrameScope scope(sound);
		CHECK_EQ(sound.OnPlaying(kActor, first).value(), 1);
		CHECK_EQ(sound.OnPlaying(kActor, second).value(), 0); // the second frame was taken back
	}
	CHECK_EQ(sound.OnPlaying(kActor, first).value(), 0); // outside a frame a stub handle reads as an ended sound
	CHECK(game.reals.empty());                           // and nothing reached the Actor
	sound.Restore(2, 2);                                 // the second frame, saved after its play, comes back
	{
		BattleSound::FrameScope scope(sound);
		CHECK_EQ(sound.OnPlaying(kActor, second).value(), 1);
	}
}

void ASoundOfATakenBackFrameIsNotLeftPlaying() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 9, [&] { sound.OnPlay(kGrunt); });
	sound.Save(9);
	sound.Sync();
	CHECK_EQ(game.reals.size(), std::size_t{1}); // the real grunt started
	RunFrame(sound, 10, [&] { sound.OnPlay(kHit); }); // the prediction
	sound.Save(0);
	sound.Sync();
	CHECK_EQ(game.reals.size(), std::size_t{2});
	const std::uint32_t grunt = game.reals[0].handle, hit = game.reals[1].handle;
	sound.Restore(9, 9); // the true input arrived: no hit
	RunFrame(sound, 10);
	sound.Sync();
	CHECK(game.stops.empty()); // parked: a second rollback may still bring the hit back
	for (int i = 0; i < sfxt::net::SoundStubs::kParkedSyncs; ++i) sound.Sync();
	CHECK_EQ(game.stops.size(), std::size_t{1});
	CHECK_EQ(game.stops[0], hit);
	CHECK(game.IsPlaying(kActor, grunt));  // the sound both timelines share was neither cut nor played again
	CHECK(!game.IsPlaying(kActor, hit));
	CHECK_EQ(game.reals.size(), std::size_t{2});
}

void TheSameKoCallAcrossARollbackIsHeardOnce() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 20);
	const std::uint32_t first = sound.OnPlay(kKo); // the scene flow's call, outside the frames
	CHECK_EQ(game.reals.size(), std::size_t{1});
	sound.Restore(8, 18); // a rollback across the KO's frame
	RunFrame(sound, 19);
	RunFrame(sound, 20);
	CHECK_EQ(sound.OnPlay(kKo), first); // the replay reaches the KO again: the first call's handle is the answer
	CHECK_EQ(game.reals.size(), std::size_t{1});
	sound.Restore(8, 18); // a second rollback across the same KO is answered the same way
	CHECK_EQ(sound.OnPlay(kKo), first);
	CHECK_EQ(game.reals.size(), std::size_t{1});
	game.reals[0].playing = false; // the call ended: a new one starts
	const std::uint32_t again = sound.OnPlay(kKo);
	CHECK(again != first);
	CHECK_EQ(game.reals.size(), std::size_t{2});
}

void ACallNoRollbackReachedIsTheGamesOwnWhenItComesAgain() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 20);
	sound.OnPlay(kKo);
	sound.OnPlay(kKo); // the result screen calls one cue twice in a frame
	CHECK_EQ(game.reals.size(), std::size_t{2});
	sound.Restore(8, 25); // a rollback to a later frame did not undo it
	sound.OnPlay(kKo);
	CHECK_EQ(game.reals.size(), std::size_t{3});
}

void ACallBeforeTheFirstFightIsNotKept() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	{
		BattleSound::FrameScope scope(sound);
		sound.BeginFrame({4, false}); // the intro: the frame is a count, not a GGPO frame
	}
	sound.OnPlay(kKo);
	sound.Restore(8, 0);
	sound.OnPlay(kKo);
	CHECK_EQ(game.reals.size(), std::size_t{2});
}

void ASoundFoundLateStartsThatFarIntoItsCue() {
	FakeGame game;
	game.lengthMs[{2, 3}] = 1000;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	const SoundArgs held{kActor, 4, 2, 3, 0, 0}, loud{kActor, 0, 2, 3, 0, 0};
	RunFrame(sound, 1, [&] {
		sound.OnPlay(held);
		sound.OnPlay(loud);
	});
	RunFrame(sound, 2);
	RunFrame(sound, 3);
	RunFrame(sound, 4);
	sound.Sync(0); // frame 1 is not confirmed yet: nothing starts
	CHECK(game.reals.empty());
	sound.Sync(100); // now it is, 3 simulated frames after the play
	CHECK_EQ(game.reals.size(), std::size_t{2});
	auto lateStart = [&](std::size_t real) {
		int ms = 0;
		for (const FakeGame::Start& start : game.starts)
			if (start.handle == game.reals[real].handle && start.ms) ms = start.ms;
		return ms;
	};
	CHECK_EQ(lateStart(0), 50);  // 3 frames at 60 per second
	CHECK_EQ(lateStart(1), 0);   // category 0 starts from its beginning (the Actor starts that category's players itself)
	CHECK_EQ(sound.Tally().startedLate, 1u);
}

void ACallbackIsKeptOnlyWhenSyncMayRunIt() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 1, [&] {
		const std::uint32_t chain = sound.OnPlay({kActor, 10, 1, 1, 0, 0}), effect = sound.OnPlay({kActor, 6, 1, 2, 0, 0}),
		                    other = sound.OnPlay({kActor, 7, 1, 3, 0, 0});
		CHECK(sound.OnSetCallback(kActor, chain, SoundCallback{kCallbacks.voiceChain, 0xBEEF}));
		CHECK(sound.OnSetCallback(kActor, effect, SoundCallback{kCallbacks.effect, 0xFEED}));
		CHECK(sound.OnSetCallback(kActor, other, SoundCallback{0x999, 0x1}));
		CHECK(!sound.OnSetCallback(kActor, 0x00010003, SoundCallback{kCallbacks.effect, 1})); // a real handle: the Actor's own
	});
	sound.Sync();
	std::map<std::uint32_t, std::uint32_t> objectByCallback;
	for (const Sound& followed : game.follows) objectByCallback[followed.callback.fn] = followed.callback.object;
	CHECK_EQ(game.follows.size(), std::size_t{2});
	CHECK_EQ(objectByCallback[kCallbacks.voice], 0xBEEFu); // the voice chain is cut to its tail
	CHECK_EQ(objectByCallback[kCallbacks.effect], 0xFEEDu);
}

void AVoiceStubNeverEndsOnABuildWithoutTheVoices() {
	FakeGame game; // Absent: no cue sheets, the lengths read 0
	CHECK(game.voices == VoiceSim::Absent);
	BattleSound sound(game);
	CHECK(sound.Voices() == VoiceSim::Absent);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	std::uint32_t voice = 0;
	RunFrame(sound, 1, [&] {
		voice = sound.OnPlay({kActor, 10, 9, 0, 0, 0});
		sound.OnSetCallback(kActor, voice, SoundCallback{kCallbacks.voiceChain, 0xBEEF});
	});
	for (int frame = 2; frame < 2000; ++frame) RunFrame(sound, frame);
	BattleSound::FrameScope scope(sound);
	CHECK_EQ(sound.OnPlaying(kActor, voice).value(), 1);
	CHECK(game.chains.empty());
	CHECK_EQ(sound.Tally().ended, 0u);
}

void AVoiceStubEndsOnItsLengthAndRunsItsChainInTheSim() {
	FakeGame game;
	game.voices = VoiceSim::Patched;
	game.lengthMs[{9, 0}] = 100; // 6 frames
	BattleSound sound(game);
	CHECK(sound.Voices() == VoiceSim::Patched);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	std::uint32_t voice = 0;
	RunFrame(sound, 1, [&] {
		voice = sound.OnPlay({kActor, 10, 9, 0, 0, 0});
		sound.OnSetCallback(kActor, voice, SoundCallback{kCallbacks.voiceChain, 0xBEEF});
	});
	for (int frame = 2; frame <= 6; ++frame) RunFrame(sound, frame);
	{
		BattleSound::FrameScope scope(sound);
		CHECK_EQ(sound.OnPlaying(kActor, voice).value(), 1);
	}
	CHECK(game.chains.empty());
	RunFrame(sound, 7); // the tick its length ends on
	CHECK_EQ(game.chains.size(), std::size_t{1});
	CHECK_EQ(game.chains[0], 0xBEEFu);
	BattleSound::FrameScope scope(sound);
	CHECK_EQ(sound.OnPlaying(kActor, voice).value(), 0);
}

void ARoundStartStopsTheStubsOfItsCategories() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 1, [&] { sound.OnPlay(kHit); });
	sound.Sync();
	CHECK_EQ(game.Playing(), std::size_t{1});
	CHECK(!sound.OnStopCategories(kActor, 6, 7)); // outside a frame the Actor's own runs
	RunFrame(sound, 2, [&] { CHECK(sound.OnStopCategories(kActor, 6, 7)); });
	sound.Sync();
	CHECK_EQ(game.Playing(), std::size_t{0});
}

void TheEndOfTheBattleStopsWhatTheStubsStarted() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 1, [&] {
		sound.OnPlay(kGrunt);
		sound.OnPlay(kHit);
	});
	sound.Sync();
	CHECK_EQ(game.Playing(), std::size_t{2});
	sound.EndBattle();
	CHECK_EQ(game.Playing(), std::size_t{0});
	CHECK_EQ(sound.OnPlay(kHit), game.reals.back().handle); // the rest of the battle is local: the Actor's own
	CHECK_EQ(game.reals.size(), std::size_t{3});
}

void AGoneActorLeavesNoStubBehind() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	std::uint32_t grunt = 0;
	RunFrame(sound, 1, [&] { grunt = sound.OnPlay(kGrunt); });
	sound.Save(1);
	sound.OnActorGone(kActor);
	sound.Restore(1, 1); // the saved copy forgot it too
	BattleSound::FrameScope scope(sound);
	CHECK_EQ(sound.OnPlaying(kActor, grunt).value(), 0);
}

void ASlotThatDoesNotExistChangesNothing() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(!sound.PrepareSlots(0));
	sound.BeginBattle();
	std::uint32_t grunt = 0;
	RunFrame(sound, 1, [&] { grunt = sound.OnPlay(kGrunt); });
	sound.Save(0);
	sound.Restore(0, 1);
	CHECK(sound.PrepareSlots(3));
	sound.Save(3);
	sound.Restore(-1, 1);
	BattleSound::FrameScope scope(sound);
	CHECK_EQ(sound.OnPlaying(kActor, grunt).value(), 1);
}

void ANewBattleClearsTheSavedSlots() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(2));
	sound.BeginBattle();
	RunFrame(sound, 1, [&] { sound.OnPlay(kGrunt); });
	sound.Save(0);
	sound.BeginBattle(); // a new battle clears the slots
	std::uint32_t grunt = 0;
	RunFrame(sound, 1, [&] { grunt = sound.OnPlay(kHit); });
	sound.Restore(0, 1); // the earlier battle's slot is empty
	BattleSound::FrameScope scope(sound);
	CHECK_EQ(sound.OnPlaying(kActor, grunt).value(), 0);
}

// The stage's sounds (a live-only presentation actor's): real at once inside a simulated frame, taking no serial from the
// stubs, and a restore before them neither stops them nor plays them again.
void APresentationActorsSoundIsRealAndNoRestoreTakesItBack() {
	FakeGame game;
	BattleSound sound(game);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	sound.Save(1);
	std::uint32_t stage = 0, grunt = 0;
	RunFrame(sound, 1, [&] {
		const PresentationScope presentation;
		stage = sound.OnPlay(kKo);
	});
	CHECK(!sfxt::net::IsStubHandle(stage));
	CHECK_EQ(game.reals.size(), std::size_t{1});
	RunFrame(sound, 2, [&] { grunt = sound.OnPlay(kGrunt); });
	sound.Sync();
	sound.Restore(1, 1);
	std::uint32_t replayed = 0;
	RunFrame(sound, 1, [&] { replayed = sound.OnPlay(kGrunt); }); // the stage is skipped in the replay
	sound.Sync();
	CHECK_EQ(replayed, grunt); // the same stub serial as the first play: the stage's sound took none
	CHECK(game.IsPlaying(kActor, stage));
	CHECK(game.stops.empty());
}

void TheLogCarriesTheLinesTheAudioRunsRead() {
	FakeGame game;
	BattleSound sound(game);
	g_lines.clear();
	sound.SetLog(&Capture, true);
	CHECK(sound.PrepareSlots(10));
	sound.BeginBattle();
	RunFrame(sound, 1, [&] { sound.OnPlay(kGrunt); });
	sound.Sync();
	game.reals[0].playing = false;
	sound.Sync();
	sound.EndBattle();
	CHECK(Logged("sound: play stub actor"));
	CHECK(Logged("sound: play synced actor"));
	CHECK(Logged("follows stub"));
	CHECK(Logged("sound: netplay ended: 1 stub plays"));
	g_lines.clear();
	sound.SetLog(&Capture, false); // without the detail lines only the tally is written
	sound.BeginBattle();
	RunFrame(sound, 1, [&] { sound.OnPlay(kGrunt); });
	sound.Sync();
	sound.EndBattle();
	CHECK_EQ(g_lines.size(), std::size_t{1});
	CHECK(Logged("sound: netplay ended: 1 stub plays"));
}

} // namespace

int main() {
	TheStubSetSurvivesASaveAndARestore();
	ASoundOfATakenBackFrameIsNotLeftPlaying();
	TheSameKoCallAcrossARollbackIsHeardOnce();
	ACallNoRollbackReachedIsTheGamesOwnWhenItComesAgain();
	ACallBeforeTheFirstFightIsNotKept();
	ASoundFoundLateStartsThatFarIntoItsCue();
	ACallbackIsKeptOnlyWhenSyncMayRunIt();
	AVoiceStubNeverEndsOnABuildWithoutTheVoices();
	AVoiceStubEndsOnItsLengthAndRunsItsChainInTheSim();
	ARoundStartStopsTheStubsOfItsCategories();
	TheEndOfTheBattleStopsWhatTheStubsStarted();
	AGoneActorLeavesNoStubBehind();
	ASlotThatDoesNotExistChangesNothing();
	ANewBattleClearsTheSavedSlots();
	APresentationActorsSoundIsRealAndNoRestoreTakesItBack();
	TheLogCarriesTheLinesTheAudioRunsRead();
	std::puts("battle_sound_test: ok");
	return 0;
}
