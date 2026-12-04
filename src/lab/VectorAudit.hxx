#pragma once

// lab/VectorAudit: every std::vector triple the hash reads by value (HashMasks' ClassMask::vectors, GameplayHash's Local
// scope) checked in the entries a save just recorded, against the process's memory: a triple not laid out as a vector,
// one whose elements are not readable, one over a size no vector of the battle reaches, or one that does not fill whole
// elements. It found BlackOut::Director's std::deque listed as a vector (2026-12-03: {proxy, map, 8} during a blackout,
// the access violation of a determinism run). Lab only (VirtualQuery per range). Includes: game/.

#include <cstdint>
#include <vector>

#include "game/battle/BattleObjects.hxx"

namespace sfxt::lab {

enum class VectorFault : std::uint8_t { NotLaidOut, Unreadable, Oversized, PartElement };
const char* Describe(VectorFault fault);

struct VectorFinding {
	const char* className;
	std::uint32_t offset;           // in the memento
	VectorFault fault;
	std::uint32_t first, last, end; // the triple
	std::size_t readable;           // of last - first
	std::uintptr_t object;
};

class VectorAudit {
public:
	// The findings in the entries recorded for `key` (right after the save, before any other record or restore), each class,
	// offset and fault once per audit.
	std::vector<VectorFinding> NewFindings(const game::BattleSystem& s, game::FrameKey key);

private:
	struct Seen {
		const char* className;
		std::uint32_t offset;
		VectorFault fault;
		bool operator==(const Seen&) const = default;
	};
	std::vector<Seen> seen_;
};

} // namespace sfxt::lab
