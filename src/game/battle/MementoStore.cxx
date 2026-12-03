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

// Input::Detail::Director's ring (mementoKey.inputRecord's `cmp [ebx+2012Ch], 0`).
constexpr std::size_t kInputDetailKey = 0x2012C;

const GameMementoKey* KeyAt(const void* object, std::size_t offset) {
	return reinterpret_cast<const GameMementoKey*>(static_cast<const std::uint8_t*>(object) + offset);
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

void RecordObject(void* object, MementoId id) {
	CallSlot(object, kRecordSlot, id);
}

Vtable RingClassVtable(const BattleAddresses& a, std::size_t ringClass) {
	return ringClass < a.rings.count ? a.rings.items[ringClass].vtable : a.input.detailDirector;
}

ObjectRing RingOf(const BattleSystem& s, void* object) {
	const BattleAddresses& a = s.Addresses();
	if (s.Is(object, a.input.director)) {
		const std::uint8_t* detail = BattleSystem::InputDetailOf(object);
		if (!detail) return {};
		return {RingKind::Known, detail, InputRingClass(a), KeyAt(detail, kInputDetailKey)};
	}
	const std::span<const MementoRing> rings = a.rings.All();
	for (std::size_t i = 0; i < rings.size(); ++i) {
		if (s.Is(object, rings[i].vtable)) return {RingKind::Known, object, i, KeyAt(object, rings[i].key)};
	}
	return s.MementoClassOf(object) ? ObjectRing{RingKind::Unknown, object} : ObjectRing{};
}

DirectorKeys FindDirectorKeys(const BattleSystem& s) {
	DirectorKeys keys;
	s.ForEachDirector([&](void* director) {
		const ObjectRing ring = RingOf(s, director);
		if (ring.kind != RingKind::Known) return;
		assert(keys.count < keys.items.size() && "a battle has one director of each class");
		if (keys.count < keys.items.size()) keys.items[keys.count++] = {ring.holder, ring.key};
	});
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
