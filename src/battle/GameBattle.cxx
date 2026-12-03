#include "battle/GameBattle.hxx"

#include <cassert>
#include <chrono>
#include <utility>

namespace sfxt::battle {
namespace {

using namespace sfxt::game;

GameFailure FailureOf(RingStatus status) {
	switch (status) {
	case RingStatus::NoDirectors: return GameFailure::NoDirectorRings;
	case RingStatus::Uninitialised: return GameFailure::RingUninitialised;
	default: return GameFailure::RingTooShallow;
	}
}

GameFailure FailureOf(FlowRestore restore) {
	switch (restore) {
	case FlowRestore::NotSaved: return GameFailure::NotSaved;
	case FlowRestore::NotAFightFrame: return GameFailure::NotAFightFrame;
	case FlowRestore::NoFightScene: return GameFailure::NoFightScene;
	default: return GameFailure::SceneSwitchFailed;
	}
}

SimPass PassOf(netplay::FramePass pass) {
	switch (pass) {
	case netplay::FramePass::Live: return SimPass::Live;
	case netplay::FramePass::Resim: return SimPass::Resim;
	case netplay::FramePass::Check: return SimPass::Check;
	}
	return SimPass::Live;
}

} // namespace

const char* Name(BattleStep step) {
	static constexpr const char* kNames[] = {
		"mementos", "rings", "extras", "flow", "stream", "sound", "hud", "effects", "hold", "flow before", "restore mementos",
		"restore extras", "restore flow", "restore stream", "restore sound", "restore hud", "restore effects", "update", "after frame"};
	return kNames[static_cast<std::size_t>(step)];
}

const char* Describe(GameFailure failure) {
	switch (failure) {
	case GameFailure::NotBound: return "no battle is bound";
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
	case GameFailure::RequestOnHeap: return "the scene request is a heap string, which a restore cannot put back";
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
	  sim_(a, modules.pads, modules.sound, modules.effects, image), hash_(a), images_(a) {}

GameBattle::~GameBattle() {
	Unbind();
}

void GameBattle::AssertGameThread() const {
	assert(thread_ == std::this_thread::get_id() && "GameBattle: the game thread only");
}

bool GameBattle::Bind(void* system, std::uint32_t seed, std::string* why) {
	Unbind();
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
	held_ = 0;
	fought_ = ringsChecked_ = false;
	failure_.reset();
	counts_ = {};
	result_.Begin(ReadTeamResults(extras_.TimeState()));
	sim_.StartBattle(seed);
	modules_.sound.BeginBattle();
	modules_.hud.BeginBattle();
	if (const std::optional<EffectsOff> off = modules_.effects.BeginBattle())
		netplay::Logf(log_, "effects: no pool snapshot (%s): the battle runs with the game's own effect tick", game::Describe(*off));
	modules_.patches.BeginNetplayBattle(seed);
	netplay::Logf(log_, "game: battle bound, seed %08x", static_cast<unsigned>(seed));
	return true;
}

void GameBattle::Unbind() {
	if (!system_) return;
	const PatchesReport patches = modules_.patches.EndNetplayBattle();
	const EffectsReport effects = modules_.effects.EndBattle();
	modules_.hud.EndBattle();
	modules_.sound.EndBattle();
	netplay::Logf(log_,
	              "game: battle over: %u saves, %u loads, %u frames; owners gone %u, live words kept %u, seeds moved %u; "
	              "camera patch %s, items zeroed %u, save %s, seed %s",
	              counts_.saves, counts_.loads, counts_.frames, counts_.ownersGone, counts_.liveWordsKept, counts_.seedsMoved,
	              patches.cameraPatched ? "on" : "off", patches.itemsZeroed, patches.saveHeld ? "held" : "not held",
	              patches.seedWritten ? "written" : "not written");
	netplay::Logf(log_, "effects: saves %u restores %u over-budget %u corrupt %u peak %zu KiB held %zu reclaim-overflow %u%s",
	              effects.pools.saves, effects.pools.restores, effects.pools.overBudget, effects.pools.corrupt,
	              effects.pools.peakPayload / 1024, effects.held, effects.reclaimOverflows,
	              effects.guardTripped ? " (stage effect guard tripped)" : "");
	extras_.Unbind();
	flow_.Unbind();
	system_ = nullptr;
	slotCount_ = 0;
}

std::uint16_t GameBattle::ReadLocalPad(int slot) {
	return system_ ? modules_.pads.ReadLocal(extras_.InputDetail(), slot) : 0;
}

SlotPads GameBattle::PadsFor(const netplay::FrameInputs& inputs) {
	SlotPads pads;
	for (std::size_t machine = 0; machine < inputs.machine.size(); ++machine) pads.pad[machine] = inputs.machine[machine].pad[0];
	return pads;
}

std::optional<BattleResult> GameBattle::TakeConfirmedResult(int lastConfirmedInput) {
	std::optional<BattleResult> result = result_.TakeConfirmed(lastConfirmedInput);
	if (result) {
		modules_.patches.ResultFinal();
		netplay::Logf(log_, "game: result final at frame %d (confirmed input %d): winner side %d, rounds %d-%d", result->stateFrame,
		              lastConfirmedInput, result->winnerSide, result->roundsWon[0], result->roundsWon[1]);
	}
	return result;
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
		if (why) *why = !system_ ? Describe(GameFailure::NotBound) : "the battle keeps at most 16 save slots";
		return false;
	}
	slotCount_ = slots;
	images_.Prepare(slots);
	return true;
}

bool GameBattle::Save(int slotIndex, int frame) {
	if (failure_) return false;
	AssertGameThread();
	if (!system_) return Fail(GameFailure::NotBound);
	Slot* slot = SlotAt(slotIndex);
	if (!slot) return Fail(GameFailure::BadSlot);
	slot->saved = false;
	const BattleSystem s = View();
	{
		const Timed timed(*this, BattleStep::Mementos);
		slot->key = RecordMementos(s, static_cast<std::uint32_t>(frame));
	}
	if (!ringsChecked_) {
		const Timed timed(*this, BattleStep::Rings);
		if (const RingCheck rings = CheckMementoRings(s); rings.status != RingStatus::Ok) return Fail(FailureOf(rings.status));
		ringsChecked_ = true;
	}
	{
		const Timed timed(*this, BattleStep::Extras);
		if (extras_.Save(slotIndex, s) != ExtrasSave::Saved) return Fail(GameFailure::ExtrasTooMany);
	}
	{
		const Timed timed(*this, BattleStep::Flow);
		flow_.Save(slotIndex);
	}
	{
		const Timed timed(*this, BattleStep::Stream);
		slot->stream = sim_.Stream();
	}
	{
		const Timed timed(*this, BattleStep::Sound);
		modules_.sound.Save(slotIndex);
	}
	{
		const Timed timed(*this, BattleStep::Hud);
		modules_.hud.Save(slotIndex);
	}
	{
		const Timed timed(*this, BattleStep::Effects);
		NoteEffects(modules_.effects.Save(static_cast<std::uint32_t>(frame)));
	}
	slot->frame = held_ = frame;
	slot->saved = true;
	result_.Saved(frame, ReadTeamResults(extras_.TimeState()));
	++counts_.saves;
	return true;
}

bool GameBattle::Load(int slotIndex) {
	if (failure_) return false;
	AssertGameThread();
	if (!system_) return Fail(GameFailure::NotBound);
	const Slot* slot = SlotAt(slotIndex);
	if (!slot) return Fail(GameFailure::BadSlot);
	if (!slot->saved) return Fail(GameFailure::NotSaved);
	const BattleSystem s = View();
	{
		const Timed timed(*this, BattleStep::Hold);
		if (!MementosHold(s, slot->key)) return Fail(GameFailure::RingLostFrame);
	}
	{
		const Timed timed(*this, BattleStep::FlowBefore);
		if (const FlowRestore before = flow_.BeforeRestore(slotIndex); before != FlowRestore::Restored) return Fail(FailureOf(before));
	}
	{
		const Timed timed(*this, BattleStep::RestoreMementos);
		if (!RestoreMementos(s, slot->key).soundActorSkipped && counts_.noSoundActor++ == 0)
			netplay::Logf(log_, "game: a restore met no sound Actor (one is expected in every battle)");
	}
	{
		const Timed timed(*this, BattleStep::RestoreExtras);
		const ExtrasRestore restored = extras_.Restore(slotIndex, s);
		if (!restored.saved) return Fail(GameFailure::ExtrasNotSaved);
		counts_.ownersGone += static_cast<unsigned>(restored.ownersGone);
		counts_.liveWordsKept += static_cast<unsigned>(restored.liveWordsKept);
		counts_.seedsMoved += static_cast<unsigned>(restored.seedsMoved);
	}
	{
		const Timed timed(*this, BattleStep::RestoreFlow);
		if (!flow_.Restore(slotIndex)) return Fail(GameFailure::RequestOnHeap);
	}
	{
		const Timed timed(*this, BattleStep::RestoreStream);
		sim_.SetStream(slot->stream);
	}
	{
		const Timed timed(*this, BattleStep::RestoreSound);
		modules_.sound.Restore(slotIndex, slot->frame);
	}
	{
		const Timed timed(*this, BattleStep::RestoreHud);
		modules_.hud.Restore(slotIndex);
	}
	{
		const Timed timed(*this, BattleStep::RestoreEffects);
		NoteEffects(modules_.effects.Restore(static_cast<std::uint32_t>(slot->frame)));
	}
	sim_.Rewound();
	held_ = slot->frame;
	result_.Loaded(held_);
	++counts_.loads;
	return true;
}

void GameBattle::Advance(const netplay::FrameInputs& inputs, netplay::FramePass pass) {
	if (failure_) return;
	AssertGameThread();
	if (!system_) return static_cast<void>(Fail(GameFailure::NotBound));
	fought_ = fought_ || !InputsIgnored();
	const SimStep step{extras_.InputDetail(), held_, fought_, PadsFor(inputs), PassOf(pass)};
	{
		const Timed timed(*this, BattleStep::Update);
		game::BattleUpdate update(system_); // the game's own update, inside the detour's call or from GGPO's poll alike
		lastUpdate_ = sim_.Run(update, step);
	}
	++held_;
	++counts_.frames;
}

// R33/R34: GGPO steps from the battle's first frame; every frame but a running round of Fight ignores the players.
bool GameBattle::InputsIgnored() const {
	return !system_ || !(flow_.InFight() && flow_.RoundRunning());
}

std::uint64_t GameBattle::HashSlot(int slotIndex, netplay::HashScope scope) const {
	assert(slotIndex >= 0 && slotIndex < slotCount_ && slots_[static_cast<std::size_t>(slotIndex)].saved);
	const Slot& slot = slots_[static_cast<std::size_t>(slotIndex)];
	const BattleSystem s = View();
	const SavedState saved{slot.key, extras_.Image(slotIndex), slot.stream};
	if (scope == netplay::HashScope::Local) {
		// The synctest's scope: what names a difference later is digested now, while the rings still hold the save.
		images_.Record(slotIndex, s, slot.key, saved.extras, slot.stream);
	}
	return hash_.Hash(s, saved, scope == netplay::HashScope::Local ? HashScope::Local : HashScope::Peers).value;
}

// After each outer frame (never per replayed frame, the SF4 rule): the real sounds follow the stubs, the HUD's bars the
// cache, and what the battle met for the first time is said once.
void GameBattle::AfterFrame() {
	if (!system_ || failure_) return;
	const Timed timed(*this, BattleStep::AfterFrame);
	modules_.sound.Sync(BattleSound::kAllConfirmed);
	modules_.hud.AfterFrame();
	if (modules_.effects.TakeGuardTrip())
		netplay::Logf(log_, "effects: a stage effect was made or freed inside a frame at %d: pools off for the battle", held_);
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
		netplay::Logf(log_, "effects: frame %d %s", held_, result == SaveResult::OverBudget ? "over budget: its restore leaves the pools live" : "not saved: the pools are corrupt");
}

void GameBattle::NoteEffects(RestoreResult result) {
	if (result == RestoreResult::Restored || result == RestoreResult::Disabled) return;
	if (counts_.effectsNotRestored++ == 0)
		netplay::Logf(log_, "effects: restore of frame %d left the pools live (%s)", held_,
		              result == RestoreResult::NotInRing ? "not in the ring" : result == RestoreResult::OverBudget ? "over budget" : "corrupt");
}

} // namespace sfxt::battle
