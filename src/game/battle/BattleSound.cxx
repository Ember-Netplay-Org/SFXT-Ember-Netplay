#include "BattleSound.hxx"

#include <algorithm>
#include <cassert>
#include <cstdio>

#include "BattleSoundAudit.hxx"
#include "BattleSoundGame.hxx"
#include "PresentationActors.hxx"

namespace sfxt::game {
namespace {

constexpr std::size_t kStubsReserved = 64; // each slot's stubs, reserved once so a save does not allocate

bool IsVoiceCategory(int category) {
	return category >= 9 && category <= 12;
}

void Clear(net::SoundStubState& state) {
	state.playing.clear();
	state.serials = {};
	state.tick = 0;
}

} // namespace

BattleSound::BattleSound() : stubs_(*this) {}

BattleSound::BattleSound(SoundGame& game) : stubs_(*this) {
	Bind(game);
}

BattleSound::~BattleSound() = default;

void BattleSound::Bind(SoundGame& game) {
	game_ = &game;
	callbacks_ = game.Callbacks();
	// The voice chain's callback is kept as its own tail, the Pan/PDR_EFX part, when a stub is given it.
	stubs_.SwapCallback(callbacks_.voiceChain, callbacks_.voice);
	audit_ = std::make_unique<SoundAudit>(game, log_);
}

void BattleSound::InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	owned_ = std::make_unique<GameSound>(hooks, *this, addresses, image);
	Bind(*owned_);
}

VoiceSim BattleSound::Voices() const {
	return game_ ? game_->Voices() : VoiceSim::Absent;
}

void BattleSound::SetLog(SoundLog::Sink sink, bool detail) {
	log_.SetSink(sink, detail);
}

void BattleSound::BeginBattle() {
	assert(game_ && "BattleSound: InstallInto first");
	LogTally("the last battle");
	log_.Detail("sound: battle");
	audit_->Reset();
	outside_ = {};
	stubs_.Reset();
	for (net::SoundStubState& slot : slots_) Clear(slot);
	frame_ = {};
	voiceNoLengthLogged_ = false;
	netplay_ = true;
}

void BattleSound::EndBattle() {
	assert(game_ && "BattleSound: InstallInto first");
	LogTally("netplay ended");
	log_.Detail("sound: netplay over: %u by-handle calls with a real handle inside a frame", realInFrame_);
	realInFrame_ = 0;
	stubs_.EndNetplay();
	for (net::SoundStubState& slot : slots_) Clear(slot);
	netplay_ = false;
}

void BattleSound::BeginFrame(const FrameInfo& frame) {
	frame_ = frame;
	stubs_.BeginFrame();
}

bool BattleSound::PrepareSlots(int slots) {
	if (slots < 1) return false;
	slots_.assign(static_cast<std::size_t>(slots), {});
	for (net::SoundStubState& slot : slots_) slot.playing.reserve(kStubsReserved);
	return true;
}

void BattleSound::Save(int slot) {
	if (!ValidSlot(slot)) {
		log_("sound: save into slot %d, which does not exist", slot);
		return;
	}
	slots_[static_cast<std::size_t>(slot)] = stubs_.State();
}

void BattleSound::Restore(int slot, int frame) {
	if (!ValidSlot(slot)) {
		log_("sound: restore from slot %d, which does not exist", slot);
		return;
	}
	stubs_.Restore(slots_[static_cast<std::size_t>(slot)]);
	// The outside calls made in this frame or after it are undone with it.
	for (OutsideCall& call : outside_)
		if (call.handle && call.frame >= frame) call.rolledBack = true;
	log_.Detail("sound: restore frame %d", frame);
}

void BattleSound::Sync() {
	assert(game_ && "BattleSound: InstallInto first");
	// Before the first FIGHT no GGPO frame moves, so nothing is held.
	stubs_.Sync();
	if (log_.Detailed()) audit_->AfterSync(stubs_, frame_.frame, frame_.fight);
}

void BattleSound::AuditOffline() {
	if (log_.Detailed()) audit_->NativeFrame();
}

// The hooks ---------------------------------------------------------------------------------------------------------

std::uint32_t BattleSound::OnPlay(const net::SoundArgs& args) {
	// A live-only presentation actor's sound (the stage's: PresentationActors.hxx) is this machine's: real at once, never
	// a stub a restore would take back with no replay to play it again, and no serial taken from the sim's stubs.
	if (PresentationScope::Inside()) {
		const std::uint32_t handle = game_->PlayReal(args);
		LogPlay("presentation", args, handle);
		if (handle) game_->SetStartMs(args.actor, handle, 0);
		return handle;
	}
	if (!stubs_.Stubbing()) {
		if (replaying_) {
			++droppedOutside_;
			LogPlay("dropped", args, 0);
			return 0;
		}
		if (netplay_)
			if (const std::uint32_t again = PlayingOutsideCall(args)) {
				LogPlay("kept", args, again);
				return again;
			}
		const std::uint32_t handle = game_->PlayReal(args);
		LogPlay("real", args, handle);
		if (handle) game_->SetStartMs(args.actor, handle, 0);
		if (netplay_ && handle && frame_.fight) RememberOutsideCall(args, handle);
		if (log_.Detailed() && handle && !netplay_) audit_->NativePlayed(args, handle);
		return handle;
	}
	if (game_->PlayRefused(args.actor) || args.category < 0 || args.category >= static_cast<int>(kSoundCategories)) return 0; // as Play
	const std::size_t capacity = game_->Capacity(args.actor, args.category);
	const net::SoundStubs::Played played = stubs_.Play(args, capacity, frame_.frame, replaying_);
	LogPlay(replaying_ ? "stub-resim" : "stub", args, played.handle);
	return played.handle;
}

void BattleSound::NoteCaller(const char* call, const CallerPath& path) const {
	char text[16 * 10] = "";
	int n = 0;
	for (std::size_t i = 0; i < path.count && n < static_cast<int>(sizeof text) - 10; ++i)
		n += std::snprintf(text + n, sizeof text - static_cast<std::size_t>(n), " C+%06X", static_cast<unsigned>(path.va[i]));
	log_.Detail("sound: %s from%s", call, text);
}

bool BattleSound::OnStop(void* actor, std::uint32_t handle) {
	log_.Detail("sound: stop %s%s actor %p handle %08x %s %d", net::IsStubHandle(handle) ? "stub" : "real", stubs_.Stubbing() ? "" : "-outside", actor,
	            static_cast<unsigned>(handle), frame_.fight ? "frame" : "intro", frame_.frame);
	NoteRealInFrame(handle);
	return stubs_.Stop(actor, handle);
}

std::optional<int> BattleSound::OnPlaying(void* actor, std::uint32_t handle) {
	NoteRealInFrame(handle);
	return stubs_.Playing(actor, handle);
}

std::optional<int> BattleSound::OnCue(void* actor, std::uint32_t handle) {
	NoteRealInFrame(handle);
	return stubs_.Cue(actor, handle);
}

// SetCallback on a stub: the binder's {fn, object} is kept with the stub when Sync may run it (one of the render-side
// callbacks; the voice chain becomes its tail, see SoundStubs), else dropped.
bool BattleSound::OnSetCallback(void* actor, std::uint32_t handle, net::SoundCallback asked) {
	NoteRealInFrame(handle);
	const bool chain = asked.fn && asked.fn == stubs_.SwapFrom();
	if (!net::IsStubHandle(handle)) {
		// F-snd-5: a real voice in a netplay battle with the chain would run 0x8AB680 in the tick, inside the sim, on this
		// machine's audio timing. Not seen so far; logged once to learn whether it happens.
		if (chain && netplay_ && !realVoiceChainLogged_) {
			realVoiceChainLogged_ = true;
			log_("sound: real voice chain in netplay: actor %p handle %08x object %08x (%s)", actor, static_cast<unsigned>(handle),
			     static_cast<unsigned>(asked.object), stubs_.Stubbing() ? "in a frame" : "outside a frame");
		}
		return false;
	}
	const bool followed = asked.fn && (asked.fn == callbacks_.voice || asked.fn == callbacks_.effect || asked.fn == callbacks_.effectTracked);
	const net::SoundCallback kept = chain || followed ? asked : net::SoundCallback{};
	log_.Detail("sound: callback %s actor %p handle %08x fn %08x object %08x%s", stubs_.Stubbing() ? "stub" : "stub-outside", actor, static_cast<unsigned>(handle),
	            static_cast<unsigned>(asked.fn), static_cast<unsigned>(kept.object), chain ? " (voice chain: its tail only)" : kept.fn ? "" : " (dropped)");
	stubs_.SetCallback(actor, handle, kept);
	return true;
}

bool BattleSound::OnSetPosition(void* actor, std::uint32_t handle, const float (&xyzw)[4]) {
	NoteRealInFrame(handle);
	return stubs_.SetPosition(actor, handle, xyzw);
}

// A round start's stop of whole categories: inside a netplay frame the stubs', outside the Actor's own.
bool BattleSound::OnStopCategories(void* actor, int first, int end) {
	log_.Detail("sound: stop categories %d..%d actor %p %s", first, end - 1, actor, stubs_.Stubbing() ? "stub" : "real");
	return stubs_.StopCategories(actor, first, end);
}

void BattleSound::OnActorGone(void* actor) {
	stubs_.ActorGone(actor);
	for (OutsideCall& call : outside_)
		if (call.args.actor == actor) call = {};
	audit_->ActorGone(actor);
	for (net::SoundStubState& slot : slots_) net::SoundStubs::Forget(slot.playing, actor);
}

// What Sync, a stub's end and a late start ask of the Actor -----------------------------------------------------------

std::uint32_t BattleSound::Play(const net::SoundArgs& args) {
	const std::uint32_t handle = game_->PlayReal(args);
	LogPlay("synced", args, handle);
	if (handle) game_->SetStartMs(args.actor, handle, 0);
	return handle;
}

void BattleSound::Stop(void* actor, std::uint32_t handle) {
	log_.Detail("sound: stop synced actor %p handle %08x", actor, static_cast<unsigned>(handle));
	game_->StopReal(actor, handle);
}

// The stub's position and callback on its real sound, after the frame (never inside one: the real player keeps the
// Actor's default callback, so its tick in the sim runs none of the game's).
void BattleSound::Follow(const net::Sound& real, bool started) {
	const FollowResult result = game_->Follow(real);
	if (result == FollowResult::Ended) return;
	if (started)
		log_.Detail("sound: follow actor %p handle %08x (stub %08x): callback %08x object %08x, position %s%.1f %.1f %.1f", real.args.actor,
		            static_cast<unsigned>(real.handle), static_cast<unsigned>(real.stub), static_cast<unsigned>(real.callback.fn),
		            static_cast<unsigned>(real.callback.object), real.position.set ? "" : "(none) ", real.position.xyzw[0], real.position.xyzw[1],
		            real.position.xyzw[2]);
	if (result == FollowResult::CallbackStopped)
		log_.Detail("sound: callback stops actor %p handle %08x", real.args.actor, static_cast<unsigned>(real.handle));
}

// THE END: the Actor's Play is (category, sheet a, cue index b, priority, delay e): the cue's length in frames.
std::uint32_t BattleSound::LengthFrames(const net::SoundArgs& args) {
	const std::uint32_t ms = game_->CueLengthMs(args.a, args.b);
	log_.Detail("sound: length sheet %d cue %d: %u ms", args.a, args.b, static_cast<unsigned>(ms));
	// A voice with no length never ends: once per battle, as its sheet may still have been loading.
	if (!ms && IsVoiceCategory(args.category) && !voiceNoLengthLogged_) {
		voiceNoLengthLogged_ = true;
		log_("sound: voice cat %d sheet %d cue %d has no length (0 ms): its stub never ends", args.category, args.a, args.b);
	}
	return ms ? (ms * 60 + 999) / 1000 : 0;
}

void BattleSound::ChainEnded(const net::Sound& stub) {
	log_.Detail("sound: chain stub %08x ends (tick %u)", static_cast<unsigned>(stub.handle), static_cast<unsigned>(stub.end));
	const ChainStep step = game_->RunVoiceChain(stub.callback.object);
	if (step.partner) log_.Detail("sound: voice chain: voice %p ends, partner voice %p plays event %d", step.voice, step.partner, step.event);
}

bool BattleSound::StartLate(const net::Sound& real, std::uint32_t frames) {
	// Not a sound without a length (a loop, or a sheet not read), and not past the cue's end (nothing left to play). Not
	// category 0 either: the Actor starts that category's players itself too (its crossfades, C 0x87C570 and 0x87C460),
	// past the Play hook, where a start time left on the player would stay.
	const unsigned long ms = frames * 1000ul / 60;
	const std::uint32_t length = game_->CueLengthMs(real.args.a, real.args.b);
	if (!length || ms >= length || real.args.category == 0) return false;
	if (!game_->SetStartMs(real.args.actor, real.handle, static_cast<int>(ms))) return false;
	log_.Detail("sound: start %08x %lu ms in (%u frames late)", static_cast<unsigned>(real.handle), ms, static_cast<unsigned>(frames));
	return true;
}

// The announcer dedupe ------------------------------------------------------------------------------------------------

std::uint32_t BattleSound::PlayingOutsideCall(const net::SoundArgs& args) const {
	for (const OutsideCall& call : outside_) {
		if (!call.handle || !call.rolledBack || !(call.args == args)) continue;
		if (game_->IsPlaying(args.actor, call.handle)) return call.handle;
	}
	return 0;
}

void BattleSound::RememberOutsideCall(const net::SoundArgs& args, std::uint32_t handle) {
	outside_[outsideNext_++ % outside_.size()] = {args, handle, frame_.frame};
}

// Log -----------------------------------------------------------------------------------------------------------------

void BattleSound::NoteRealInFrame(std::uint32_t handle) {
	// By-handle calls with a real handle inside a simulated frame: such a sound was started outside the frames (an
	// announcer call), so its answer is this machine's; a battle's line with none says no frame read one.
	if (log_.Detailed() && handle && !net::IsStubHandle(handle) && stubs_.Stubbing()) ++realInFrame_;
}

void BattleSound::LogPlay(const char* how, const net::SoundArgs& args, std::uint32_t handle) const {
	// The tag is the last simulated netplay frame: the play's own inside a frame, the one before it outside.
	log_.Detail("sound: play %s actor %p cat %d a %d b %d cue %d e %d -> %08x %s %d", how, args.actor, args.category, args.a, args.b, args.cue, args.e,
	            static_cast<unsigned>(handle), frame_.fight ? "frame" : "intro", frame_.frame);
}

// One line per netplay battle of what its real sounds did (net/SoundStubs.hxx Counts): many pushed out or stopped, or
// many starts in one Sync (a burst after a rollback), say where the next "strange voices" come from.
void BattleSound::LogTally(const char* when) {
	const net::SoundStubs::Counts& n = stubs_.Tally();
	const unsigned misses = game_->TakeStartMisses();
	if (n.stubs)
		log_("sound: %s: %u stub plays (replays included), %u pushed out of a full category (played out), %u real starts (at most %u "
		     "in one frame), %u real stops, %u taken back by a rollback, %u parked, %u started twice for one stub; %u callbacks (%u voice chains cut to their tail), %u positions, "
		     "%u category stops, %u ended on their length (%u voice chains run), %u sounds played over an ended one's tail, %u started late into their cue (%u without a CRI player), "
		     "%u calls outside a frame dropped after a rollback",
		     when, n.stubs, n.pushedOut, n.started, n.maxStartsPerSync, n.stopped, n.retaken, n.parked, n.restarted, n.callbacks, n.swapped, n.positions, n.categoryStops,
		     n.ended, n.chained, n.madeRoom, n.startedLate, misses, droppedOutside_);
	droppedOutside_ = 0;
	stubs_.ClearTally();
}

} // namespace sfxt::game
