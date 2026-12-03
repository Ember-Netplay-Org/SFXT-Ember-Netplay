// Objects that record as the engine's record template does (src/game/battle/MementoStore.hxx, "THE RINGS, PER CLASS"),
// for the hash and the coverage audit: the key at KeyOffset made on the first record, one buffer laid out as
// GameMementoKey::Initialize lays it out (the mementos back to back, then the metadata), and each memento its own
// vftable word followed by a copy of the object's bytes +4 .. +MementoSize, so object byte o is memento byte o.
// Two options make a record disagree with the one before it, as the discovery mode looks for: `selfPointerAt` writes a
// pointer into the entry itself (as the fighter's component table does), `counterAt` a word every record bumps.
#pragma once

#include <cstring>
#include <vector>

#include "FakeBattle.hxx"

namespace sfxt_test {

template <std::size_t Size, std::size_t KeyOffset, std::size_t MementoSize> struct MementoObject : FakeObject<Size> {
	static_assert(MementoSize % 4 == 0 && MementoSize <= KeyOffset && KeyOffset + sizeof(GameMementoKey) <= Size,
	              "the memento copies the object's bytes before its key");
	static constexpr std::uint32_t kCapacity = 8;
	static constexpr std::uint32_t kMementoVtable = 0x0BADF00D;

	std::vector<std::uint8_t> buffer;
	std::uint32_t selfPointerAt = 0, counterAt = 0, records = 0;

	GameMementoKey& Key() { return *reinterpret_cast<GameMementoKey*>(this->bytes.data() + KeyOffset); }

	static int __fastcall Record(MementoObject* self, void*, MementoId* id) {
		GameMementoKey& key = self->Key();
		if (!key.mementoable) {
			const std::uint32_t bytes = kCapacity * (MementoSize + GameMementoKey::kMetadataEntryBytes);
			self->buffer.assign(bytes, 0);
			auto* metadata = reinterpret_cast<MementoRingEntry*>(self->buffer.data() + kCapacity * MementoSize);
			for (std::uint32_t i = 0; i < kCapacity; ++i) {
				metadata[i] = {0xFFFFFFFF, 0xFFFFFFFF, self->buffer.data() + i * MementoSize};
			}
			key = GameMementoKey{self, metadata, kCapacity, self->buffer.data(), bytes, 0};
		}
		MementoRingEntry& entry = key.metadata[key.next];
		entry.lo = id->lo;
		entry.hi = id->hi;
		auto* memento = static_cast<std::uint8_t*>(entry.memento);
		std::memcpy(memento, &kMementoVtable, 4);
		std::memcpy(memento + 4, self->bytes.data() + 4, MementoSize - 4);
		++self->records;
		if (self->selfPointerAt) {
			const auto inside = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(memento + 8));
			std::memcpy(memento + self->selfPointerAt, &inside, 4);
		}
		if (self->counterAt) std::memcpy(memento + self->counterAt, &self->records, 4);
		if (++key.next >= key.capacity) key.next = 0;
		return 0;
	}
	// A primary vftable whose slot 6 is the record (no restore: the hash and the audit never restore).
	static Vtable MakeVtable(FakeVtables& image) {
		return image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Record)});
	}
};

} // namespace sfxt_test
