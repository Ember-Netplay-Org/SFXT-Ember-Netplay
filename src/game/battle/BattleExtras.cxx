#include "game/battle/BattleExtras.hxx"

#include <algorithm>
#include <cstring>

#include "game/battle/ActorTimers.hxx"
#include "game/battle/FighterTail.hxx"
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
// E11: Battle::ReplayIO's four slots ({+0x10 + 0x94 i}, state +0x8C: 0 idle, 1 record, 2 play).
constexpr std::size_t kReplaySlots = 0x10, kReplaySlotSize = 0x94, kReplaySlotCount = 4, kReplayState = 0x8C;

std::uint8_t* Bytes(void* object) {
	return static_cast<std::uint8_t*>(object);
}

bool ReplayRecording(const std::uint8_t* io) {
	if (!io) return false;
	for (std::size_t slot = 0; slot < kReplaySlotCount; ++slot) {
		std::uint32_t state;
		std::memcpy(&state, io + kReplaySlots + slot * kReplaySlotSize + kReplayState, sizeof state);
		if (state != 0) return true;
	}
	return false;
}

// IMementoable slot 0: the size of the object's memento, which bounds the seed scan (FRaccie's rule).
std::size_t MementoSize(void* object, std::size_t mementoable) {
	void* subobject = Bytes(object) + mementoable;
	return static_cast<std::size_t>(reinterpret_cast<int(__thiscall*)(void*)>((*static_cast<void***>(subobject))[0])(subobject));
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
	seedClasses_.assign(s.Addresses().objects.mementoCount, SeedClass{});
	return ExtrasBind::Bound;
}

void BattleExtras::Unbind() {
	fixed_.clear();
	fixedBytes_ = 0;
	slots_.clear();
	seedClasses_.clear();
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
	if (ReplayRecording(engine_->ReplayRecorder())) return ExtrasBind::ReplayRecording;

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
	});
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
		if (fits) fits = AppendSeeds(slot, s, object);
	});
	if (!fits) return ExtrasSave::TooManyRegions;
	slot.complete = true;
	return ExtrasSave::Saved;
}

bool BattleExtras::AppendSeeds(Slot& slot, const BattleSystem& s, void* object) {
	const std::optional<MementoClass> memento = s.MementoClassOf(object);
	if (!memento) return true;
	const auto emRandom = static_cast<std::uint32_t>(s.Resolved(s.Addresses().rng.emRandom));
	const SeedClass& seeds = SeedsOf(s, object, *memento);
	for (std::size_t i = 0; i < seeds.count; ++i) {
		auto* seed = reinterpret_cast<std::uint32_t*>(Bytes(object) + seeds.offsets[i]);
		if (net::IsSeed(seed, emRandom) &&
		    !Append(slot, ExtraPart::Seed, RegionKind::EmbeddedSeed, object, reinterpret_cast<std::uint8_t*>(seed), sizeof *seed)) {
			return false;
		}
	}
	return true;
}

// The seed offsets of a memento class, found once per battle by scanning its first instance for the EmRandom vftable
// within its memento's size, kept where every instance has one. An instance may lose one later: the IsSeed check decides
// per word at every save and restore.
const BattleExtras::SeedClass& BattleExtras::SeedsOf(const BattleSystem& s, void* object, const MementoClass& memento) {
	SeedClass& seeds = seedClasses_.at(memento.index);
	if (seeds.scanned) return seeds;
	seeds.scanned = true;
	const auto emRandom = static_cast<std::uint32_t>(s.Resolved(s.Addresses().rng.emRandom));
	const std::size_t size = std::min<std::size_t>(MementoSize(object, memento.offset), 0xFFFF); // offsets are 16-bit
	const auto precededByEmRandom = [&](void* instance, std::size_t seed) {
		std::uint32_t word;
		std::memcpy(&word, Bytes(instance) + seed - 4, sizeof word);
		return word == emRandom;
	};
	for (std::size_t o = 0; o + 8 <= size && seeds.count < kSeedsPerClass; o += 4) {
		if (precededByEmRandom(object, o + 4)) seeds.offsets[seeds.count++] = static_cast<std::uint16_t>(o + 4);
	}
	// An offset is the class's only if every instance has the EmRandom there: the scan reaches past the object (a memento
	// can be larger than its object) into heap blocks whose leftovers differ per process (a desktop run found stale
	// EmRandom vftables after 7 of 16 projectiles, which became seeds no copy shared: EMBER_DETERMINISM.md C6).
	s.ForEachObject([&](void* instance) {
		const std::optional<MementoClass> other = s.MementoClassOf(instance);
		if (!other || other->index != memento.index) return;
		const auto kept = std::remove_if(seeds.offsets.begin(), seeds.offsets.begin() + seeds.count,
		                                 [&](std::uint16_t seed) { return !precededByEmRandom(instance, seed); });
		seeds.count = static_cast<std::uint8_t>(kept - seeds.offsets.begin());
	});
	return seeds;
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
		case RegionKind::Plain: std::memcpy(r.at, saved, r.size); break;
		case RegionKind::FighterTail:
			net::RestoreFighterTail(r.at, saved, r.size, [&](const net::LiveWords&) { ++result.liveWordsKept; });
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
