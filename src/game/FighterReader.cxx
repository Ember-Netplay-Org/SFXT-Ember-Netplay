// A fighter as the frame meter reads it (FighterReader.hxx).
#include "FighterReader.hxx"

#include "battle/ActorTimers.hxx"
#include "battle/BattleObjects.hxx"

#include <intrin.h>

#include <cstring>

namespace sfxt::game {

namespace {

// Chara::Detail::Actor: its chara index (vf15: the Setting's chara record, side * 2 + member, as the launch writes them),
// its applied facing (vf17, written by S 0x8D54A0: 1 facing left), on point (vf29), its StateMachine shared_ptr;
// StateMachine: its current state.
constexpr std::size_t kCharaIndex = 0x1C30, kFacing = 0x1A90, kOnPoint = 0x1BCC, kStateMachine = 0x3690, kCurrentState = 8;
// Battle::Action::Component: the action engine (Action::Component vf85, S 0x4794B0: this[352]); Action::Engine: its
// state (Action::Component vf5, S 0x80B570: `*(engine + 4)`); the state: the script, its number, its frame (16.16;
// S 0x809210, S 0x80A970).
constexpr std::size_t kActionEngine = 0x580, kEngineState = 4, kStateScript = 0x18, kStateAction = 0x2C, kStateFrame = 0x30;
// What a script's commands may span: a whole bank's file is smaller.
constexpr std::size_t kMostScriptBytes = 0x10000;
constexpr int kMostGroups = 64, kMostCommands = 256;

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

// The component getter: a shared_ptr {object, control block} written to `out` (EngineCalls.cxx).
using ComponentGetter = void*(__stdcall*)(void** out, void* fighter);

} // namespace

const char* Describe(FighterState state) {
	static constexpr const char* kNames[kFighterStates] = {"stand", "crouch", "stand to crouch", "crouch to stand", "takeoff", "jump",
		"landing", "turn standing", "turn crouching", "turn walking", "forward", "backward", "dash", "backdash", "guard pose standing",
		"guard pose crouching", "blockstun", "skill", "hit", "blow", "bound", "down", "rise", "rise forward", "rise back", "sequence",
		"cross assault", "ring in", "ring out"};
	return kNames[static_cast<std::size_t>(state)];
}

std::optional<ActionScript> ReadActionScript(const std::uint8_t* script, std::size_t size) {
	if (!script || size < 0x20) return std::nullopt;
	ActionScript read;
	read.interrupt = At<std::int16_t>(script, 4);
	read.total = At<std::int16_t>(script, 6);
	const auto groups = At<std::int32_t>(script, 0x18);
	const auto first = At<std::int32_t>(script, 0x1C);
	if (groups < 0 || groups > kMostGroups) return std::nullopt;
	if (groups == 0) return read;
	if (first <= 0 || static_cast<std::size_t>(first) + 12u * static_cast<std::size_t>(groups) > size) return std::nullopt;
	for (int g = 0; g < groups; ++g) {
		const std::size_t group = static_cast<std::size_t>(first) + 12u * static_cast<std::size_t>(g);
		if (At<std::int8_t>(script, group) != kAttackBoxCommand) continue;
		const int count = At<std::int16_t>(script, group + 2);
		const auto ranges = At<std::int32_t>(script, group + 4), records = At<std::int32_t>(script, group + 8);
		if (count <= 0) continue;
		if (count > kMostCommands || ranges <= 0 || records <= 0) return std::nullopt;
		const std::size_t rangeAt = group + static_cast<std::size_t>(ranges), recordAt = group + static_cast<std::size_t>(records);
		if (rangeAt + 4u * static_cast<std::size_t>(count) > size || recordAt + kAttackRecordBytes * static_cast<std::size_t>(count) > size)
			return std::nullopt;
		for (int c = 0; c < count; ++c) {
			if (At<std::int8_t>(script, recordAt + kAttackRecordBytes * static_cast<std::size_t>(c) + kAttackKind) == kNoAttackKind) continue;
			const ActionWindow window{At<std::int16_t>(script, rangeAt + 4u * static_cast<std::size_t>(c)),
				At<std::int16_t>(script, rangeAt + 4u * static_cast<std::size_t>(c) + 2)};
			if (window.end > window.start) read.attacks.push_back(window);
		}
	}
	return read;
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

// Once per fighter per battle. The getter adds a reference to the component; the fighter holds its own for the battle,
// so the one added is given back at once.
const std::uint8_t* FighterReader::ActionComponentOf(void* actor) {
	for (const auto& [known, component] : actions_)
		if (known == actor) return component;
	const Code& getter = addresses_->components.actionComponent;
	const std::uint8_t* component = nullptr;
	if (getter.Present()) {
		void* got[2] = {};
		reinterpret_cast<ComponentGetter>(Resolve(getter.va, image_))(got, actor);
		if (got[1]) _InterlockedDecrement(reinterpret_cast<volatile long*>(static_cast<std::uint8_t*>(got[1]) + 4));
		component = static_cast<const std::uint8_t*>(got[0]);
	}
	actions_.emplace_back(actor, component);
	return component;
}

ActionFrame FighterReader::MoveOf(void* actor) {
	ActionFrame move;
	const std::uint8_t* component = ActionComponentOf(actor);
	const auto* engine = component ? At<const std::uint8_t*>(component, kActionEngine) : nullptr;
	const auto* state = engine ? At<const std::uint8_t*>(engine, kEngineState) : nullptr;
	const auto* script = state ? At<const std::uint8_t*>(state, kStateScript) : nullptr;
	if (!script) return move;
	std::optional<ActionScript> read = ReadActionScript(script, kMostScriptBytes);
	if (!read) return move;
	move.valid = true;
	move.action = At<std::int32_t>(state, kStateAction);
	move.frame = static_cast<float>(At<std::int32_t>(state, kStateFrame)) / 65536.f;
	move.script = std::move(*read);
	return move;
}

FighterFrames FighterReader::Read(void* system) {
	FighterFrames frames;
	const BattleSystem battle(system, *addresses_, image_);
	battle.ForEachActor([&](void* actor) {
		if (battle.Is(actor, addresses_->objects.projectileActor)) {
			++frames.projectiles;
			return;
		}
		if (!battle.Is(actor, addresses_->objects.charaActor) || !At<std::uint32_t>(actor, kOnPoint)) return;
		const std::uint32_t side = At<std::uint32_t>(actor, kCharaIndex) / 2;
		const std::optional<FighterState> state = StateOf(actor);
		if (side > 1 || !state) return;
		FighterFrame& frame = frames.sides[side];
		frame.valid = true;
		frame.state = *state;
		frame.frozen = At<std::uint32_t>(actor, net::kActorExpired) == 0;
		frame.facingLeft = At<std::uint32_t>(actor, kFacing) == 1;
		frame.actor = actor;
		frame.move = MoveOf(actor);
	});
	return frames;
}

} // namespace sfxt::game
