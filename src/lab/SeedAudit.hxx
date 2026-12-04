#pragma once

// lab/SeedAudit: E9's table checked against the live battle (docs/design/EMBER_DETERMINISM.md, causes C6 and E9).
// BattleExtras saves the embedded seeds of the address table's SEED rows only (BattleAddresses.inc: the classes whose
// constructors write an XG::Eva::EmRandom). The audit scans every live object of a memento class for the EmRandom
// vftable, over its memento's size as the old per-class scan did, and sorts what it finds:
//
//   listed    a SEED row's EmRandom, where the row says (the table and the scan agree)
//   absent    no EmRandom where a SEED row says one is (the table is wrong for that object)
//   unlisted  an EmRandom at an offset no row lists, in every object of its class this audit met (a class or an offset
//             the table misses: reported, never skipped)
//   stray     the same in some objects of the class only: a stale vftable in the heap past the object's end (the
//             memento can be larger than the object), each process's own leftovers (C6)
//
// Each (class, offset, finding) but `listed` is logged the first time it is met in a battle; the battle's end line counts
// them all. A class met with one object cannot tell `unlisted` from `stray`: it is reported as unlisted, for a reader to
// settle against the class's constructor. The scan stops at the first page that is not committed and readable. Reads the
// game, never writes it. Lab only. Game thread only.

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

enum class SeedFinding : std::uint8_t { Listed, Absent, Unlisted, Stray };
const char* Describe(SeedFinding finding);

// What the audits of one battle found, each object counted once per audit.
struct SeedCounts {
	unsigned audits = 0, objects = 0, listed = 0, absent = 0, unlisted = 0, stray = 0;
	bool operator==(const SeedCounts&) const = default;
};

class SeedAudit {
public:
	explicit SeedAudit(netplay::LogSink log) : log_(std::move(log)) {}

	void Begin();
	// One audit of every live memento object of `s`, at `frame`.
	void Audit(const game::BattleSystem& s, int frame);
	// The battle's counts, logged after the first audit, every kSummaryEvery audits and by End (a lab run is often
	// stopped before its battle ends).
	static constexpr unsigned kSummaryEvery = 60;
	const SeedCounts& Counts() const { return counts_; }
	void End();

private:
	// One EmRandom found (or missed) in one object.
	struct Hit {
		std::uintptr_t vtable; // the object's primary vftable, as loaded
		std::uint32_t at;      // the EmRandom's offset in the object
	};
	struct Noted {
		std::uintptr_t vtable;
		std::uint32_t at;
		SeedFinding finding;
	};
	void Note(const Hit& hit, SeedFinding finding, unsigned in, unsigned of, int frame);
	void Summary() const;

	netplay::LogSink log_;
	SeedCounts counts_;
	std::vector<Hit> hits_;       // this audit's unlisted EmRandoms
	std::vector<Noted> noted_;    // logged this battle
};

} // namespace sfxt::lab
