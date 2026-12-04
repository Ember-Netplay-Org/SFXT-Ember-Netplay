// A fighter as the frame meter reads it (FighterReader.hxx).
#include "FighterReader.hxx"

#include "battle/ActorTimers.hxx"
#include "battle/BattleObjects.hxx"

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <cstring>

namespace sfxt::game {

namespace {

// Chara::Detail::Actor: its chara index (vf15: the Setting's chara record, side * 2 + member, as the launch writes them),
// its applied facing (vf17, written by S 0x8D54A0: 1 facing left), on point (vf29), its StateMachine shared_ptr;
// StateMachine: its current state.
constexpr std::size_t kCharaIndex = 0x1C30, kFacing = 0x1A90, kOnPoint = 0x1BCC, kStateMachine = 0x3690, kCurrentState = 8;
// An action component's engine, as the game's own Action::Component methods get it (S 0x478820): while the component
// has one (+0x18), its vf85 hands out the engine's shared_ptr (a fighter's: this[352], S 0x4794B0; a projectile's
// component keeps it elsewhere, so it is asked, never read at a fixed place). Action::Engine: its state (Action::Component
// vf5, S 0x80B570: `*(engine + 4)`); the state: the script, its number, its frame (16.16; S 0x809210, S 0x80A970).
constexpr std::size_t kComponentHasEngine = 0x18, kEngineSlot = 85;
constexpr std::size_t kEngineState = 4, kStateScript = 0x18, kStateAction = 0x2C, kStateFrame = 0x30;
// The action component's mirror flag (Battle::Action::Component vf4: this[262]; S 0x8D54A0 sets it with the facing):
// the boxes are mirrored about their points. A fighter's points (+0xB80.., 40 world points from its bones, S 0x8D1EC0):
// +0xD40 is the one the game takes as its position (S 0x8B83F0), +0xB80 the first; a projectile's position, +0xF0 (vf13,
// vf14, S 0x4985D0). View::Director: the view and projection matrices.
constexpr std::size_t kActionMirror = 0x418, kPointA = 0xD40, kPointB = 0xB80, kProjectilePoint = 0xF0;
// A projectile's owner: the projectile's vf15 returns +0xB4 (S 0x57BED0, as the fighter's vf15 returns its chara index
// +0x1C30), which the fighter's projectile Manager writes as it hands a pooled projectile out (Manager vf17 S 0x887E80:
// +0xB4 = Manager vf11, its +0x58, the index the Manager was made with; a projectile is made with -1 there, S 0xB552A0).
// Whether it is out: +0x124, which its vf22 returns (S 0x498600), set as it starts (vf24 S 0xB55070) and cleared as it
// ends (S 0xB54F70: its DeadState's update S 0x8873C0, and the Manager taking it back, vf18 S 0x888500).
constexpr std::size_t kProjectileOwner = 0xB4, kProjectileActive = 0x124;
constexpr std::size_t kDirectorView = 0x70, kDirectorProjection = 0xB0;
// What a script's commands may span: a whole bank's file is smaller.
constexpr std::size_t kMostScriptBytes = 0x10000;

// The bytes from `at` that can be read: to the end of its committed, readable region (a script lies in its bank's
// file, loaded whole), at most kMostScriptBytes. ReadActionScript reads nothing past them.
std::size_t ReadableBytes(const void* at) {
	MEMORY_BASIC_INFORMATION region{};
	if (!VirtualQuery(at, &region, sizeof region) || region.State != MEM_COMMIT) return 0;
	const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
	if (!(region.Protect & readable) || (region.Protect & PAGE_GUARD)) return 0;
	const auto end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
	return (std::min)(kMostScriptBytes, static_cast<std::size_t>(end - reinterpret_cast<std::uintptr_t>(at)));
}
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
using EngineGetter = void*(__thiscall*)(const void* component, void** out);

// A shared_ptr's object, its reference given back at once: its owner holds its own for as long as we read it.
const std::uint8_t* Borrowed(void* const (&shared)[2]) {
	if (shared[1]) _InterlockedDecrement(reinterpret_cast<volatile long*>(static_cast<std::uint8_t*>(shared[1]) + 4));
	return static_cast<const std::uint8_t*>(shared[0]);
}

const std::uint8_t* EngineOf(const std::uint8_t* component) {
	if (!component || !At<std::uint32_t>(component, kComponentHasEngine)) return nullptr;
	void* engine[2] = {};
	const auto slot = (*reinterpret_cast<void* const* const*>(component))[kEngineSlot];
	reinterpret_cast<EngineGetter>(slot)(component, engine);
	return Borrowed(engine);
}

} // namespace

const char* Describe(FighterState state) {
	static constexpr const char* kNames[kFighterStates] = {"stand", "crouch", "stand to crouch", "crouch to stand", "takeoff", "jump",
		"landing", "turn standing", "turn crouching", "turn walking", "forward", "backward", "dash", "backdash", "guard pose standing",
		"guard pose crouching", "blockstun", "skill", "hit", "blow", "bound", "down", "rise", "rise forward", "rise back", "sequence",
		"cross assault", "ring in", "ring out"};
	return kNames[static_cast<std::size_t>(state)];
}

std::optional<std::uint8_t> SideOfCharaIndex(std::uint32_t index) {
	constexpr std::uint32_t kCharaIndices = 4; // two sides of two fighters
	if (index >= kCharaIndices) return std::nullopt;
	return static_cast<std::uint8_t>(index / 2);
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
		const int type = At<std::int8_t>(script, group);
		if (type != kAttackBoxCommand && type != kHurtBoxCommand) continue;
		const bool attack = type == kAttackBoxCommand;
		const std::size_t recordBytes = attack ? kAttackRecordBytes : kHurtRecordBytes;
		const int count = At<std::int16_t>(script, group + 2);
		const auto ranges = At<std::int32_t>(script, group + 4), records = At<std::int32_t>(script, group + 8);
		if (count <= 0) continue;
		if (count > kMostCommands || ranges <= 0 || records <= 0) return std::nullopt;
		const std::size_t rangeAt = group + static_cast<std::size_t>(ranges), recordAt = group + static_cast<std::size_t>(records);
		if (rangeAt + 4u * static_cast<std::size_t>(count) > size || recordAt + recordBytes * static_cast<std::size_t>(count) > size)
			return std::nullopt;
		for (int c = 0; c < count; ++c) {
			const std::size_t record = recordAt + recordBytes * static_cast<std::size_t>(c);
			const ActionWindow window{At<std::int16_t>(script, rangeAt + 4u * static_cast<std::size_t>(c)),
				At<std::int16_t>(script, rangeAt + 4u * static_cast<std::size_t>(c) + 2)};
			if (window.end <= window.start) continue;
			const int kind = attack ? At<std::int8_t>(script, record + kAttackKind) : 0;
			read.boxes.push_back({window, attack, kind, At<float>(script, record), At<float>(script, record + 4), At<float>(script, record + 8),
				At<float>(script, record + 12), At<std::int16_t>(script, record + 0x10) != 0, At<std::int16_t>(script, record + 0x12) != 0});
			if (attack && kind != kNoAttackKind) read.attacks.push_back(window);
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

// Once per fighter per battle, once it has one (a fighter read before its component exists is asked again). The getter
// adds a reference to the component; the fighter holds its own for the battle, so the one added is given back at once.
const std::uint8_t* FighterReader::ActionComponentOf(const void* actor) {
	for (const auto& [known, component] : actions_)
		if (known == actor) return component;
	const Code& getter = addresses_->components.actionComponent;
	const std::uint8_t* component = nullptr;
	if (getter.Present()) {
		void* got[2] = {};
		reinterpret_cast<ComponentGetter>(Resolve(getter.va, image_))(got, const_cast<void*>(actor)); // the getter writes nothing of it
		component = Borrowed(got);
	}
	if (component) actions_.emplace_back(actor, component);
	return component;
}

ActionFrame FighterReader::MoveOf(void* actor) {
	ActionFrame move;
	const std::uint8_t* component = ActionComponentOf(actor);
	const std::uint8_t* engine = EngineOf(component);
	const auto* state = engine ? At<const std::uint8_t*>(engine, kEngineState) : nullptr;
	const auto* script = state ? At<const std::uint8_t*>(state, kStateScript) : nullptr;
	if (!script) return move;
	std::optional<ActionScript> read = ReadActionScript(script, ReadableBytes(script));
	if (!read) return move;
	move.valid = true;
	move.action = At<std::int32_t>(state, kStateAction);
	move.frame = static_cast<float>(At<std::int32_t>(state, kStateFrame)) / 65536.f;
	move.script = std::move(*read);
	return move;
}

void FighterReader::PlaceBoxes(const void* actor, const ActionFrame& move, std::size_t a, std::size_t b, std::uint8_t side,
	std::vector<WorldBox>& out) {
	const std::uint8_t* component = ActionComponentOf(actor);
	if (!move.valid || !component) return;
	const bool mirror = At<std::uint32_t>(component, kActionMirror) != 0;
	const int frame = static_cast<int>(move.frame);
	const float ax = At<float>(actor, a), ay = At<float>(actor, a + 4), az = At<float>(actor, a + 8);
	const float bx = At<float>(actor, b), by = At<float>(actor, b + 4);
	for (const ScriptBox& box : move.script.boxes) {
		if (frame < box.frames.start || frame >= box.frames.end) continue;
		const float originX = box.xFromA ? ax : bx, originY = box.yFromA ? ay : by;
		WorldBox placed;
		placed.x = mirror ? originX - (box.x + box.width) : originX + box.x;
		placed.y = originY + box.y;
		placed.width = box.width;
		placed.height = box.height;
		placed.z = az;
		placed.attack = box.attack;
		placed.kind = box.kind;
		placed.side = side;
		out.push_back(placed);
	}
}

FighterFrames FighterReader::Read(void* system) {
	FighterFrames frames;
	const BattleSystem battle(system, *addresses_, image_);
	battle.ForEachActor([&](void* actor) {
		if (battle.Is(actor, addresses_->objects.projectileActor)) {
			if (!At<std::uint32_t>(actor, kProjectileActive)) return; // in the pool: gone, its script still playing
			const ActionFrame projectile = MoveOf(actor);
			if (!projectile.valid || projectile.action < 0) return;
			const std::uint32_t owner = At<std::uint32_t>(actor, kProjectileOwner);
			frames.projectiles.push_back({actor, projectile.action, projectile.frame, owner});
			// Its boxes are its owner's side's; a projectile with no owner (not handed out) draws none.
			if (const std::optional<std::uint8_t> side = SideOfCharaIndex(owner))
				PlaceBoxes(actor, projectile, kProjectilePoint, kProjectilePoint, *side, frames.boxes);
			return;
		}
		if (!battle.Is(actor, addresses_->objects.charaActor) || !At<std::uint32_t>(actor, kOnPoint)) return;
		const std::optional<std::uint8_t> side = SideOfCharaIndex(At<std::uint32_t>(actor, kCharaIndex));
		const std::optional<FighterState> state = StateOf(actor);
		if (!side || !state) return;
		FighterFrame& frame = frames.sides[*side];
		frame.valid = true;
		frame.state = *state;
		frame.frozen = At<std::uint32_t>(actor, net::kActorExpired) == 0;
		frame.facingLeft = At<std::uint32_t>(actor, kFacing) == 1;
		frame.actor = actor;
		frame.move = MoveOf(actor);
		PlaceBoxes(actor, frame.move, kPointA, kPointB, *side, frames.boxes);
	});
	battle.ForEachDirector([&](void* director) {
		if (!battle.Is(director, addresses_->objects.viewDirector)) return;
		frames.camera.valid = true;
		std::memcpy(frames.camera.view.data(), static_cast<const std::uint8_t*>(director) + kDirectorView, sizeof frames.camera.view);
		std::memcpy(frames.camera.projection.data(), static_cast<const std::uint8_t*>(director) + kDirectorProjection, sizeof frames.camera.projection);
	});
	return frames;
}

} // namespace sfxt::game
