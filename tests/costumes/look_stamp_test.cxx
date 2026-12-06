// The costume pictures' names and the stamp of what their folder was taken from (src/ember/SfxtLookStamp), and the
// grab format and framing rule versions the stamp and crop.txt carry (SfxtLookCache.hxx, preview/LookFit.hxx).

#include "ember/SfxtLookCache.hxx"
#include "ember/SfxtLookStamp.hxx"
#include "preview/LookFit.hxx"

#include <cstdio>
#include <string>

#include "test_support.hxx"

using namespace sfxte::costumes;

namespace {

void TheCacheIsKeyedByTheGameDataAndTheFormat() {
	CHECK_EQ(FileName({"RYU", 0}), std::string("RYU-1.png"));
	CHECK_EQ(FileName({"MGM", 0}), std::string("MGM-1.png"));
	CHECK_EQ(FileName({"KAZ", 2}), std::string("KAZ-3.png"));
	const CacheStamp stamp{"sfxt-data/0123abcd|sfxt-picks/89ef", 1};
	CHECK(ReadStamp(WriteStamp(stamp)) == stamp);
	CHECK(ReadStamp(WriteStamp(stamp)) != (CacheStamp{"sfxt-data/0123abcd|sfxt-picks/89ef", 2}));
	CHECK(ReadStamp(WriteStamp(stamp)) != (CacheStamp{"sfxt-data/ffff|sfxt-picks/89ef", 1}));
	CHECK(!ReadStamp(""));
	CHECK(!ReadStamp("only one line"));
	CHECK(!ReadStamp("data\nnot a number\n"));
	CHECK(!ReadStamp("\n1\n"));
	// The style is in the format: walled pictures and cut-outs never share a folder, and a folder of walled pictures
	// stays valid for LookStyle::Wall.
	CHECK_EQ(GrabFormat(sfxt::preview::LookStyle::Wall), 2);
	CHECK(GrabFormat(sfxt::preview::LookStyle::CutOut) != GrabFormat(sfxt::preview::LookStyle::Wall));
	// A new framing rule recrops every picture from its sources (crop.txt): the cut-outs' rule is version 5.
	CHECK_EQ(sfxt::preview::FitRule{}.version, 5);
}

// A custom slot's picture is named by its slot and the ten ids it shows, and read back from its name; the slot's prefix
// finds its older pictures. Any other name is no look.
void ACustomSlotsPictureIsNamedByItsColours() {
	const LookKey custom{"RYU", 1, CustomLook{2, {0, 1, 2, 10, 63, 0, 0, 33, 17, 5}}};
	CHECK_EQ(FileName(custom), std::string("RYU-2-c3-0001020a3f0000211105.png"));
	CHECK(SlotPrefix(custom) == std::string("RYU-2-c3-"));
	CHECK(!SlotPrefix({"RYU", 1})); // a costume's own colours have no slot
	CHECK(KeyOfStem("RYU-2-c3-0001020a3f0000211105") == custom);
	CHECK(KeyOfStem("KAZ-3") == (LookKey{"KAZ", 2}));
	CHECK(KeyOfStem("MGM-1") == (LookKey{"MGM", 0}));
	// The same costume in other colours, another slot, the costume's own: other names.
	CHECK(FileName({"RYU", 1, CustomLook{2, {}}}) != FileName(custom));
	CHECK(FileName({"RYU", 1, CustomLook{1, custom.custom->ids}}) != FileName(custom));
	CHECK(FileName({"RYU", 1}) == std::string("RYU-2.png"));
	for (const char* stem : {"", "RYU", "RYU-4", "RYU-0", "ryu-1", "RYUS-1", "RYU-1-", "RYU-1-c4-00000000000000000000",
			 "RYU-1-c1-0000000000000000000", "RYU-1-c1-000000000000000000000", "RYU-1-c1-40000000000000000000",
			 "RYU-1-c1-0000000000000000000G", "RYU-1-x1-00000000000000000000", "backdrop", "RYU-1.cut"})
		CHECK(!KeyOfStem(stem));
}

} // namespace

int main() {
	TheCacheIsKeyedByTheGameDataAndTheFormat();
	ACustomSlotsPictureIsNamedByItsColours();
	std::puts("look_stamp_test: ok");
	return 0;
}
