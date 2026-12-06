// A synthetic battle for the state graft's tests (src/game/battle): fake vftables in a fake "image" the address table
// resolves into, MSVC std::map nodes for the System's two object maps, objects as plain bytes, and memento rings that
// behave as the engine's do (EMBER_ROLLBACK_CORE.md section 2.2: made on the first record, append, newest first with the
// cursor rewound to just after the found entry, every id invalidated by a round restart). x86 only: the objects use the
// engine's 32-bit layouts, and the fake slots are __fastcall functions, which a thiscall caller calls the same way.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "game/BattleAddresses.hxx"
#include "game/battle/BattleObjects.hxx"
#include "test_support.hxx"

namespace sfxt_test {

using namespace sfxt::game;
static_assert(sizeof(void*) == 4, "the synthetic battle uses the engine's 32-bit layouts");

// The fake exe image: vftables at VAs from the preferred base, which Resolve(va, Image()) turns into these words.
class FakeVtables {
public:
	Vtable Add(std::initializer_list<const void*> slots) {
		const std::size_t at = used_;
		for (const void* slot : slots) words_[used_++] = slot;
		++used_; // a gap: no two vftables touch
		return Vtable{kPreferredBase + at * sizeof(void*)};
	}
	const void* Image() const { return words_.data(); }

private:
	std::array<const void*, 1024> words_{};
	std::size_t used_ = 4; // VA 0 stays "absent"
};

// An object: its bytes (the vftable word first) and nothing else the code under test sees.
template <std::size_t Size> struct FakeObject {
	alignas(16) std::array<std::uint8_t, Size> bytes{};

	void* Ptr() { return bytes.data(); }
	void SetVtable(Vtable v, const FakeVtables& image) {
		const auto resolved = reinterpret_cast<std::uintptr_t>(Resolve(v.va, image.Image()));
		std::memcpy(bytes.data(), &resolved, sizeof resolved);
	}
	template <class T> T Get(std::size_t offset) const {
		T value;
		std::memcpy(&value, bytes.data() + offset, sizeof value);
		return value;
	}
	template <class T> void Set(std::size_t offset, T value) { std::memcpy(bytes.data() + offset, &value, sizeof value); }
};

// The engine's ring, kept in an object's own key at `keyOffset` with its metadata and mementos (here: one state word
// per entry) beside it.
template <std::size_t Size, std::size_t KeyOffset, std::size_t StateOffset> struct RingObject : FakeObject<Size> {
	static constexpr std::size_t kCapacity = 64;
	std::array<MementoRingEntry, kCapacity> metadata{};
	std::array<std::uint32_t, kCapacity> mementos{};
	std::uint32_t capacity = 50;
	bool diedOnRestore = false; // slot 7 found no entry and ran the object's "not saved" rule

	GameMementoKey& Key() { return *reinterpret_cast<GameMementoKey*>(this->bytes.data() + KeyOffset); }
	std::uint32_t State() const { return this->template Get<std::uint32_t>(StateOffset); }
	void SetState(std::uint32_t v) { this->Set(StateOffset, v); }

	// Slot 6 (S 0x8D8430 as the design quotes it).
	static int __fastcall Record(RingObject* self, void*, MementoId* id) {
		GameMementoKey& key = self->Key();
		if (!key.mementoable) {
			const std::uint32_t bytes = self->capacity * (sizeof(std::uint32_t) + GameMementoKey::kMetadataEntryBytes);
			key = GameMementoKey{self, self->metadata.data(), self->capacity, self->mementos.data(), bytes, 0};
			for (MementoRingEntry& e : self->metadata) e = {0xFFFFFFFF, 0xFFFFFFFF, nullptr};
		}
		MementoRingEntry& entry = key.metadata[key.next];
		entry = {id->lo, id->hi, &self->mementos[key.next]};
		self->mementos[key.next] = self->State();
		if (++key.next >= key.capacity) key.next = 0;
		return 0;
	}
	// Slot 7 through FindById (S 0x47E2E0): newest first, the cursor rewound to just after the entry.
	static int __fastcall Restore(RingObject* self, void*, MementoId* id) {
		GameMementoKey& key = self->Key();
		for (std::uint32_t back = 1; key.mementoable && back <= key.capacity; ++back) {
			const std::uint32_t i = (key.next + key.capacity - back) % key.capacity;
			if (key.metadata[i].lo == id->lo && key.metadata[i].hi == id->hi) {
				key.next = (i + 1) % key.capacity;
				self->SetState(*static_cast<std::uint32_t*>(key.metadata[i].memento));
				return 1;
			}
		}
		self->diedOnRestore = true;
		return 0;
	}
	// Slot 5 at a round restart (Time::Director::vf5, S 0x823FE0): every id invalidated, the cursor at 0.
	void RoundRestart() {
		GameMementoKey& key = Key();
		for (std::uint32_t i = 0; key.mementoable && i < key.capacity; ++i) key.metadata[i].lo = key.metadata[i].hi = 0xFFFFFFFF;
		key.next = 0;
	}
	// A primary vftable with slot 6 and slot 7 (slots 0..5 unused here).
	static Vtable MakeVtable(FakeVtables& image) {
		return image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Record),
		                  reinterpret_cast<const void*>(&Restore)});
	}
};

// An MSVC std::map's nodes for a list of objects, as a right-leaning chain: its in-order walk visits them in list order.
class FakeMap {
public:
	FakeMap() { Set({}); }
	FakeMap(const FakeMap&) = delete;
	FakeMap& operator=(const FakeMap&) = delete;

	void Set(const std::vector<void*>& objects) {
		nodes_.assign(objects.size(), Node{});
		head_ = Node{};
		head_.isnil = 1;
		head_.left = head_.right = head_.parent = &head_;
		for (std::size_t i = 0; i < nodes_.size(); ++i) {
			Node& n = nodes_[i];
			n.left = &head_;
			n.right = i + 1 < nodes_.size() ? &nodes_[i + 1] : &head_;
			n.parent = i == 0 ? &head_ : &nodes_[i - 1];
			n.key = static_cast<std::uint32_t>(i);
			n.value = objects[i];
		}
		if (!nodes_.empty()) head_.left = head_.parent = &nodes_[0];
		Node* head = &head_;
		std::memcpy(manager_.data() + 36, &head, sizeof head);
	}
	void* Manager() { return manager_.data(); }

private:
	struct Node {
		Node* left;
		Node* parent;
		Node* right;
		std::uint32_t key;
		void* value;
		std::uint32_t spare;
		std::uint8_t color;
		std::uint8_t isnil;
	};
	static_assert(offsetof(Node, value) == 16 && offsetof(Node, isnil) == 25, "MSVC std::map node layout");
	std::vector<Node> nodes_;
	Node head_{};
	alignas(4) std::array<std::uint8_t, 64> manager_{};
};

// Battle::Detail::System: the two managers, the scene machine and the update control.
struct FakeSystem {
	// Two words the fake System's own vtable answers (the rest of its slots are null): vf9 "the battle finished" and vf10
	// "a SystemMessage is posted" (the game's own Restart goes through it: game/VersusRematch).
	static constexpr std::size_t kFinished = 0x58, kRestarts = 0x5C;
	static int __fastcall Finished(FakeObject<0x60>* self, void*) { return self->Get<std::uint32_t>(kFinished) ? 1 : 0; }
	static int __fastcall Post(FakeObject<0x60>* self, void*, const void*)
	{
		self->Set<std::uint32_t>(kRestarts, self->Get<std::uint32_t>(kRestarts) + 1);
		return 1;
	}

	FakeObject<0x60> system;
	FakeMap actors, directors;
	FakeObject<0x80> control;

	FakeSystem() {
		system.Set(0x14, actors.Manager());
		system.Set(0x1C, directors.Manager());
		system.Set(0x54, control.Ptr());
	}
	void SetMachine(void* machine) { system.Set(0x24, machine); }
	BattleSystem View(const BattleAddresses& a, const FakeVtables& image) { return BattleSystem(system.Ptr(), a, image.Image()); }
};

// The input director: Input::Director's +0x54 is its Detail::Director, whose +0x58 is the spawn clock and whose own ring
// key is at +0x2012C.
using FakeInputDetail = RingObject<0x20200, 0x2012C, 0xB4>;
struct FakeInput {
	using Outer = FakeObject<0x60>;
	Outer outer;
	FakeInputDetail detail;
	FakeInput() { outer.Set(0x54, detail.Ptr()); }
	std::int32_t Clock() const { return detail.Get<std::int32_t>(0x58); }
	void SetClock(std::int32_t clock) { detail.Set(0x58, clock); }

	// Input::Director's slots 6 and 7 hand the id to its Detail::Director.
	static int __fastcall Record(Outer* self, void*, MementoId* id) {
		return FakeInputDetail::Record(self->Get<FakeInputDetail*>(0x54), nullptr, id);
	}
	static int __fastcall Restore(Outer* self, void*, MementoId* id) {
		return FakeInputDetail::Restore(self->Get<FakeInputDetail*>(0x54), nullptr, id);
	}
	static Vtable MakeVtable(FakeVtables& image) {
		return image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Record),
		                  reinterpret_cast<const void*>(&Restore)});
	}
};

} // namespace sfxt_test
