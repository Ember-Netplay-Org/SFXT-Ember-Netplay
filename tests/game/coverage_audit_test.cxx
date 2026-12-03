// lab/CoverageAudit's discovery mode (src/lab/CoverageAudit.hxx) over a synthetic battle (FakeMementos.hxx): a pointer
// into the memento's own entry and a word every record bumps are listed for their class, a class whose records agree
// lists nothing, objects without a RING row are counted, and the log line reads as documented.

#include <memory>
#include <string>
#include <vector>

#include "FakeMementos.hxx"
#include "lab/CoverageAudit.hxx"

using namespace sfxt_test;

namespace {

using Pointy = MementoObject<0x100, 0x80, 0x80>;
using Plain = MementoObject<0x100, 0x80, 0x80>;

int __fastcall RecordsNothing(void*, void*, MementoId*) { return 0; }

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	MementoEntry mementoRows[1]{};
	FakeSystem system;
	Pointy pointy[2];
	Plain plain;
	FakeObject<0x40> stranger;

	Battle() {
		const Vtable pointyVtable = Pointy::MakeVtable(image);
		a.objects.charaActor = pointyVtable;
		a.objects.timeDirector = image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
		                                    reinterpret_cast<const void*>(&Plain::Record)});
		a.rings.Add(a.objects.charaActor, 0x80);
		a.rings.Add(a.objects.timeDirector, 0x80);
		const Vtable strangerVtable = image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
		                                         reinterpret_cast<const void*>(&RecordsNothing)});
		mementoRows[0] = {strangerVtable.va, 0x10};
		a.objects.mementos = mementoRows;
		a.objects.mementoCount = 1;
		for (Pointy& p : pointy) {
			p.SetVtable(pointyVtable, image);
			p.selfPointerAt = 0x10;
		}
		pointy[1].counterAt = 0x14;
		plain.SetVtable(a.objects.timeDirector, image);
		stranger.SetVtable(strangerVtable, image);
		system.actors.Set({pointy[0].Ptr(), stranger.Ptr(), pointy[1].Ptr()});
		system.directors.Set({plain.Ptr()});
	}
	BattleSystem View() { return system.View(a, image); }
};

void ThePointerAndTheCounterAreListedForTheirClass() {
	auto b = std::make_unique<Battle>();
	const sfxt::lab::Discovery d = sfxt::lab::DiscoverChangingWords(b->View());
	CHECK_EQ(d.unknownRings, 1);
	CHECK_EQ(d.unreadable, 0);
	CHECK_EQ(d.classes.size(), std::size_t(2)); // in ring class order: the pointy class, then the plain one
	const sfxt::lab::ClassDiscovery& pointy = d.classes[0];
	CHECK_EQ(pointy.vtable, b->a.objects.charaActor.va);
	CHECK_EQ(pointy.mementoSize, std::uint32_t(0x80));
	CHECK_EQ(pointy.objects, 2);
	CHECK_EQ(pointy.words.size(), std::size_t(2));
	CHECK(pointy.words[0].offset == 0x10 && pointy.words[0].change == sfxt::lab::WordChange::OwnBuffer);
	CHECK(pointy.words[1].offset == 0x14 && pointy.words[1].change == sfxt::lab::WordChange::PerRecord);
	CHECK(d.classes[1].words.empty() && d.classes[1].objects == 1);

	char head[64];
	std::snprintf(head, sizeof head, "coverage: 0x%08X memento 0x80 x2:", static_cast<unsigned>(b->a.objects.charaActor.va));
	const std::vector<std::string> lines = sfxt::lab::Describe(pointy);
	CHECK_EQ(lines.size(), std::size_t(2));
	CHECK_EQ(lines[0], std::string(head) + " own-buffer +0x10; ring-buffer; per-record +0x14");
	CHECK(lines[1].rfind(std::string(head) + " values +0x14 ", 0) == 0);
	// Runs of words read as ranges, and a long line goes on.
	sfxt::lab::ClassDiscovery many;
	many.vtable = 0x1234;
	for (std::uint32_t o = 0; o < 0x400; o += 8) many.words.push_back({o, sfxt::lab::WordChange::OwnBuffer});
	many.words.push_back({0x400, sfxt::lab::WordChange::OwnBuffer});
	many.words.push_back({0x404, sfxt::lab::WordChange::OwnBuffer});
	const std::vector<std::string> wrapped = sfxt::lab::Describe(many, 200);
	CHECK(wrapped.size() > 1);
	for (const std::string& line : wrapped) CHECK(line.size() <= 200 + 16);
	CHECK(wrapped.back().find(" +0x3F8 +0x400..+0x408") != std::string::npos);
}

void TheScratchRecordsAreNoSave() {
	auto b = std::make_unique<Battle>();
	const BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, 3);
	sfxt::lab::DiscoverChangingWords(s);
	CHECK(b->plain.Key().JustRecorded(sfxt::lab::kScratchSecond).size() == 0x80);
	CHECK(b->plain.Key().Newest(key) != nullptr); // the save is still in the ring, found by its id as a load finds it
	CHECK(b->plain.Key().JustRecorded(key).empty());
}

} // namespace

int main() {
	ThePointerAndTheCounterAreListedForTheirClass();
	TheScratchRecordsAreNoSave();
	return 0;
}
