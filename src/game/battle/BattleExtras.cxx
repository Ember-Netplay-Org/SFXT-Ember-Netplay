#include "game/battle/BattleExtras.hxx"

#include <algorithm>
#include <cstring>
#include <string_view>

#include "game/battle/ActorComponents.hxx"
#include "game/battle/ActorTimers.hxx"
#include "game/battle/FighterTail.hxx"
#include "game/battle/ReplayIo.hxx"
#include "game/battle/RngSeeds.hxx"
#include "game/battle/TeamResults.hxx"

namespace sfxt::game {
namespace {

// E5: the time state's round record past its memento, and each team's result counters.
struct Range {
	std::size_t begin, end;
};
constexpr Range kTimeState[] = {{0x1F4, 0x1F8}, {0x200, 0x204}, {0x208, 0x3CC}, {0x4C8, 0x504}};
constexpr Range kTeam = {0x40, 0x80};
// E6, E7, E8. The update control (System +0x54, words [n] at +4n; IDA, Steam System::Update 0x831140 and the
// DirectorMediator slots that set and read it), saved whole from [4] to [15]:
//   [4]       the round restart request: DirectorMediator slot 16 (S 0xB60070) sets it, the next update consumes and
//             clears it (a save between the two would lose it)
//   [5] [6]   the pause mask and its release (the KO freeze)
//   [7]       set by DirectorMediator slot 21 (S 0xB60010), read by slot 25 (S 0xB5FD30) (the coverage audit, 2026-12-03)
//   [8]..[11] rewritten to 1, 1, 0, 0 at the end of every update: equal at every frame boundary, carried for the one
//             region (no state of their own)
//   [12]      the draw skip, read by System::vf4 (draw only) and cleared by a round reset; only the update writes it
//   [13] [14] the slow motion: `if (++c[13] > c[14]) c[13] = 0` ends every update and the substep runs only while
//             `!c[13] || c[11]`; DirectorMediator slot 36 (S 0xB5F890) sets the divider c[14]
//   [15]      the slow motion's flag bits, set and cleared by slots 38/39 (S 0xB5F730 / 0xB5F640)
// A KO's freeze and slow motion are battle state a replay across it must find as they were.
constexpr Range kUpdateControl = {0x10, 0x40};
constexpr Range kFreezeLatch = {0x1E4, 0x1E8};
constexpr Range kVoiceState = {0x170, 0x178};
// E12: the camera actor's state past its EmCamera pointers and current-camera shared_ptr (constructor S 0x8A2070 writes
// up to +0x124) without the two runs it never writes (+0x84..+0x90, +0xA4..+0xB0), and each EmCamera from its first
// matrix (0xE0 bytes, constructor S 0xAF85B0; +0x4..+0x10 is padding before the 16-aligned matrix it never writes). The
// unwritten words are each process's heap leftovers (the determinism lane, 12-04: desktop and Proton differ there on
// every frame): neither saved, restored nor hashed.
// The motion's aim (+0xE0 its eye, +0xF0 its target; set by vf15, S 0x8A0610, and the motion's first update, S 0x8A09D0)
// is its own region, for its mask; the third EmCamera, the one shown, is its own kind for the same reason (HashMasks).
struct CameraPart {
	Range range;
	RegionKind kind;
};
constexpr CameraPart kCameraState[] = {{{0x74, 0x84}, RegionKind::Camera},
                                       {{0x90, 0xA4}, RegionKind::Camera},
                                       {{0xB0, 0xE0}, RegionKind::Camera},
                                       {{0xE0, 0x100}, RegionKind::CameraAim},
                                       {{0x100, 0x128}, RegionKind::Camera}};
struct Lens {
	std::size_t at;
	RegionKind kind;
};
constexpr Lens kEmCameras[] = {{0x54, RegionKind::CameraLens}, {0x5C, RegionKind::CameraLens}, {0x64, RegionKind::ShownLens}};
constexpr Range kEmCamera = {0x10, 0xE0};
// E13: the looping sounds a fighter's UniqueControlComponent keeps playing while its condition holds (Pandora's, a
// character's own): the handle of the one playing, which its update (vf9, S 0x8A49E0) plays when the word is 0 and stops
// and clears when the condition ends; ALS's subclass (vf9, S 0x8C7250) keeps a second at +0x70. The memento of these
// classes does not record them (the coverage audit's MISSING rows). A restore left the first play's handle there, so
// the replay neither played the sound again nor stopped it, and the stubs it held went out of step with the sim's: the
// sound was never heard, or heard again after it had been stopped (in-game synctest, UWZ/0 pandora, 2026-12-04: 26
// plays and 23 stops of the first play the replay did not repeat; two copies: Kate's "restarted" lines). The classes
// are told by their RTTI name (every Battle::Chara::Detail one derives from the base).
// And the handles of the sounds a fighter's Action::SoundControlComponent (and its Chara::Detail subclass) plays per
// voice slot 1..15 (categories 5..8): a new play of a slot stops the slot's last sound first (vf5, S 0xBAB7B0), and a
// state change stops slot 1 (S 0x8AAFC0): +0xA4..+0xE0, in no memento. A restore left the first play's newer handles
// there, so the replay stopped the wrong sound and the older one played on (8 stops of the first play the replay did not
// repeat in the same set).
constexpr Range kUniqueSound = {0x6C, 0x70}, kUniqueSoundAls = {0x70, 0x74}, kSlotSounds = {0xA4, 0xE0};
constexpr const char kUniqueControlName[] = "UniqueControlComponent@";
constexpr const char kUniqueControlAls[] = ".?AVUniqueControlComponent@ALS@Detail@Chara@Battle@SFTK@XG@@";
constexpr const char kBattleCharaDetail[] = "@Detail@Chara@Battle@SFTK@XG@@";
constexpr const char kSoundControlAction[] = ".?AVSoundControlComponent@Action@Battle@SFTK@XG@@";
constexpr const char kSoundControlChara[] = ".?AVSoundControlComponent@Detail@Chara@Battle@SFTK@XG@@";

// The RTTI type name of a polymorphic object (vftable[-1] the complete object locator, +0xC its type descriptor, +0x8 the
// name), empty when the words are not one.
std::string_view RttiName(const void* object) {
	const auto* vftable = *static_cast<const std::uint32_t* const*>(object);
	if (!vftable) return {};
	const auto locator = vftable[-1];
	if (!locator) return {};
	const auto descriptor = *reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(locator) + 0xC);
	if (!descriptor) return {};
	return reinterpret_cast<const char*>(static_cast<std::uintptr_t>(descriptor) + 0x8);
}


std::uint8_t* Bytes(void* object) {
	return static_cast<std::uint8_t*>(object);
}
// PostMain (S 0x8DBD60) reads these 40 matrices from the model even when no motion track was
// active to update it. On a rewind, the actor's memento has the old pose but the model still
// has a later one. Mirror the restored pose back using E2's restored bone map, the inverse of
// S 0x8D25F0 / C 0x8CD400. The next tick uses the resulting points to move the fighter.
void RestoreModelPose(std::uintptr_t actor, std::uintptr_t visualClass) {
	using actor_components::Word;
	constexpr std::size_t kModel = 0x14, kMatrices = 0x30, kBoneCount = 0x44;
	constexpr std::size_t kPose = 0x180, kBoneMap = 0x1C70, kMapped = 40, kMatrix = 64;
	constexpr std::size_t kMapEnd = kBoneMap + kMapped * sizeof(std::uint32_t);
	static_assert(net::kFighterTailBegin <= kBoneMap && kMapEnd <= net::kFighterTailEnd);
	static_assert(std::ranges::none_of(net::kFighterTailLive, [](net::LiveWords w) {
		return w.begin < kMapEnd && kBoneMap < w.end;
	}));

	if (!visualClass) return;
	const auto visual = actor_components::FirstOfClass(actor, visualClass);
	if (!visual) return;
	const auto model = Word<std::uintptr_t>(visual, kModel);
	if (!model) return;
	auto* matrices = Word<std::uint8_t*>(model, kMatrices);
	if (!matrices) return;
	const auto bones = Word<std::uint32_t>(model, kBoneCount);
	const auto* pose = reinterpret_cast<const std::uint8_t*>(actor + kPose);
	for (std::size_t i = 0; i < kMapped; ++i) {
		const auto bone = Word<std::uint32_t>(actor, kBoneMap + i * sizeof(std::uint32_t));
		if (bone < bones) std::memcpy(matrices + bone * kMatrix, pose + i * kMatrix, kMatrix);
	}
}


// E13: an actor's components (+0x38) that keep sound handles, as at(begin, size): a fighter's UniqueControlComponent's
// looping sounds, a fighter's or a projectile's SoundControlComponent's voice slots (Projectile::Detail::Actor::vf3, S
// 0xB54CE0, makes one too).
template <class F> void ForEachSoundHolder(void* actor, F&& at) {
	actor_components::ForEachComponent(reinterpret_cast<std::uintptr_t>(actor), [&](std::uintptr_t component) {
		const std::string_view name = RttiName(reinterpret_cast<const void*>(component));
		auto* bytes = reinterpret_cast<std::uint8_t*>(component);
		const auto add = [&](Range r) { at(bytes + r.begin, r.end - r.begin); };
		if (name == kSoundControlAction || name == kSoundControlChara) add(kSlotSounds);
		if (name.find(kUniqueControlName) == std::string_view::npos || !name.ends_with(kBattleCharaDetail)) return;
		add(kUniqueSound);
		if (name == kUniqueControlAls) add(kUniqueSoundAls);
	});
}

} // namespace

const char* Describe(ExtraPart part) {
	switch (part) {
	case ExtraPart::InputWindow: return "E1 input window";
	case ExtraPart::FighterTail: return "E2 fighter tail";
	case ExtraPart::Motion: return "E3 motion";
	case ExtraPart::ActorTimers: return "E4 actor timers";
	case ExtraPart::TimeState: return "E5 time state";
	case ExtraPart::UpdateControl: return "E6 update control";
	case ExtraPart::FreezeLatch: return "E7 freeze latch";
	case ExtraPart::Voice: return "E8 voice";
	case ExtraPart::Seed: return "E9 embedded seed";
	case ExtraPart::Camera: return "E12 camera";
	case ExtraPart::SoundHolder: return "E13 sound holder";
	}
	return "";
}

const char* Describe(ExtrasBind result) {
	switch (result) {
	case ExtrasBind::Bound: return "bound";
	case ExtrasBind::NoInputDirector: return "the battle has no input director";
	case ExtrasBind::NoControl: return "the battle has no update control";
	case ExtrasBind::NoMatchDirector: return "the battle has no match director";
	case ExtrasBind::NoTimeDirector: return "the battle has no time director";
	case ExtrasBind::NoTimeState: return "the time director handed out no time state";
	case ExtrasBind::NoFighters: return "the battle has no fighter";
	case ExtrasBind::NoActionComponent: return "a fighter has no ActionComponent";
	case ExtrasBind::ReplayRecording: return "the replay recorder is recording or playing";
	}
	return "";
}

BattleExtras::BattleExtras(EngineCalls& engine) : engine_(&engine) {}

ExtrasBind BattleExtras::Bind(const BattleSystem& s, int slots) {
	Unbind();
	const ExtrasBind found = FindOwners(s);
	if (found != ExtrasBind::Bound) {
		Unbind();
		return found;
	}
	slots_.resize(static_cast<std::size_t>(std::max(slots, 0)));
	// The largest region found at a save is a projectile's timer block.
	const std::size_t regions = fixed_.size() + kMaxFoundRegions;
	const std::size_t bytes = fixedBytes_ + kMaxFoundRegions * (net::kActorTimersEnd - net::kActorTimersBegin);
	for (Slot& slot : slots_) {
		slot.regions.reserve(regions);
		slot.bytes.resize(bytes);
	}
	return ExtrasBind::Bound;
}

void BattleExtras::Unbind() {
	fixed_.clear();
	fixedBytes_ = 0;
	slots_.clear();
	inputDetail_ = nullptr;
	timeState_ = nullptr;
}

ExtrasBind BattleExtras::FindOwners(const BattleSystem& s) {
	const BattleAddresses& a = s.Addresses();
	void* input = s.Find(a.input.director);
	inputDetail_ = s.InputDetail();
	if (!input || !inputDetail_) return ExtrasBind::NoInputDirector;
	if (!s.Control()) return ExtrasBind::NoControl;
	void* match = s.Find(a.objects.matchDirector);
	if (!match) return ExtrasBind::NoMatchDirector;
	void* time = s.Find(a.objects.timeDirector);
	if (!time) return ExtrasBind::NoTimeDirector;
	std::uint8_t* timeState = engine_->TimeState(time);
	if (!timeState) return ExtrasBind::NoTimeState;
	timeState_ = timeState;
	if (!ReplayIo(engine_->ReplayRecorder()).Idle()) return ExtrasBind::ReplayRecording;

	AddFixed(ExtraPart::InputWindow, RegionKind::Plain, input, inputDetail_ + kInputWindowBegin, kInputWindowEnd - kInputWindowBegin);
	AddFixed(ExtraPart::UpdateControl, RegionKind::Plain, nullptr, s.Control() + kUpdateControl.begin, kUpdateControl.end - kUpdateControl.begin);
	AddFixed(ExtraPart::FreezeLatch, RegionKind::Plain, match, Bytes(match) + kFreezeLatch.begin, kFreezeLatch.end - kFreezeLatch.begin);
	for (const Range& r : kTimeState) AddFixed(ExtraPart::TimeState, RegionKind::Plain, time, timeState + r.begin, r.end - r.begin);
	auto* const* teams = reinterpret_cast<std::uint8_t* const*>(timeState + kTeams);
	for (std::uint8_t* team = teams[0]; team && team < teams[1]; team += kTeamSize) {
		AddFixed(ExtraPart::TimeState, RegionKind::Plain, time, team + kTeam.begin, kTeam.end - kTeam.begin);
	}

	int fighters = 0;
	bool everyMotion = true;
	s.ForEachActor([&](void* fighter) {
		if (!s.Is(fighter, a.objects.charaActor)) return;
		++fighters;
		AddFixed(ExtraPart::FighterTail, RegionKind::FighterTail, fighter, Bytes(fighter) + net::kFighterTailBegin,
		         net::kFighterTailEnd - net::kFighterTailBegin);
		AddFixed(ExtraPart::ActorTimers, RegionKind::Plain, fighter, Bytes(fighter) + net::kActorTimersBegin,
		         net::kActorTimersEnd - net::kActorTimersBegin);
		std::uint8_t* action = engine_->ActionComponent(fighter);
		everyMotion &= action != nullptr;
		if (action) AddFixed(ExtraPart::Motion, RegionKind::Motion, fighter, action + kMotionBegin, kMotionEnd - kMotionBegin);
		if (std::uint8_t* voice = engine_->VoiceComponent(fighter)) {
			AddFixed(ExtraPart::Voice, RegionKind::Plain, fighter, voice + kVoiceState.begin, kVoiceState.end - kVoiceState.begin);
		}
		ForEachSoundHolder(fighter, [&](std::uint8_t* at, std::size_t size) {
			AddFixed(ExtraPart::SoundHolder, RegionKind::Plain, fighter, at, size);
		});
	});
	if (void* camera = s.Find(a.objects.cameraActor)) {
		for (const CameraPart& part : kCameraState) {
			AddFixed(ExtraPart::Camera, part.kind, camera, Bytes(camera) + part.range.begin, part.range.end - part.range.begin);
		}
		for (const Lens& lens : kEmCameras) {
			std::uint8_t* em;
			std::memcpy(&em, Bytes(camera) + lens.at, sizeof em);
			if (em) AddFixed(ExtraPart::Camera, lens.kind, camera, em + kEmCamera.begin, kEmCamera.end - kEmCamera.begin);
		}
	}
	if (fighters == 0) return ExtrasBind::NoFighters;
	return everyMotion ? ExtrasBind::Bound : ExtrasBind::NoActionComponent;
}

void BattleExtras::AddFixed(ExtraPart part, RegionKind kind, void* owner, std::uint8_t* at, std::size_t size) {
	const std::uintptr_t vtable = owner ? BattleSystem::VtableOf(owner) : 0;
	fixed_.push_back({kind, owner, vtable, at, static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(fixedBytes_), part});
	fixedBytes_ += size;
}

bool BattleExtras::Append(Slot& slot, ExtraPart part, RegionKind kind, void* owner, std::uint8_t* at, std::size_t size) {
	const std::size_t offset = slot.regions.empty() ? 0 : slot.regions.back().offset + slot.regions.back().size;
	if (slot.regions.size() == slot.regions.capacity() || offset + size > slot.bytes.size()) return false;
	slot.regions.push_back({kind, owner, BattleSystem::VtableOf(owner), at, static_cast<std::uint32_t>(size),
	                        static_cast<std::uint32_t>(offset), part});
	std::memcpy(slot.bytes.data() + offset, at, size);
	return true;
}

ExtrasSave BattleExtras::Save(int slotIndex, const BattleSystem& s) {
	Slot& slot = slots_.at(static_cast<std::size_t>(slotIndex));
	slot.complete = false;
	slot.regions.assign(fixed_.begin(), fixed_.end());
	for (const ExtraRegion& r : fixed_) std::memcpy(slot.bytes.data() + r.offset, r.at, r.size);

	const Vtable projectile = s.Addresses().objects.projectileActor;
	bool fits = true;
	s.ForEachObject([&](void* object) {
		if (fits && s.Is(object, projectile)) {
			fits = Append(slot, ExtraPart::ActorTimers, RegionKind::Plain, object, Bytes(object) + net::kActorTimersBegin,
			              net::kActorTimersEnd - net::kActorTimersBegin);
		}
		if (fits && s.Is(object, projectile)) {
			ForEachSoundHolder(object, [&](std::uint8_t* at, std::size_t size) {
				fits = fits && Append(slot, ExtraPart::SoundHolder, RegionKind::Plain, object, at, size);
			});
		}
		if (fits) fits = AppendSeeds(slot, s, object);
	});
	if (!fits) return ExtrasSave::TooManyRegions;
	slot.complete = true;
	return ExtrasSave::Saved;
}

// E9: the seeds of the object's class, by the address table's SEED rows (the classes' constructors write the EmRandom
// there; lab/SeedAudit checks the table against a scan of live objects). A word is saved only while the EmRandom vftable
// precedes it, so an object whose EmRandom is gone (mid-destruction) gives no seed.
bool BattleExtras::AppendSeeds(Slot& slot, const BattleSystem& s, void* object) {
	const auto emRandom = static_cast<std::uint32_t>(s.Resolved(s.Addresses().rng.emRandom));
	for (const EmbeddedRandom& row : s.Addresses().seeds.All()) {
		if (!s.Is(object, row.vtable)) continue;
		auto* seed = reinterpret_cast<std::uint32_t*>(Bytes(object) + row.Seed());
		if (net::IsSeed(seed, emRandom) &&
		    !Append(slot, ExtraPart::Seed, RegionKind::EmbeddedSeed, object, reinterpret_cast<std::uint8_t*>(seed), sizeof *seed)) {
			return false;
		}
	}
	return true;
}

ExtrasRestore BattleExtras::Restore(int slotIndex, const BattleSystem& s) {
	const Slot& slot = slots_.at(static_cast<std::size_t>(slotIndex));
	ExtrasRestore result;
	if (!slot.complete) {
		result.saved = false;
		return result;
	}
	const auto emRandom = static_cast<std::uint32_t>(s.Resolved(s.Addresses().rng.emRandom));
	for (const ExtraRegion& r : slot.regions) {
		if (r.owner && !s.Contains(r.owner, r.ownerVtable)) {
			++result.ownersGone;
			continue;
		}
		const std::uint8_t* saved = slot.bytes.data() + r.offset;
		switch (r.kind) {
		case RegionKind::Plain:
		case RegionKind::Camera:
		case RegionKind::CameraAim:
		case RegionKind::CameraLens:
		case RegionKind::ShownLens: std::memcpy(r.at, saved, r.size); break;
		case RegionKind::FighterTail:
			net::RestoreFighterTail(r.at, saved, r.size, [&](const net::LiveWords&) { ++result.liveWordsKept; });
			RestoreModelPose(reinterpret_cast<std::uintptr_t>(r.owner), s.Resolved(s.Addresses().objects.charaVisual));
			break;
		case RegionKind::Motion: {
			std::uint8_t action[kMotionActionSize];
			std::uint8_t* live = r.at + (kMotionAction - kMotionBegin);
			std::memcpy(action, live, sizeof action);
			std::memcpy(r.at, saved, r.size);
			std::memcpy(live, action, sizeof action);
			break;
		}
		case RegionKind::EmbeddedSeed:
			if (!net::IsSeed(reinterpret_cast<const std::uint32_t*>(r.at), emRandom)) {
				++result.seedsMoved;
				continue;
			}
			std::memcpy(r.at, saved, r.size);
			break;
		}
		++result.regions;
	}
	return result;
}

std::span<const ExtraRegion> BattleExtras::Saved(int slot) const {
	const Slot& s = slots_.at(static_cast<std::size_t>(slot));
	return s.complete ? std::span<const ExtraRegion>(s.regions) : std::span<const ExtraRegion>();
}

ExtrasImage BattleExtras::Image(int slot) const {
	return ExtrasImage{Saved(slot), slots_.at(static_cast<std::size_t>(slot)).bytes};
}

std::span<const std::uint8_t> BattleExtras::SavedBytes(int slot, const ExtraRegion& region) const {
	return std::span<const std::uint8_t>(slots_.at(static_cast<std::size_t>(slot)).bytes).subspan(region.offset, region.size);
}

} // namespace sfxt::game
