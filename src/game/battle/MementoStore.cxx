#include "game/battle/MementoStore.hxx"

#include <cassert>

namespace sfxt::game {
namespace {

// IMementoable's two slots on every battle object: record into the object's ring, restore from it.
using SlotFn = int(__thiscall*)(void* self, MementoId* id);
constexpr std::size_t kRecordSlot = 6, kRestoreSlot = 7;

void CallSlot(void* object, std::size_t slot, FrameKey key) {
	MementoId id = key;
	reinterpret_cast<SlotFn>((*static_cast<void***>(object))[slot])(object, &id);
}

using Objects = decltype(BattleAddresses::objects);
struct KeyRow {
	Vtable Objects::*vtable;
	std::size_t key;
};
constexpr KeyRow kDirectorKeys[] = {
	{&Objects::timeDirector, 0x58},     {&Objects::matchDirector, 0x1CC},    {&Objects::rankDirector, 0x118},
	{&Objects::replayDirector, 0x68},   {&Objects::trainingDirector, 0x1DC}, {&Objects::viewDirector, 0x11C},
	{&Objects::blackOutDirector, 0x80},
};
constexpr std::size_t kInputDetailKey = 0x2012C;

GameMementoKey* KeyAt(void* object, std::size_t offset) {
	return reinterpret_cast<GameMementoKey*>(static_cast<std::uint8_t*>(object) + offset);
}

} // namespace

FrameKey RecordMementos(const BattleSystem& s, std::uint32_t ggpoFrame) {
	const FrameKey key = FrameKeyAfterUpdate(ggpoFrame, s.SpawnClock());
	s.ForEachObject([&](void* object) { CallSlot(object, kRecordSlot, key); });
	return key;
}

MementoRestore RestoreMementos(const BattleSystem& s, FrameKey key) {
	MementoRestore restore;
	const Vtable sound = s.Addresses().objects.soundActor;
	s.ForEachObject([&](void* object) {
		if (s.Is(object, sound)) {
			restore.soundActorSkipped = true;
			return;
		}
		CallSlot(object, kRestoreSlot, key);
		++restore.objects;
	});
	return restore;
}

DirectorKeys FindDirectorKeys(const BattleSystem& s) {
	DirectorKeys keys;
	const auto add = [&](void* director, GameMementoKey* key) {
		assert(keys.count < keys.items.size() && "a battle has one director of each class");
		if (keys.count < keys.items.size()) keys.items[keys.count++] = {director, key};
	};
	s.ForEachDirector([&](void* director) {
		for (const KeyRow& row : kDirectorKeys) {
			if (s.Is(director, s.Addresses().objects.*row.vtable)) add(director, KeyAt(director, row.key));
		}
	});
	if (std::uint8_t* detail = s.InputDetail()) add(detail, KeyAt(detail, kInputDetailKey));
	return keys;
}

const char* Describe(RingStatus status) {
	switch (status) {
	case RingStatus::Ok: return "every director's memento ring is made and deep enough";
	case RingStatus::NoDirectors: return "the battle has no director whose memento ring is known";
	case RingStatus::Uninitialised: return "a director's memento ring was not made by the record";
	case RingStatus::TooShallow: return "a director's memento ring is too shallow for GGPO's rollbacks";
	}
	return "";
}

RingCheck CheckMementoRings(const BattleSystem& s) {
	const DirectorKeys keys = FindDirectorKeys(s);
	if (keys.count == 0) return {RingStatus::NoDirectors};
	for (const DirectorKey& k : keys) {
		const std::uintptr_t vtable = BattleSystem::VtableOf(k.director);
		if (!k.key->Initialised()) return {RingStatus::Uninitialised, vtable, 0};
		if (k.key->capacity < kMinimumRingDepth) return {RingStatus::TooShallow, vtable, k.key->capacity};
	}
	return {};
}

bool MementosHold(const BattleSystem& s, FrameKey key) {
	const DirectorKeys keys = FindDirectorKeys(s);
	if (keys.count == 0) return false;
	for (const DirectorKey& k : keys) {
		if (!k.key->Newest(key)) return false;
	}
	return true;
}

} // namespace sfxt::game
