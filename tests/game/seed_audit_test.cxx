// lab/SeedAudit (src/lab/SeedAudit.hxx) over a synthetic battle: E9's table (the SEED rows) against a scan of the live
// objects. An EmRandom where a row says is listed; a row's EmRandom missing is absent; an EmRandom no row lists in every
// object of its class is unlisted (the table misses it); one in some objects of a class only is stray (heap leftovers);
// each finding is logged once per battle and the end line says whether the table and the scan agree.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "FakeBattle.hxx"
#include "lab/SeedAudit.hxx"

using namespace sfxt_test;

namespace {

using Object = FakeObject<0x100>;

// Every class's IMementoable subobject at +0x80 says its memento is 0xC0 bytes: the scan reads past the 0x100-byte
// object's +0xC0 never, so the fake objects stay inside their own bytes.
constexpr std::size_t kMementoable = 0x80;
int __fastcall MementoSize(void*, void*) { return 0xC0; }

constexpr std::uint32_t kListedAt = 0x20, kUnlistedAt = 0x30, kStrayAt = 0x40;

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	MementoEntry mementoRows[3]{};
	FakeSystem system;
	Object holder[2], missed[2], loose[2];
	std::uint32_t emRandom = 0;

	Battle() {
		a.rng.emRandom = image.Add({nullptr});
		const Vtable holderClass = image.Add({nullptr}), missedClass = image.Add({nullptr}), looseClass = image.Add({nullptr});
		const Vtable mementoable = image.Add({reinterpret_cast<const void*>(&MementoSize)});
		mementoRows[0] = {holderClass.va, kMementoable};
		mementoRows[1] = {missedClass.va, kMementoable};
		mementoRows[2] = {looseClass.va, kMementoable};
		a.objects.mementos = mementoRows;
		a.objects.mementoCount = 3;
		a.seeds.Add(holderClass, kListedAt);
		emRandom = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(Resolve(a.rng.emRandom.va, image.Image())));
		const auto subobject = reinterpret_cast<std::uintptr_t>(Resolve(mementoable.va, image.Image()));
		for (int i = 0; i < 2; ++i) {
			const std::pair<Object*, Vtable> objects[] = {{&holder[i], holderClass}, {&missed[i], missedClass}, {&loose[i], looseClass}};
			for (const auto& [object, v] : objects) {
				object->SetVtable(v, image);
				object->Set(kMementoable, subobject);
			}
			holder[i].Set(kListedAt, emRandom);
			missed[i].Set(kUnlistedAt, emRandom); // the class's own EmRandom, which no row lists
		}
		loose[1].Set(kStrayAt, emRandom); // one object of two: a leftover
		system.actors.Set({holder[0].Ptr(), holder[1].Ptr(), missed[0].Ptr(), missed[1].Ptr(), loose[0].Ptr(), loose[1].Ptr()});
	}
	BattleSystem View() { return system.View(a, image); }
};

void TheTableAndTheScanAreCompared() {
	auto b = std::make_unique<Battle>();
	std::vector<std::string> lines;
	sfxt::lab::SeedAudit audit([&](std::string_view line) { lines.emplace_back(line); });
	audit.Begin();
	audit.Audit(b->View(), 0);
	sfxt::lab::SeedCounts want;
	want.audits = 1;
	want.objects = 6;
	want.listed = 2;
	want.unlisted = 2;
	want.stray = 1;
	CHECK(audit.Counts() == want);
	CHECK_EQ(lines.size(), std::size_t(3)); // the unlisted offset and the stray one, once each, and the first summary
	CHECK(lines[0].find("+0x30, 2 of 2 objects") != std::string::npos && lines[0].find("unlisted") != std::string::npos);
	CHECK(lines[1].find("+0x40, 1 of 2 objects") != std::string::npos && lines[1].find("stray") != std::string::npos);
	CHECK(lines[2].find("1 audits of 6 objects") != std::string::npos);

	b->holder[1].Set<std::uint32_t>(kListedAt, 0); // the row's EmRandom gone from one holder
	audit.Audit(b->View(), 10);
	CHECK_EQ(audit.Counts().absent, 1u);
	CHECK_EQ(audit.Counts().listed, 3u);
	CHECK_EQ(lines.size(), std::size_t(4)); // only the new finding is logged
	CHECK(lines[3].find("absent") != std::string::npos);
	audit.End();
	CHECK(lines.back().find("THE TABLE AND THE SCAN DISAGREE") != std::string::npos);
}

void ATableThatCoversEveryEmRandomAgrees() {
	auto b = std::make_unique<Battle>();
	b->a.seeds.Add(Vtable{b->mementoRows[1].vftable}, kUnlistedAt); // the missed class's row
	b->loose[1].Set<std::uint32_t>(kStrayAt, 0);
	std::vector<std::string> lines;
	sfxt::lab::SeedAudit audit([&](std::string_view line) { lines.emplace_back(line); });
	audit.Begin();
	audit.Audit(b->View(), 0);
	audit.End();
	CHECK_EQ(audit.Counts().listed, 4u);
	CHECK_EQ(lines.size(), std::size_t(2)); // the first summary and End's
	CHECK(lines[1].find("the table and the scan agree") != std::string::npos);
}

} // namespace

int main() {
	TheTableAndTheScanAreCompared();
	ATableThatCoversEveryEmRandomAgrees();
	return 0;
}
