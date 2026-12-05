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

} // namespace

int main() {
	TheCacheIsKeyedByTheGameDataAndTheFormat();
	std::puts("look_stamp_test: ok");
	return 0;
}
