#pragma once

// Reading the game's own data structures (the exe is MSVC 2010 x86): a reader of the process's memory that fails rather
// than faults (unlike battle/GameMemory.hxx's window, which the effect modules use on objects they know are live: a save
// record is reached through pointers that are not there before the save is loaded), and the two library layouts the
// game's records are made of, std::string and std::map's red-black tree node. One definition for every module that walks
// the game's objects (CustomizeData, CustomizeEditor, the sidecar's CostumeLicences). Includes: the C++ library alone.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::game {

// Reads `size` bytes of the game's memory at `address`; false when they cannot be read.
class MemoryReader {
public:
	virtual ~MemoryReader() = default;
	virtual bool Read(std::uintptr_t address, void* out, std::size_t size) const = 0;
	template <class T> std::optional<T> Get(std::uintptr_t address) const {
		T value{};
		if (!Read(address, &value, sizeof value)) return std::nullopt;
		return value;
	}
};
// This process's memory (a read that would fault fails instead).
const MemoryReader& ProcessMemory();

namespace msvc {
// std::string: the text in place while the capacity is below 16, else behind the pointer at +0; the size and capacity.
constexpr std::size_t kStringSso = 16, kStringSize = 0x10, kStringCapacity = 0x14, kStringBytes = 0x18;
// std::map's tree node: its links, then the value (key first). Where the "is nil" byte is depends on the value's size.
constexpr std::size_t kNodeLeft = 0x0, kNodeParent = 0x4, kNodeRight = 0x8, kNodeValue = 0x0C;
// The std::string at `address`, at most 15 characters (a fighter's code is three); none when it cannot be read or is
// longer.
std::optional<std::string> ReadShortString(const MemoryReader& memory, std::uintptr_t address);
// Every node of the std::map whose head node is at `head` (the head left out), in no particular order: none when a link
// cannot be read or is null, a node's "is nil" byte (`isNil` into its node) cannot be read, or there are more than
// `limit`. The head is the nodes' nil: the walk stops at it, so a tree that loops back costs at most `limit` nodes.
std::optional<std::vector<std::uintptr_t>> MapNodes(const MemoryReader& memory, std::uintptr_t head, std::size_t isNil,
	std::size_t limit);
} // namespace msvc

} // namespace sfxt::game
