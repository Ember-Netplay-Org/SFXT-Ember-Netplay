// SFxT Ember's menu backdrop pictures (src/ember/SfxtBackdrop): the catalog keeps the library's rules (a still to fall back
// on, prologue and opening frames only), never names an ending, and gives each frame a cache file of its own; the frames
// travel through SFxT Ember's own mailbox and cache folder.
#include <doctest/doctest.h>

#include "ember/SfxtBackdrop.hxx"
#include "platform/MovieFrameMailbox.hxx"

#include <set>
#include <string>

namespace frames = sf4e::movie_frames;
namespace mailbox = sf4e::platform::movie_frames;

TEST_CASE("SFxT's backdrop catalog keeps the library's rules")
{
	const frames::Catalog& catalog = sfxte::backdrop::Catalog();
	std::string why;
	CHECK_MESSAGE(frames::CatalogValid(catalog, why), why);
	CHECK(catalog.stills.size() == 11);
	CHECK(catalog.frames.size() >= 60);
	CHECK(catalog.frames.size() <= 120);
}

TEST_CASE("SFxT's backdrop shows the prologues and the opening, never an ending")
{
	std::set<std::string> files;
	for (const frames::Frame& frame : sfxte::backdrop::Catalog().frames) {
		const std::string movie = frame.movie;
		INFO(movie);
		CHECK(movie.find("ending") == std::string::npos);
		CHECK(movie.rfind("stream/CMN/movie/", 0) == 0);
		CHECK(frames::KindOf(movie) != frames::MovieKind::Other);
		files.insert(frames::FileName(frame));
	}
	CHECK(files.size() == sfxte::backdrop::Catalog().frames.size());
}

TEST_CASE("SFxT's frames go through a mailbox and a cache of its own, never SF4 Ember's")
{
	CHECK(mailbox::MailboxName(42) == L"Local\\SFxTEmberMovieFrame-42");
	const std::wstring cache = mailbox::CacheFolder();
	const std::wstring tail = L"\\SFxTEmber\\backdrop-frames-1";
	REQUIRE(cache.size() > tail.size());
	CHECK(cache.compare(cache.size() - tail.size(), tail.size(), tail) == 0);
}

TEST_CASE("SFxT's stage paintings are drawn without their texture's black band")
{
	for (const frames::Still& still : sfxte::backdrop::Catalog().stills) {
		INFO(still.archive);
		CHECK(still.paintedWidth == 1.f);
		CHECK(still.paintedHeight * 1024.f == doctest::Approx(960.f));
	}
}
