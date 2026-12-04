// A fighter as the frame meter reads it (FighterReader.hxx).
#include "FighterReader.hxx"

#include "battle/ActorTimers.hxx"
#include "battle/BattleObjects.hxx"

#include <cstring>

namespace sfxt::game {

namespace {

// Chara::Detail::Actor: on point (vf29), its side (vf17), its StateMachine shared_ptr; StateMachine: its current state.
constexpr std::size_t kOnPoint = 0x1BCC, kSide = 0x1A90, kStateMachine = 0x3690, kCurrentState = 8;

template <class T> T At(const void* object, std::size_t offset) {
	T value;
	std::memcpy(&value, static_cast<const std::uint8_t*>(object) + offset, sizeof value);
	return value;
}

// The table's rows in FighterState's order.
std::array<Vtable, kFighterStates> StateRows(const BattleAddresses& a) {
	const auto& s = a.fighterStates;
	return {s.stand, s.crouch, s.standToCrouch, s.crouchToStand, s.takeoff, s.jump, s.landing, s.turnStand, s.turnCrouch, s.turnWalk,
		s.forward, s.backward, s.dash, s.backdash, s.guardStand, s.guardCrouch, s.guard, s.skill, s.hit, s.blow, s.bound, s.down,
		s.riseNeutral, s.riseForward, s.riseBack, s.sequence, s.assault, s.ringIn, s.ringOut};
}

} // namespace

const char* Describe(FighterState state) {
	static constexpr const char* kNames[kFighterStates] = {"stand", "crouch", "stand to crouch", "crouch to stand", "takeoff", "jump",
		"landing", "turn standing", "turn crouching", "turn walking", "forward", "backward", "dash", "backdash", "guard pose standing",
		"guard pose crouching", "blockstun", "skill", "hit", "blow", "bound", "down", "rise", "rise forward", "rise back", "sequence",
		"cross assault", "ring in", "ring out"};
	return kNames[static_cast<std::size_t>(state)];
}

FighterReader::FighterReader(const BattleAddresses& addresses, const void* image) : addresses_(&addresses), image_(image) {
	const std::array<Vtable, kFighterStates> rows = StateRows(addresses);
	for (std::size_t i = 0; i < kFighterStates; ++i)
		states_[i] = rows[i].Present() ? reinterpret_cast<std::uintptr_t>(Resolve(rows[i].va, image)) : 0;
}

std::optional<FighterState> FighterReader::StateOf(const void* actor) const {
	const auto* machine = At<const void*>(actor, kStateMachine);
	const auto* state = machine ? At<const void*>(machine, kCurrentState) : nullptr;
	if (!state) return std::nullopt;
	const auto vftable = At<std::uintptr_t>(state, 0);
	for (std::size_t i = 0; i < kFighterStates; ++i)
		if (states_[i] && states_[i] == vftable) return static_cast<FighterState>(i);
	return std::nullopt;
}

std::array<FighterFrame, 2> FighterReader::Read(void* system) const {
	std::array<FighterFrame, 2> frames{};
	const BattleSystem battle(system, *addresses_, image_);
	battle.ForEachActor([&](void* actor) {
		if (!battle.Is(actor, addresses_->objects.charaActor) || !At<std::uint32_t>(actor, kOnPoint)) return;
		const std::uint32_t side = At<std::uint32_t>(actor, kSide);
		const std::optional<FighterState> state = StateOf(actor);
		if (side > 1 || !state) return;
		FighterFrame& frame = frames[side];
		frame.valid = true;
		frame.state = *state;
		frame.frozen = At<std::uint32_t>(actor, net::kActorExpired) == 0;
		frame.actor = actor;
	});
	return frames;
}

} // namespace sfxt::game
