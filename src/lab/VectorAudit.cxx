#include "lab/VectorAudit.hxx"

#include <algorithm>
#include <cstring>
#include <optional>

#include "game/battle/HashMasks.hxx"
#include "game/battle/MementoStore.hxx"
#include "lab/Readable.hxx"

namespace sfxt::lab {
namespace {

// Larger than any vector a memento of the battle was seen to hold (the fighter's boxes: a few KiB).
constexpr std::uint32_t kSuspectBytes = 16 * 1024;

std::optional<VectorFault> FaultOf(std::uint32_t first, std::uint32_t last, std::uint32_t end, std::uint32_t elementSize, std::size_t& readable) {
	readable = 0;
	if (first == 0 && last == 0 && end == 0) return std::nullopt;
	if (first == 0 || first > last || last > end) return VectorFault::NotLaidOut;
	const std::uint32_t bytes = last - first;
	if (bytes > kSuspectBytes) return VectorFault::Oversized;
	readable = Readable(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first)), bytes);
	if (readable < bytes) return VectorFault::Unreadable;
	if (elementSize && bytes % elementSize) return VectorFault::PartElement;
	return std::nullopt;
}

} // namespace

const char* Describe(VectorFault fault) {
	switch (fault) {
	case VectorFault::NotLaidOut: return "not laid out as a vector";
	case VectorFault::Unreadable: return "elements not readable";
	case VectorFault::Oversized: return "larger than any vector seen";
	case VectorFault::PartElement: return "not whole elements";
	}
	return "";
}

std::vector<VectorFinding> VectorAudit::NewFindings(const game::BattleSystem& s, game::FrameKey key) {
	const auto masks = game::ClassMasks(s.Addresses());
	std::vector<VectorFinding> findings;
	game::ForEachRecorded(s, key, [&](const game::RecordedEntry& e) {
		if (e.status != game::Recorded::Entry) return;
		const game::Vtable vtable = game::RingClassVtable(s.Addresses(), e.ring.ringClass);
		const auto row = std::find_if(masks.begin(), masks.end(), [&](const game::ClassMask& m) { return vtable.Present() && m.vtable.va == vtable.va; });
		if (row == masks.end()) return;
		for (const game::HashedVector& v : row->vectors) {
			std::uint32_t t[3] = {};
			if (v.offset + sizeof t > e.memento.size()) continue;
			std::memcpy(t, e.memento.data() + v.offset, sizeof t);
			std::size_t readable = 0;
			const std::optional<VectorFault> fault = FaultOf(t[0], t[1], t[2], v.elementSize, readable);
			if (!fault) continue;
			const Seen seen{row->name, v.offset, *fault};
			if (std::find(seen_.begin(), seen_.end(), seen) != seen_.end()) continue;
			seen_.push_back(seen);
			findings.push_back({row->name, v.offset, *fault, t[0], t[1], t[2], readable, reinterpret_cast<std::uintptr_t>(e.object)});
		}
	});
	return findings;
}

} // namespace sfxt::lab
