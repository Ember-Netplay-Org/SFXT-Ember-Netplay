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

// Both values point into the ring's buffer (and are not the entry's own address).
bool RingBuffer(const game::GameMementoKey& key, std::uint32_t a, std::uint32_t b) {
	const auto begin = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(key.buffer));
	const auto inside = [&](std::uint32_t v) { return v >= begin && v - begin < key.bytes; };
	return inside(a) && inside(b);
}

// A word's kind over every instance: the most telling one wins (PerRecord over RingBuffer over OwnBuffer).
void Note(ClassDiscovery& c, ChangedWord word) {
	const auto at = std::lower_bound(c.words.begin(), c.words.end(), word.offset,
	                                 [](const ChangedWord& w, std::uint32_t o) { return w.offset < o; });
	if (at != c.words.end() && at->offset == word.offset) {
		if (word.change > at->change) *at = word;
		return;
	}
	c.words.insert(at, word);
}

const char* Name(WordChange change) {
	switch (change) {
	case WordChange::OwnBuffer: return "own-buffer";
	case WordChange::RingBuffer: return "ring-buffer";
	case WordChange::PerRecord: return "per-record";
	}
	return "?";
}

constexpr std::size_t kValuesShown = 6;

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
			const std::uint32_t a = WordAt(first, o), b = WordAt(second, o);
			if (a == b) continue;
			const WordChange change = OwnBuffer(first, second, o) ? WordChange::OwnBuffer
			                          : RingBuffer(*ring.key, a, b) ? WordChange::RingBuffer
			                                                        : WordChange::PerRecord;
			Note(c, ChangedWord{static_cast<std::uint32_t>(o), change, a, b});
		}
	});
	for (ClassDiscovery& c : byRing) {
		if (c.objects > 0) d.classes.push_back(std::move(c));
	}
	return d;
}

std::vector<std::string> Describe(const ClassDiscovery& c, std::size_t width) {
	char head[96];
	std::snprintf(head, sizeof head, "coverage: 0x%08X memento 0x%X x%d:", static_cast<unsigned>(c.vtable), c.mementoSize, c.objects);
	std::vector<std::string> lines{head};
	const auto add = [&](const std::string& item) {
		if (lines.back().size() + item.size() > width) lines.push_back(std::string(head) + " ...");
		lines.back() += item;
	};
	for (const WordChange change : {WordChange::OwnBuffer, WordChange::RingBuffer, WordChange::PerRecord}) {
		add(std::string(change == WordChange::OwnBuffer ? " " : "; ") + Name(change));
		for (std::size_t i = 0; i < c.words.size();) {
			if (c.words[i].change != change) {
				++i;
				continue;
			}
			std::size_t j = i + 1; // a run of consecutive words of this kind
			while (j < c.words.size() && c.words[j].change == change && c.words[j].offset == c.words[j - 1].offset + 4) ++j;
			char item[40];
			if (j - i == 1) std::snprintf(item, sizeof item, " +0x%X", c.words[i].offset);
			else std::snprintf(item, sizeof item, " +0x%X..+0x%X", c.words[i].offset, c.words[j - 1].offset + 4);
			add(item);
			i = j;
		}
	}
	std::string values;
	std::size_t shown = 0;
	for (const ChangedWord& w : c.words) {
		if (w.change != WordChange::PerRecord || shown++ == kValuesShown) continue;
		char item[48];
		std::snprintf(item, sizeof item, " +0x%X %08X/%08X", w.offset, w.first, w.second);
		values += item;
	}
	if (!values.empty()) lines.push_back(std::string(head) + " values" + values);
	return lines;
}

} // namespace sfxt::lab
