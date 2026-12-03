#include "game/battle/BattleObjects.hxx"

namespace sfxt::game {
namespace {

// The update control struct and the scene machine, as System::Update (S 0x831140) reads them.
constexpr std::size_t kFlowMachine = 0x24, kControl = 0x54;
// Input::Director +0x54 is its Detail::Director; the Detail::Director's current input frame is at +0x58 (BATTLE_INPUT.md
// section 3; ActorMediator slot 19 reads exactly these two words).
constexpr std::size_t kInputDetail = 0x54, kInputFrame = 0x58;

template <class T> T At(const std::uint8_t* base, std::size_t offset) {
	return *reinterpret_cast<const T*>(base + offset);
}

} // namespace

const MementoRingEntry* GameMementoKey::Newest(MementoId id) const {
	if (!Initialised()) return nullptr;
	for (std::uint32_t back = 1; back <= capacity; ++back) {
		const MementoRingEntry& entry = metadata[(next + capacity - back) % capacity];
		if (entry.lo == id.lo && entry.hi == id.hi) return &entry;
	}
	return nullptr;
}

std::span<const std::uint8_t> GameMementoKey::JustRecorded(MementoId id) const {
	if (!Initialised()) return {};
	const MementoRingEntry& last = metadata[(next + capacity - 1) % capacity];
	if (last.lo != id.lo || last.hi != id.hi) return {};
	return {static_cast<const std::uint8_t*>(last.memento), MementoSize()};
}

BattleSystem::BattleSystem(void* system, const BattleAddresses& addresses, const void* image)
	: system_(static_cast<std::uint8_t*>(system)), addresses_(&addresses), image_(image) {}

std::uintptr_t BattleSystem::Resolved(Vtable v) const {
	return v.Present() ? reinterpret_cast<std::uintptr_t>(Resolve(v.va, image_)) : 0;
}

void* BattleSystem::Find(Vtable v) const {
	void* found = nullptr;
	ForEachObject([&](void* object) {
		if (!found && Is(object, v)) found = object;
	});
	return found;
}

bool BattleSystem::Contains(const void* object, std::uintptr_t vtable) const {
	bool found = false;
	ForEachObject([&](void* live) { found |= live == object && VtableOf(live) == vtable; });
	return found;
}

std::optional<MementoClass> BattleSystem::MementoClassOf(const void* object) const {
	const std::uintptr_t vtable = VtableOf(object);
	for (std::size_t i = 0; i < addresses_->objects.mementoCount; ++i) {
		const MementoEntry& row = addresses_->objects.mementos[i];
		if (reinterpret_cast<std::uintptr_t>(Resolve(row.vftable, image_)) == vtable) return MementoClass{i, row.offset};
	}
	return std::nullopt;
}

std::uint8_t* BattleSystem::FlowMachine() const {
	return At<std::uint8_t*>(system_, kFlowMachine);
}

std::uint8_t* BattleSystem::Control() const {
	return At<std::uint8_t*>(system_, kControl);
}

std::uint32_t BattleSystem::ControlWord(std::size_t index) const {
	const std::uint8_t* control = Control();
	return control ? At<std::uint32_t>(control, index * sizeof(std::uint32_t)) : 0;
}

std::uint8_t* BattleSystem::InputDetail() const {
	const void* director = Find(addresses_->input.director);
	return director ? InputDetailOf(director) : nullptr;
}

std::uint8_t* BattleSystem::InputDetailOf(const void* inputDirector) {
	return At<std::uint8_t*>(static_cast<const std::uint8_t*>(inputDirector), kInputDetail);
}

std::int32_t BattleSystem::SpawnClock() const {
	const std::uint8_t* detail = InputDetail();
	return detail ? At<std::int32_t>(detail, kInputFrame) : -1;
}

const std::uint8_t* BattleSystem::Manager(std::size_t at) const {
	return At<const std::uint8_t*>(system_, at);
}

// The in-order successor of an MSVC std::map node (the map's own iterator increment).
const std::uint8_t* BattleSystem::Next(const std::uint8_t* node) {
	const auto nil = [](const std::uint8_t* n) { return n[25] != 0; };
	const auto left = [](const std::uint8_t* n) { return Word<const std::uint8_t*>(n, 0); };
	const auto parent = [](const std::uint8_t* n) { return Word<const std::uint8_t*>(n, 4); };
	const auto right = [](const std::uint8_t* n) { return Word<const std::uint8_t*>(n, 8); };
	if (!nil(right(node))) {
		node = right(node);
		while (!nil(left(node))) node = left(node);
		return node;
	}
	const std::uint8_t* up = parent(node);
	while (!nil(up) && node == right(up)) {
		node = up;
		up = parent(up);
	}
	return up;
}

} // namespace sfxt::game
