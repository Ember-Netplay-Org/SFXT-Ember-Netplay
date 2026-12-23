#include "battle/GameBattle.hxx"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

#include <ggponet.h>

#include "game/VersusRematch.hxx"
#include "game/battle/RollbackWindow.hxx"
#include "game/battle/TeamGauge.hxx"
#include "game/battle/FloorPlacement.hxx"

#include "netplay/SyncTester.hxx"

// The game side's window agrees with the session's: GGPO's prediction limit and the synctest's deepest check.
static_assert(sfxt::game::kMaxRollbackFrames == GGPO_MAX_PREDICTION_FRAMES);
static_assert(sfxt::game::kMaxRollbackFrames == sfxt::netplay::SyncTester::kMaxDistance);
static_assert(sfxt::netplay::PromptGates::kFramesPastReach > sfxt::game::kRollbackReach,
	"a replayed gate's gate before it is kept");

namespace sfxt::battle {
namespace {

using namespace sfxt::game;

// The graft's typed refusals as the battle's own; called only on a refusal (Ok and Restored are not failures).
GameFailure FailureOf(RingStatus status) {
	switch (status) {
	case RingStatus::NoDirectors: return GameFailure::NoDirectorRings;
	case RingStatus::Uninitialised: return GameFailure::RingUninitialised;
	case RingStatus::TooShallow: return GameFailure::RingTooShallow;
	case RingStatus::Ok: break;
	}
	assert(!"FailureOf: the rings are fine");
	return GameFailure::RingTooShallow;
}

GameFailure FailureOf(FlowRestore restore) {
	switch (restore) {
	case FlowRestore::NotSaved: return GameFailure::NotSaved;
	case FlowRestore::NotAFightFrame: return GameFailure::NotAFightFrame;
	case FlowRestore::NoFightScene: return GameFailure::NoFightScene;
	case FlowRestore::SwitchFailed: return GameFailure::SceneSwitchFailed;
	case FlowRestore::Restored: break;
	}
	assert(!"FailureOf: the flow restored");
	return GameFailure::SceneSwitchFailed;
}

SimPass PassOf(netplay::FramePass pass) {
	switch (pass) {
	case netplay::FramePass::Live: return SimPass::Live;
	case netplay::FramePass::Resim: return SimPass::Resim;
	case netplay::FramePass::Check: return SimPass::Check;
	}
	return SimPass::Live;
}

// R19's seed base for the battle's end line (BattlePatches reads it at MatchStart; VersusLaunch writes it).
std::string SeedBaseText(std::optional<std::uint32_t> base) {
	if (!base) return "not read";
	char text[12];
	std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(*base));
	return text;
}

} // namespace

const char* Name(BattleStep step) {
	static constexpr const char* kNames[] = {
		"mementos", "rings", "extras", "flow", "stream", "sound", "effects", "effects books", "effects links",
		"effects traces", "effects pools", "hold", "flow before", "effects before",
		"restore mementos",
		"restore extras", "restore flow", "restore stream", "restore sound", "restore effects", "update", "hash",
		"after frame"};
	static_assert(std::size(kNames) == static_cast<std::size_t>(BattleStep::AfterFrame) + 1);
	return kNames[static_cast<std::size_t>(step)];
}

const char* Describe(GameFailure failure) {
	switch (failure) {
	case GameFailure::NotBound: return "no battle is bound";
	case GameFailure::ReplayUnavailable: return "the native replay track is unavailable";
	case GameFailure::BadSlot: return "a save slot the session never prepared";
	case GameFailure::NoDirectorRings: return "the battle has no director whose memento ring is known";
	case GameFailure::RingUninitialised: return "a director's memento ring was not made by the record";
	case GameFailure::RingTooShallow: return "a director's memento ring is too shallow for GGPO's rollbacks";
	case GameFailure::ExtrasTooMany: return "the gap list did not fit its save slot";
	case GameFailure::NotSaved: return "a load of a slot that holds no save";
	case GameFailure::RingLostFrame: return "a memento ring no longer holds the frame (a round restarted since)";
	case GameFailure::NotAFightFrame: return "a load of a frame saved outside the Fight scene";
	case GameFailure::NoFightScene: return "out of Fight with no Fight request to switch back with";
	case GameFailure::SceneSwitchFailed: return "the scene machine did not return to Fight";
	case GameFailure::ExtrasNotSaved: return "the gap list's slot holds no complete save";
	case GameFailure::RequestOnHeap: return "the scene request differs from the save and is a heap string, which a restore cannot put back";
	}
	return "";
}

// One step of a save, a load or a frame, its time to the clock.
class GameBattle::Timed {
public:
	Timed(const GameBattle& game, BattleStep step) : clock_(game.clock_), step_(step) {
		if (clock_) start_ = std::chrono::steady_clock::now();
	}
	~Timed() {
		if (clock_) clock_->Timed(step_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count());
	}
	Timed(const Timed&) = delete;
	Timed& operator=(const Timed&) = delete;

private:
	StepClock* clock_;
	BattleStep step_;
	std::chrono::steady_clock::time_point start_{};
};

GameBattle::GameBattle(const BattleAddresses& a, GameModules modules, netplay::LogSink log, const void* image)
	: addresses_(&a), modules_(modules), log_(std::move(log)), image_(image), extras_(modules.engine), flow_(modules.engine),
	  sim_(a, modules.pads, modules.sound, modules.effects, image), hash_(a), images_(hash_, image), checkpointImages_(hash_, image) {}

GameBattle::~GameBattle() {
	Unbind();
}

void GameBattle::AssertGameThread() const {
	assert(thread_ == std::this_thread::get_id() && "GameBattle: the game thread only");
}

bool GameBattle::Bind(void* system, std::uint32_t seed, std::string* why) {
	Unbind();
	lastUpdate_ = 0; // a hold before this battle's first update must not answer the last battle's result
	thread_ = std::this_thread::get_id();
	const BattleSystem s(system, *addresses_, image_);
	auto refuse = [&](const char* reason) {
		extras_.Unbind();
		flow_.Unbind();
		if (why) *why = reason;
		netplay::Logf(log_, "game: netplay refused for this battle: %s", reason);
		return false;
	};
	if (const ExtrasBind bound = extras_.Bind(s, kMaxSlots); bound != ExtrasBind::Bound) return refuse(game::Describe(bound));
	if (const FlowBind bound = flow_.Bind(s, kMaxSlots); bound != FlowBind::Bound) return refuse(game::Describe(bound));
	system_ = system;
	slots_ = {};
	anchors_ = {};
	ConfigureLineup(game::Lineup::Singles);
	held_ = 0;
	lastRestorable_ = -game::kRollbackReach - 1;
	fought_ = ringsChecked_ = false;
	failure_.reset();
	counts_ = {};
	games_.Begin(ReadTeamResults(extras_.TimeState()));
	sim_.StartBattle(seed);
	modules_.sound.BeginBattle();
	modules_.hud.BeginBattle();
	if (const std::optional<EffectsOff> off = modules_.effects.BeginBattle(seed))
		netplay::Logf(log_, "effects: no pool snapshot (%s): the battle runs with the game's own effect tick", game::Describe(*off));
	modules_.patches.BeginNetplayBattle();
	netplay::Logf(log_, "game: battle bound, seed %08x", static_cast<unsigned>(seed));
	return true;
}

void GameBattle::Unbind() {
	if (!system_) return;
	replay_.reset();
	const PatchesReport patches = modules_.patches.EndNetplayBattle();
	const EffectsReport effects = modules_.effects.EndBattle();
	modules_.hud.EndBattle();
	modules_.sound.EndBattle();
	netplay::Logf(log_,
	              "game: battle over: %u saves, %u loads, %u frames; owners gone %u, live words kept %u, seeds moved %u; "
	              "camera patch %s, items zeroed %u, save %s, seed base %s; checkpoint saves up to %zu KiB",
	              counts_.saves, counts_.loads, counts_.frames, counts_.ownersGone, counts_.liveWordsKept, counts_.seedsMoved,
	              patches.cameraPatched ? "on" : "off", patches.itemsZeroed, patches.saveHeld ? "held" : "not held",
	              SeedBaseText(patches.seedBase).c_str(), (checkpointImages_.Largest() + 1023) / 1024);
	netplay::Logf(log_, "%s", effects.Line().c_str());
	netplay::Logf(log_, "%s", effects.VisualsLine().c_str());
	extras_.Unbind();
	flow_.Unbind();
	system_ = nullptr;
	slotCount_ = 0;
}

std::uint16_t GameBattle::ReadLocalPad(int slot) {
	return system_ ? modules_.pads.ReadLocal(extras_.InputDetail(), slot) : 0;
}

void GameBattle::WatchReplay(std::span<const netplay::FrameRecord> frames) {
	replay_.emplace(modules_.engine.ReplayRecorder(), frames, directorSlots_);
}

void GameBattle::NoteScore(int frame) {
	if (replay_) games_.SavedReplay(frame, game::ReadReplayScore(extras_.TimeState()));
	else games_.Saved(frame, ReadTeamResults(extras_.TimeState()));
}

static_assert(sizeof(SlotPads::pad) == netplay::kMaxMachines * sizeof(std::uint16_t), "a director slot for every playing machine");

SlotPads GameBattle::PadsFor(const netplay::FrameInputs& inputs) const {
	return SlotPads{SlotPadsOf(inputs, directorSlots_)};
}

std::optional<int> GameBattle::Round() const {
	if (replay_) return 1 + game::ReadReplayScore(extras_.TimeState()).rounds;
	return games_.Round(ReadTeamResults(extras_.TimeState()));
}

std::optional<GameEvent> GameBattle::TakeConfirmedEvent(int lastConfirmedInput) {
	const std::optional<GameEvent> event = games_.TakeConfirmed(lastConfirmedInput);
	if (const BattleResult* result = event ? std::get_if<BattleResult>(&*event) : nullptr) {
		modules_.patches.ResultFinal();
		netplay::Logf(log_, "game: result final at frame %d (confirmed input %d): winner side %d, rounds %d-%d", result->stateFrame,
		              lastConfirmedInput, result->winnerSide, result->roundsWon[0], result->roundsWon[1]);
	}
	return event;
}

std::string_view GameBattle::BuildId() const {
	return "sfxt-ember-battle-1";
}

bool GameBattle::Fail(GameFailure failure) {
	if (!failure_) {
		failure_ = failure;
		netplay::Logf(log_, "game: the battle's state cannot follow GGPO: %s", Describe(failure));
	}
	return false;
}

GameBattle::Slot* GameBattle::SlotAt(int slot) {
	return slot >= 0 && slot < slotCount_ ? &slots_[static_cast<std::size_t>(slot)] : nullptr;
}

bool GameBattle::PrepareSlots(int slots, std::string* why) {
	if (!system_ || slots < 1 || slots > kMaxSlots || !modules_.sound.PrepareSlots(slots)) {
		if (why) *why = !system_ ? Describe(GameFailure::NotBound) : "more save slots than the battle keeps (kMaxSlots)";
		return false;
	}
	slotCount_ = slots;
	images_.Prepare(slots);
	checkpointImages_.Prepare();
	return true;
}

void GameBattle::ReleaseSlots() {
	checkpointImages_.Release();
}

// One step of a save, a load or a frame, timed.
template <class F> decltype(auto) GameBattle::Step(BattleStep step, F&& run) {
	const Timed timed(*this, step);
	return run();
}

bool GameBattle::Save(int slotIndex, int frame) {
	if (failure_) return false;
	AssertGameThread();
	if (!system_) return Fail(GameFailure::NotBound);
	Slot* slot = SlotAt(slotIndex);
	if (!slot) return Fail(GameFailure::BadSlot);
	using S = BattleStep;
	slot->saved = false;
	const BattleSystem s = View();
	slot->key = Step(S::Mementos, [&] { return RecordMementos(s, static_cast<std::uint32_t>(frame)); });
	modules_.hud.Saved(frame);
	if (!ringsChecked_) {
		const RingCheck rings = Step(S::Rings, [&] { return CheckMementoRings(s); });
		if (rings.status != RingStatus::Ok) return Fail(FailureOf(rings.status));
		ringsChecked_ = true;
	}
	if (Step(S::Extras, [&] { return extras_.Save(slotIndex, s); }) != ExtrasSave::Saved) return Fail(GameFailure::ExtrasTooMany);
	Step(S::Flow, [&] { flow_.Save(slotIndex); });
	slot->stream = Step(S::Stream, [&] { return sim_.Stream(); });
	Step(S::Sound, [&] { modules_.sound.Save(slotIndex); });
	game::BattleEffects::SaveTimes parts;
	NoteEffects(Step(S::Effects, [&] { return modules_.effects.Save(slot->key, s, clock_ ? &parts : nullptr); }));
	if (clock_) {
		clock_->Timed(S::EffectsBooks, parts.books);
		clock_->Timed(S::EffectsLinks, parts.links);
		clock_->Timed(S::EffectsTraces, parts.traces);
		clock_->Timed(S::EffectsPools, parts.pools);
	}
	slot->frame = held_ = frame;
	slot->fight = Loadable();
	slot->replayRound = replay_ && slot->fight ? replay_->PlayingRound() : -1;
	slot->clean = false;
	slot->saved = true;
	NoteScore(frame);
	++counts_.saves;
	if (watch_) watch_->Saved(slotIndex, frame);
	return true;
}

// An exact practice point and a rolling seek point have identical safety
// requirements: never revive VFX handles past their rollback lifetime.
bool GameBattle::SaveReplayPoint(int slot, int frame) {
	if (!Save(slot, frame)) return false;
	slots_[static_cast<std::size_t>(slot)].clean = true;
	netplay::Logf(log_, "replay: kept fight state %d", frame);
	return true;
}

bool GameBattle::CaptureReplay(int frame, bool followingFile) {
	if (failure_) return false;
	AssertGameThread();
	if (!system_) return Fail(GameFailure::NotBound);
	if (slotCount_ < 2) return Fail(GameFailure::BadSlot);
	if (followingFile && frame >= anchors_.due && !InputsIgnored() && game::BattleEffects::EmptyForReplay(View())) {
		if (!SaveReplayPoint(anchors_.next, frame)) return false;
		anchors_.Kept(anchors_.next, frame, slotCount_ - 1); // last slot reserved for practice
	} else if (followingFile) NoteScore(frame);
	return true;
}

std::optional<int> GameBattle::RestoreReplay(int target) {
	if (failure_ || !system_ || target < 0 || target >= held_) return std::nullopt;
	AssertGameThread();
	int best = -1, newest = -1;
	int lostHud = 0, lostState = 0;
	for (int i = 0; i < slotCount_; ++i) {
		const Slot& slot = slots_[static_cast<std::size_t>(i)];
		if (!slot.saved || !slot.fight || slot.frame > target || slot.frame <= newest) continue;
		if (replay_ && slot.replayRound < 0) continue;
		if (!slot.clean && held_ - slot.frame > game::kRollbackReach) continue;
		if (!modules_.hud.CanRewind(slot.frame, held_)) { ++lostHud; continue; }
		if (!MementosHold(View(), slot.key)) { ++lostState; continue; }
		best = i;
		newest = slot.frame;
	}
	if (best < 0) {
		netplay::Logf(log_, "replay: no safe save for %d from %d (expired HUD %d, expired battle %d)", target, held_, lostHud, lostState);
		return std::nullopt;
	}
	modules_.hud.CommitPending(View(), held_);
	if (!Load(best)) return std::nullopt;
	const Slot& restored = slots_[static_cast<std::size_t>(best)];
	if (replay_ && !replay_->Restored(restored.replayRound)) {
		Fail(GameFailure::ReplayUnavailable);
		return std::nullopt;
	}

	// The native cursor has moved. A clean anchor also starts new effects rings,
	// so only other self-contained anchors survive that kind of restore.
	const bool clean = restored.clean;
	for (Slot& slot : slots_)
		if (slot.frame > held_ || (clean && !slot.clean)) slot.saved = false;
	if (clean) anchors_.Kept(best, held_, slotCount_ - 1);
	else anchors_.due = held_ + 1;
	lastRestorable_ = held_;
	return held_;
}

bool GameBattle::Load(int slotIndex) {
	if (failure_) return false;
	AssertGameThread();
	if (!system_) return Fail(GameFailure::NotBound);
	const Slot* slot = SlotAt(slotIndex);
	if (!slot) return Fail(GameFailure::BadSlot);
	if (!slot->saved) return Fail(GameFailure::NotSaved);
	using S = BattleStep;
	const BattleSystem s = View();
	if (!Step(S::Hold, [&] { return MementosHold(s, slot->key); })) return Fail(GameFailure::RingLostFrame);
	if (const FlowRestore before = Step(S::FlowBefore, [&] { return flow_.BeforeRestore(slotIndex); }); before != FlowRestore::Restored)
		return Fail(FailureOf(before));
	if (!slot->clean) Step(S::EffectsBefore, [&] { return modules_.effects.BeforeRestore(static_cast<std::uint32_t>(slot->frame)); });
	const MementoRestore mementos = Step(S::RestoreMementos, [&] {
		const game::HudUndo::Rewind rewind(modules_.hud, slot->frame);
		return RestoreMementos(s, slot->key);
	});
	if (!mementos.soundActorSkipped && counts_.noSoundActor++ == 0)
		netplay::Logf(log_, "game: a restore met no sound Actor (one is expected in every battle)");
	const ExtrasRestore restored = Step(S::RestoreExtras, [&] { return extras_.Restore(slotIndex, s); });
	if (!restored.saved) return Fail(GameFailure::ExtrasNotSaved);
	counts_.ownersGone += static_cast<unsigned>(restored.ownersGone);
	counts_.liveWordsKept += static_cast<unsigned>(restored.liveWordsKept);
	counts_.seedsMoved += static_cast<unsigned>(restored.seedsMoved);
	if (!Step(S::RestoreFlow, [&] { return flow_.Restore(slotIndex); })) return Fail(GameFailure::RequestOnHeap);
	Step(S::RestoreStream, [&] { sim_.SetStream(slot->stream); });
	Step(S::RestoreSound, [&] { modules_.sound.Restore(slotIndex, slot->frame); });
	if (slot->clean) modules_.effects.RestartReplayEffects();
	else NoteEffects(Step(S::RestoreEffects, [&] { return modules_.effects.Restore(static_cast<std::uint32_t>(slot->frame)); }));
	sim_.Rewound();
	held_ = slot->frame;
	games_.Loaded(held_);
	++counts_.loads;
	return true;
}

void GameBattle::Advance(const netplay::BattleFrame& frame, netplay::FramePass pass) {
	if (failure_) return;
	AssertGameThread();
	if (!system_) return static_cast<void>(Fail(GameFailure::NotBound));
	if (watch_) watch_->Fed(frame.inputs);
	// The frame's decision (made from both machines' prompt words, or carried by a replay) decides the WIN before its
	// update runs: a Rematch both chose over the WIN posts the game's own Restart to the System now, so the MatchRestart
	// Request is this frame's (once per WIN, InPlaceGames::RestartDue).
	if (games_.RestartDue(held_, frame.decisions.rematch, frame.rematchChoices))
		RestartInPlace();
	const bool readsInputs = !InputsIgnored();
	// Run on the simulation clock, never the display clock. Replaying a
	// corrected pad must give Cross Assault exactly the same meter.
	if (gaugePolicy_ == GaugePolicy::Full && readsInputs) game::gauge::Fill(View());
	fought_ = fought_ || readsInputs;
	if (readsInputs) lastRestorable_ = held_;
	const bool rewindable = held_ - lastRestorable_ <= game::kRollbackReach;
	SimStep step{extras_.InputDetail(), held_, fought_, PadsFor(frame.inputs), PassOf(pass), rewindable};
	if (replay_) {
		// An active VFX cannot outlive the engine ring. In that case keep the
		// nearest clean point and play the short lead-in to the chosen frame.
		if (frame.practice && !replay_->Practicing() && readsInputs && game::BattleEffects::EmptyForReplay(View()) &&
		    !SaveReplayPoint(slotCount_ - 1, held_)) return;
		replay_->BeginFrame(held_, readsInputs, frame.practice ? std::optional{step.pads} : std::nullopt);
		step.replay = &*replay_;
	}
	game::BattleUpdate update(system_); // the game's own update, inside the detour's call or from GGPO's poll alike
	const game::DemoSkips::FrameScope demoSkips(modules_.demoSkips, frame.decisions.introSkip);
	lastUpdate_ = Step(BattleStep::Update, [&] { return sim_.Run(update, step); });
	if (SkippableScene() == netplay::Scene::Floor) game::floor_change::SettleFighters(View());
	if (replay_ && !replay_->Good()) return static_cast<void>(Fail(GameFailure::ReplayUnavailable));
	++held_;
	++counts_.frames;
	games_.Played(held_, flow_.Requested("MatchResultDemo") || flow_.Requested("MatchDrawDemo"));
}

void GameBattle::RestartInPlace() {
	if (!game::PostBattleRestart(system_, *addresses_)) {
		// The exe has no message vftable to make the post with. A hold that could never restart would leave the WIN up
		// forever, so the prompt closes and the game leaves as it did before a rematch existed.
		games_.RestartRefused();
		netplay::Logf(log_, "game: the game refused the Restart (objects.systemMessage absent): the WIN closes and the game leaves");
		return;
	}
	modules_.sound.RestartGame();
	games_.Restarted(held_, ReadTeamResults(extras_.TimeState()));
	netplay::Logf(log_, "game: rematch in place, the next game starts at frame %d", held_);
}

// R33/R34: GGPO steps from the battle's first frame; every frame but a running round of Fight ignores the players.
netplay::Scene GameBattle::SkippableScene() const {
	if (!system_ || flow_.InFight()) return netplay::Scene::None;
	if (flow_.Requested("IntroDemo")) return netplay::Scene::Intro;
	if (flow_.Requested("FloorChangeDemo")) return netplay::Scene::Floor;
	return netplay::Scene::None;
}

bool GameBattle::InputsIgnored() const {
	return !system_ || !(flow_.InFight() && flow_.RoundRunning());
}

// A Load of a frame outside the Fight scene is refused (FlowState: NotAFightFrame), every Fight frame restores.
bool GameBattle::Loadable() const {
	return system_ && flow_.InFight();
}

std::uint64_t GameBattle::HashSlot(int slotIndex, netplay::HashScope scope) const {
	// The synctest's scope: the parts that will name a difference are kept now, while the rings still hold the save.
	const bool local = scope == netplay::HashScope::Local;
	return HashSlotParts(slotIndex, scope, local ? &images_.Record(slotIndex, SavedStream(slotIndex)) : nullptr);
}

// The checkpoint's hash and its part sums (GameplayHash's parts, in its order) for a desync report to name what differs.
netplay::CheckpointHash GameBattle::HashCheckpoint(int slotIndex) const {
	static_assert(game::kMaxHashParts <= netplay::PartSums::kMax, "every part of the hash has a sum in a checkpoint");
	const Slot& slot = slots_.at(static_cast<std::size_t>(slotIndex));
	const HashedSave hashed = HashSave(slotIndex, netplay::HashScope::Peers, &checkpointImages_.Record(slot.frame, slot.stream));
	netplay::CheckpointHash checkpoint{hashed.value, {}};
	std::copy(hashed.Parts().begin(), hashed.Parts().end(), checkpoint.parts.sums.begin());
	checkpoint.parts.count = hashed.partCount;
	return checkpoint;
}

std::uint64_t GameBattle::HashSlotParts(int slotIndex, netplay::HashScope scope, HashPartSink* parts) const {
	return HashSave(slotIndex, scope, parts).value;
}

HashedSave GameBattle::HashSave(int slotIndex, netplay::HashScope scope, HashPartSink* parts) const {
	assert(slotIndex >= 0 && slotIndex < slotCount_ && slots_[static_cast<std::size_t>(slotIndex)].saved);
	const Slot& slot = slots_[static_cast<std::size_t>(slotIndex)];
	const SavedState saved{slot.key, extras_.Image(slotIndex), slot.stream};
	const Timed timed(*this, BattleStep::Hash);
	const HashScope ours = scope == netplay::HashScope::Local ? HashScope::Local : HashScope::Peers;
	return hash_.Hash(View(), saved, ours, parts);
}

// After each outer frame (never per replayed frame, the SF4 rule): the real sounds follow the stubs, and what the battle
// met for the first time is said once.
void GameBattle::AfterFrame() {
	if (!system_ || failure_) return;
	Step(BattleStep::AfterFrame, [&] { modules_.sound.Sync(); });
	while (const std::optional<game::StageEffect> stage = modules_.effects.TakeStageEffect())
		netplay::Logf(log_, "effects: a stage effect was %s in the %s update of frame %u (the stage's own entries)",
		              stage->change == game::StageEffectChange::Made ? "made" : "freed", stage->replaying ? "replayed" : "live",
		              stage->frame);
	const std::span<const ClassGap> gaps = hash_.Gaps();
	for (; counts_.hashGapsLogged < gaps.size(); ++counts_.hashGapsLogged) {
		const ClassGap& gap = gaps[counts_.hashGapsLogged];
		netplay::Logf(log_, "hash: class %08x %s", static_cast<unsigned>(gap.vtable),
		              gap.gap == HashGap::NoMaskRow ? "has no mask row: hashed whole" : "records into an unknown ring: not hashed");
	}
}

const char* GameBattle::StateFailure() const {
	return failure_ ? Describe(*failure_) : nullptr;
}

void GameBattle::KeepImage(int slot, int tag) {
	images_.Keep(slot, tag);
}

std::string GameBattle::DescribeDifference(int tagA, int tagB) const {
	return images_.Describe(tagA, tagB);
}

// Effects are presentation: a frame they could not keep is counted, the first of each kind logged.
void GameBattle::NoteEffects(SaveResult result) {
	if (result == SaveResult::Saved || result == SaveResult::Disabled) return;
	if (counts_.effectsNotSaved++ == 0)
		netplay::Logf(log_, "effects: frame %d not saved: %s", held_, game::Describe(result));
}

void GameBattle::NoteEffects(RestoreResult result) {
	if (result == RestoreResult::Restored || result == RestoreResult::Disabled) return;
	if (counts_.effectsNotRestored++ == 0)
		netplay::Logf(log_, "effects: restore of frame %d left the pools live: %s", held_, game::Describe(result));
}

} // namespace sfxt::battle
