#include "lab/SeedAudit.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace sfxt::lab {
namespace {

// How many of `size` bytes from `at` lie in committed, readable pages, counted from `at` (0 when the first does not).
std::size_t Readable(const void* at, std::size_t size) {
	const auto begin = reinterpret_cast<std::uintptr_t>(at);
	std::size_t ok = 0;
	while (ok < size) {
		MEMORY_BASIC_INFORMATION m;
		if (!VirtualQuery(reinterpret_cast<const void*>(begin + ok), &m, sizeof m) || m.State != MEM_COMMIT ||
		    (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !m.Protect) {
			break;
		}
		ok = reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize - begin;
	}
	return std::min(ok, size);
}

template <class T> T Word(const void* at, std::size_t offset) {
	T value;
	std::memcpy(&value, static_cast<const std::uint8_t*>(at) + offset, sizeof value);
	return value;
}

// IMementoable slot 0: the size of the object's memento (what the old seed scan was bounded by).
std::size_t MementoSize(void* object, std::size_t mementoable) {
	void* subobject = static_cast<std::uint8_t*>(object) + mementoable;
	return static_cast<std::size_t>(reinterpret_cast<int(__thiscall*)(void*)>((*static_cast<void***>(subobject))[0])(subobject));
}

// The class's RTTI name through its complete object locator (vftable - 4: locator, +12 the type descriptor, +8 its
// name), or its vftable's address when that cannot be read (a test's fake classes).
std::string ClassName(std::uintptr_t vtable) {
	char fallback[32];
	std::snprintf(fallback, sizeof fallback, "class at %08X", static_cast<unsigned>(vtable));
	if (Readable(reinterpret_cast<const void*>(vtable - 4), 4) < 4) return fallback;
	const auto locator = Word<std::uintptr_t>(reinterpret_cast<const void*>(vtable - 4), 0);
	if (Readable(reinterpret_cast<const void*>(locator), 16) < 16) return fallback;
	const auto name = Word<std::uintptr_t>(reinterpret_cast<const void*>(locator), 12) + 8;
	const std::size_t room = Readable(reinterpret_cast<const void*>(name), 200);
	const char* text = reinterpret_cast<const char*>(name);
	const std::size_t length = room ? strnlen(text, room) : 0;
	return length && length < room ? std::string(text, length) : std::string(fallback);
}

} // namespace

const char* Describe(SeedFinding finding) {
	switch (finding) {
	case SeedFinding::Listed: return "listed";
	case SeedFinding::Absent: return "absent: no EmRandom where its SEED row says one is";
	case SeedFinding::Unlisted: return "unlisted: an EmRandom in every object of the class, at an offset no SEED row lists";
	case SeedFinding::Stray: return "stray: an EmRandom vftable in some objects of the class only (heap leftovers past the object)";
	}
	return "";
}

void SeedAudit::Begin() {
	counts_ = {};
	noted_.clear();
}

void SeedAudit::Audit(const game::BattleSystem& s, int frame) {
	const std::span<const game::EmbeddedRandom> rows = s.Addresses().seeds.All();
	const auto emRandom = static_cast<std::uint32_t>(s.Resolved(s.Addresses().rng.emRandom));
	++counts_.audits;
	hits_.clear();
	std::vector<std::pair<std::uintptr_t, unsigned>> instances; // per class met: its objects in this audit
	s.ForEachObject([&](void* object) {
		const std::optional<game::MementoClass> memento = s.MementoClassOf(object);
		if (!memento) return;
		++counts_.objects;
		const std::uintptr_t vtable = game::BattleSystem::VtableOf(object);
		const auto counted = std::find_if(instances.begin(), instances.end(), [&](const auto& c) { return c.first == vtable; });
		if (counted == instances.end()) instances.emplace_back(vtable, 1u);
		else ++counted->second;

		for (const game::EmbeddedRandom& row : rows) {
			if (s.Is(object, row.vtable) && Word<std::uint32_t>(object, row.at) != emRandom) {
				++counts_.absent;
				Note(Hit{vtable, row.at}, SeedFinding::Absent, 1, 1, frame);
			}
		}
		const std::size_t size = Readable(object, MementoSize(object, memento->offset));
		for (std::uint32_t at = 4; at + 8 <= size; at += 4) {
			if (Word<std::uint32_t>(object, at) != emRandom) continue;
			const bool listed = std::any_of(rows.begin(), rows.end(),
			                                [&](const game::EmbeddedRandom& row) { return s.Is(object, row.vtable) && row.at == at; });
			if (listed) ++counts_.listed;
			else hits_.push_back(Hit{vtable, at});
		}
	});
	// An unlisted offset is the class's own when every object of the class met in this audit has the EmRandom there.
	std::sort(hits_.begin(), hits_.end(), [](const Hit& x, const Hit& y) { return x.vtable != y.vtable ? x.vtable < y.vtable : x.at < y.at; });
	for (auto first = hits_.begin(); first != hits_.end();) {
		const auto last = std::find_if(first, hits_.end(), [&](const Hit& h) { return h.vtable != first->vtable || h.at != first->at; });
		const auto in = static_cast<unsigned>(last - first);
		const unsigned of = std::find_if(instances.begin(), instances.end(), [&](const auto& c) { return c.first == first->vtable; })->second;
		const SeedFinding finding = in == of ? SeedFinding::Unlisted : SeedFinding::Stray;
		(finding == SeedFinding::Unlisted ? counts_.unlisted : counts_.stray) += in;
		Note(*first, finding, in, of, frame);
		first = last;
	}
	if (counts_.audits % kSummaryEvery == 1) Summary();
}

void SeedAudit::Note(const Hit& hit, SeedFinding finding, unsigned in, unsigned of, int frame) {
	const bool seen = std::any_of(noted_.begin(), noted_.end(), [&](const Noted& n) {
		return n.vtable == hit.vtable && n.at == hit.at && n.finding == finding;
	});
	if (seen) return;
	noted_.push_back(Noted{hit.vtable, hit.at, finding});
	netplay::Logf(log_, "seeds: %s +0x%X, %u of %u objects at frame %d: %s", ClassName(hit.vtable).c_str(),
	              static_cast<unsigned>(hit.at), in, of, frame, Describe(finding));
}

void SeedAudit::End() {
	if (counts_.audits) Summary();
}

void SeedAudit::Summary() const {
	const SeedCounts& c = counts_;
	netplay::Logf(log_,
	              "seeds: %u audits of %u objects: %u EmRandoms where the SEED rows say, %u absent, %u unlisted, %u stray "
	              "(heap leftovers): %s",
	              c.audits, c.objects, c.listed, c.absent, c.unlisted, c.stray,
	              c.absent || c.unlisted ? "THE TABLE AND THE SCAN DISAGREE" : "the table and the scan agree");
}

} // namespace sfxt::lab
