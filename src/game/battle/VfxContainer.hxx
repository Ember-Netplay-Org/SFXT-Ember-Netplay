#pragma once

// XG::SFTK::Battle::Vfx::Impl::Container, as the game lays it out: the one typed view the rollback core reads and writes
// it through (VfxBookkeeping, VfxCensus). Both builds share the layout. IDA, Steam: the constructor Vfx_Container_ctor
// (S 0x87D7E0), the spawn (slot 11, S 0x87C960), the reclaim "VfxDelete" (slot 14, S 0x87B720), the listing of spawned
// objects (S 0x87D590, slots 17 and 20), the kill-all (slot 23, S 0x87C5A0) and the memento's record (S 0x87B640, which
// copies the arena only: everything else here is in no memento).
//
//   +0x58   kind (int): a non-zero kind alternates the list a new object joins
//   +0x64   every object of the container, 128 shared_ptrs {object, control} in arena order (the owners for its life)
//   +0x464  the free-slot stack, 128 shared_ptrs; the free region is [next free, capacity)
//   +0x864  next free index (int16); +0x866 the highest index ever taken (int16); +0x868 capacity (int16)
//   +0x86A  the list toggle (int16): which of the two live lists the next listed object joins (flipped per listing)
//   +0x86C  the pending vector of shared_ptrs {first, last, end}: spawned, not yet listed (S 0x87D590 empties it)
//   +0x87C  two live lists, MSVC std::list<shared_ptr<Object>> {head node, size}, 12 bytes apart; a node is
//           {next, prev, object, control}
//   +0x898  the container's critical section (the spawn takes it)
//   +0x8B0  the group records, std::vector<Group> {first, last, end}: objects whose kind limits how many play at once
//           (descriptor flag 0x2000) are kept in rings of four per group; a listing that finds the ring full kills
//           its oldest (S 0x87BD20), the reclaim drops dead ones from the count and erases an empty record
//   +0x8D8  the objects' arena (16-aligned) and +0x8DC its size: what the memento copies
//
// A view over game memory (or a test's copy of it): nothing here calls game code. Includes: the standard library.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sfxt::game {

namespace vfx_container {
constexpr std::size_t kKind = 0x58, kObjects = 0x64, kFreeStack = 0x464, kNextFree = 0x864, kHighWater = 0x866,
                      kCapacity = 0x868, kListToggle = 0x86A, kPending = 0x86C, kLists = 0x87C, kListStride = 12,
                      kGroups = 0x8B0, kArena = 0x8D8, kArenaSize = 0x8DC;
constexpr std::size_t kMaxCapacity = 128; // the constructor's 128, halved or quartered per kind
constexpr std::uint32_t kMaxListed = 1024; // a list longer than this is not a list (a container holds at most 128)
constexpr std::size_t kLiveLists = 2;
constexpr std::size_t kGroupSize = 48, kGroupRing = 4;
} // namespace vfx_container

// A shared_ptr's two words, moved whole.
struct VfxShared {
	std::uint32_t object = 0, control = 0;
	bool operator==(const VfxShared&) const = default;
};

// One group record: the group's key (the object's +0x14 word), two match words, how many of its ring are counted, the
// ring's next index, and the ring.
struct VfxGroup {
	std::uint32_t key = 0;
	std::int16_t matchA = 0, matchB = 0;
	std::int32_t count = 0;
	std::uint32_t next = 0;
	VfxShared ring[vfx_container::kGroupRing];
	bool operator==(const VfxGroup&) const = default;
};
static_assert(sizeof(VfxGroup) == vfx_container::kGroupSize);

class VfxContainerView {
public:
	explicit VfxContainerView(void* container) : base_(static_cast<std::uint8_t*>(container)) {}
	std::uintptr_t Address() const { return reinterpret_cast<std::uintptr_t>(base_); }

	// The free-slot stack, its indices and the list toggle.
	std::uint16_t NextFree() const { return Get<std::uint16_t>(vfx_container::kNextFree); }
	void SetNextFree(std::uint16_t index) { Set(vfx_container::kNextFree, index); }
	std::uint16_t HighWater() const { return Get<std::uint16_t>(vfx_container::kHighWater); }
	void SetHighWater(std::uint16_t index) { Set(vfx_container::kHighWater, index); }
	std::uint16_t Capacity() const { return Get<std::uint16_t>(vfx_container::kCapacity); }
	std::uint16_t ListToggle() const { return Get<std::uint16_t>(vfx_container::kListToggle); }
	void SetListToggle(std::uint16_t toggle) { Set(vfx_container::kListToggle, toggle); }
	// The stack as the game keeps it: a capacity the game's containers have, and a next free index inside it.
	bool StackPlausible() const {
		return Capacity() > 0 && Capacity() <= vfx_container::kMaxCapacity && NextFree() <= Capacity();
	}
	VfxShared FreeEntry(std::size_t i) const { return Get<VfxShared>(vfx_container::kFreeStack + i * sizeof(VfxShared)); }
	void SetFreeEntry(std::size_t i, VfxShared entry) { Set(vfx_container::kFreeStack + i * sizeof(VfxShared), entry); }
	// The owner of every object's slot (+0x64): index i holds the object at arena slot i.
	VfxShared Owner(std::size_t i) const { return Get<VfxShared>(vfx_container::kObjects + i * sizeof(VfxShared)); }

	// A live list's head node and size (`list` 0 or 1).
	const std::uint8_t* ListHead(std::size_t list) const {
		return reinterpret_cast<const std::uint8_t*>(Get<std::uintptr_t>(vfx_container::kLists + list * vfx_container::kListStride));
	}
	std::uint32_t ListSize(std::size_t list) const { return Get<std::uint32_t>(vfx_container::kLists + list * vfx_container::kListStride + 4); }
	// visit(object) for every object on the two live lists, list 0 first, each in list order. False when a list does not
	// walk as an MSVC std::list of its size (the walk stops there).
	template <class F> bool ForEachListed(F&& visit) const {
		for (std::size_t list = 0; list < vfx_container::kLiveLists; ++list) {
			const std::uint8_t* head = ListHead(list);
			const std::uint32_t size = ListSize(list);
			if (!head || size > vfx_container::kMaxListed) return false;
			std::uint32_t walked = 0;
			for (const std::uint8_t* node = NodeNext(head); node != head; node = NodeNext(node)) {
				if (!node || walked >= size || NodePrev(NodeNext(node)) != node) return false;
				if (void* object = NodeWord<void*>(node, kNodeObject)) visit(object);
				++walked;
			}
			if (walked != size) return false;
		}
		return true;
	}
	// The pending vector's element count, or -1 when its words are not a vector of shared_ptrs.
	int PendingCount() const {
		const auto first = Get<std::uint32_t>(vfx_container::kPending), last = Get<std::uint32_t>(vfx_container::kPending + 4);
		if (last < first || (last - first) % sizeof(VfxShared) || (last - first) / sizeof(VfxShared) > vfx_container::kMaxCapacity) return -1;
		return static_cast<int>((last - first) / sizeof(VfxShared));
	}

	// The group records {first, last, end}: their count (-1 when the words are not such a vector), each record, and room.
	int GroupCount() const { return VectorCount(vfx_container::kGroups, vfx_container::kGroupSize); }
	int GroupRoom() const {
		const auto first = Get<std::uint32_t>(vfx_container::kGroups), end = Get<std::uint32_t>(vfx_container::kGroups + 8);
		return end >= first ? static_cast<int>((end - first) / vfx_container::kGroupSize) : -1;
	}
	VfxGroup Group(std::size_t i) const { return *GroupAt(i); }
	VfxGroup* GroupAt(std::size_t i) const {
		return reinterpret_cast<VfxGroup*>(static_cast<std::uintptr_t>(Get<std::uint32_t>(vfx_container::kGroups)) + i * vfx_container::kGroupSize);
	}
	void SetGroupCount(std::size_t count) {
		Set(vfx_container::kGroups + 4, static_cast<std::uint32_t>(Get<std::uint32_t>(vfx_container::kGroups) + count * vfx_container::kGroupSize));
	}

private:
	template <class T> T Get(std::size_t offset) const {
		T value;
		std::memcpy(&value, base_ + offset, sizeof value);
		return value;
	}
	template <class T> void Set(std::size_t offset, const T& value) { std::memcpy(base_ + offset, &value, sizeof value); }
	// A list node {next, prev, shared_ptr {object, control}}.
	static constexpr std::size_t kNodeNext = 0, kNodePrev = 4, kNodeObject = 8;
	template <class T> static T NodeWord(const std::uint8_t* node, std::size_t offset) {
		T value;
		std::memcpy(&value, node + offset, sizeof value);
		return value;
	}
	static const std::uint8_t* NodeNext(const std::uint8_t* node) { return NodeWord<const std::uint8_t*>(node, kNodeNext); }
	static const std::uint8_t* NodePrev(const std::uint8_t* node) { return NodeWord<const std::uint8_t*>(node, kNodePrev); }
	int VectorCount(std::size_t at, std::size_t element) const {
		const auto first = Get<std::uint32_t>(at), last = Get<std::uint32_t>(at + 4), end = Get<std::uint32_t>(at + 8);
		if (last < first || end < last || (last - first) % element) return -1;
		return static_cast<int>((last - first) / element);
	}

	std::uint8_t* base_;
};

} // namespace sfxt::game
