#include "lab/CoverageAudit.hxx"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <span>
#include <utility>

namespace sfxt::lab {
namespace {

std::uint32_t WordAt(std::span<const std::uint8_t> memento, std::size_t offset) {
	std::uint32_t word;
	std::memcpy(&word, memento.data() + offset, sizeof word);
	return word;
}

// A word whose value is the same distance into its own entry in both records.
bool OwnBuffer(std::span<const std::uint8_t> first, std::span<const std::uint8_t> second, std::size_t offset) {
	const auto from = [&](std::span<const std::uint8_t> entry) {
		return WordAt(entry, offset) - static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(entry.data()));
	};
	return from(first) == from(second) && from(first) < first.size();
}

void Note(ClassDiscovery& c, std::uint32_t offset, WordChange change) {
	const auto at = std::lower_bound(c.words.begin(), c.words.end(), offset,
	                                 [](const ChangedWord& w, std::uint32_t o) { return w.offset < o; });
	if (at != c.words.end() && at->offset == offset) {
		if (change == WordChange::PerRecord) at->change = change;
		return;
	}
	c.words.insert(at, ChangedWord{offset, change});
}

} // namespace

Discovery DiscoverChangingWords(const game::BattleSystem& s) {
	const game::BattleAddresses& a = s.Addresses();
	std::vector<ClassDiscovery> byRing(game::RingClassCount(a));
	Discovery d;
	s.ForEachObject([&](void* object) {
		const game::ObjectRing ring = game::RingOf(s, object);
		if (ring.kind == game::RingKind::None) return;
		if (ring.kind == game::RingKind::Unknown) {
			++d.unknownRings;
			return;
		}
		game::RecordObject(object, kScratchFirst);
		const std::span<const std::uint8_t> first = ring.key->JustRecorded(kScratchFirst);
		game::RecordObject(object, kScratchSecond);
		const std::span<const std::uint8_t> second = ring.key->JustRecorded(kScratchSecond);
		if (first.empty() || second.empty() || first.data() == second.data()) {
			++d.unreadable;
			return;
		}
		ClassDiscovery& c = byRing[ring.ringClass];
		c.vtable = game::RingClassVtable(a, ring.ringClass).va;
		c.mementoSize = static_cast<std::uint32_t>(first.size());
		++c.objects;
		for (std::size_t o = 0; o + sizeof(std::uint32_t) <= first.size(); o += sizeof(std::uint32_t)) {
			if (WordAt(first, o) == WordAt(second, o)) continue;
			Note(c, static_cast<std::uint32_t>(o), OwnBuffer(first, second, o) ? WordChange::OwnBuffer : WordChange::PerRecord);
		}
	});
	for (ClassDiscovery& c : byRing) {
		if (c.objects > 0) d.classes.push_back(std::move(c));
	}
	return d;
}

std::string Describe(const ClassDiscovery& c) {
	char head[96];
	std::snprintf(head, sizeof head, "coverage: 0x%08X memento 0x%X x%d:", static_cast<unsigned>(c.vtable), c.mementoSize,
	              c.objects);
	std::string line = head;
	for (const WordChange change : {WordChange::OwnBuffer, WordChange::PerRecord}) {
		line += change == WordChange::OwnBuffer ? " own-buffer" : "; per-record";
		for (const ChangedWord& w : c.words) {
			if (w.change != change) continue;
			char word[16];
			std::snprintf(word, sizeof word, " +0x%X", w.offset);
			line += word;
		}
	}
	return line;
}

} // namespace sfxt::lab
