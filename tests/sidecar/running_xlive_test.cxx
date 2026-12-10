// The xlive.dll a game runs on, as rooms compare it (RunningXlive.hxx, item 27): only an xlive.dll whose version resource
// names Ember's product is Ember's; XLiveLessNess's (no version resource) and any other is the game's own; a process with
// no xlive.dll loaded (this test) runs on none of Ember's; the build id's words for each.
#include <cstdio>
#include <cstring>

#include "RunningXlive.hxx"
#include "xlive/include/VersionResource.hxx"
#include "test_support.hxx"

using namespace sfxt::running_xlive;

namespace {

void OnlyEmbersProductIsEmbers() {
	CHECK(FromProductName(L"SFxT Ember") == Xlive::Embers);
	CHECK(FromProductName(L"") == Xlive::Games); // XLiveLessNess's xlive.dll has no version resource
	CHECK(FromProductName(L"Games for Windows - LIVE") == Xlive::Games);
	CHECK(FromProductName(L"SFxT Ember ") == Xlive::Games);
}

void AProcessWithoutXliveRunsOnNoneOfEmbers() {
	CHECK(Running() == Xlive::Games);
	CHECK(Running() == Xlive::Games); // read once, the same after
}

void TheBuildIdsWords() {
	CHECK(!std::strcmp(Name(Xlive::Embers), "ember"));
	CHECK(!std::strcmp(Name(Xlive::Games), "game"));
}

void AFileWithoutAVersionResourceHasNoProduct() {
	wchar_t self[MAX_PATH];
	CHECK(GetModuleFileNameW(nullptr, self, MAX_PATH) > 0);
	CHECK(xlive::version_resource::Read(self, L"ProductName").empty());
	CHECK(xlive::version_resource::Read(L"Z:\\no\\such\\file.dll", L"ProductName").empty());
}

} // namespace

int main() {
	OnlyEmbersProductIsEmbers();
	AProcessWithoutXliveRunsOnNoneOfEmbers();
	TheBuildIdsWords();
	AFileWithoutAVersionResourceHasNoProduct();
	std::puts("SfxtRunningXlive: ok");
	return 0;
}
