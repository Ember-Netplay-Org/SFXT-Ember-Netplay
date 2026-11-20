// Ember's files left in the game folder (LeftOvers.hxx, B163): what the launcher moves away, and what it never touches
// (the game's files, XLiveLessNess's xlive.dll, a portable drop-in's xlive.dll and ember.ini).
#include "LeftOvers.hxx"
#include "test_support.hxx"

#include <algorithm>

using namespace sfxt::leftovers;

namespace {

const File kGame{L"SFTK.exe", L"Street Fighter X Tekken"};
const File kGdf{L"GDFSFTK.dll", L"Street Fighter X Tekken"};
const File kXlln{L"xlive.dll", L""};                           // XLiveLessNess's (no Ember resource, no EmberNet export)
const File kEmberXlive{L"xlive.dll", L"SFxT Ember"};
const File kOldEmberXlive{L"xlive.dll", L"", true};           // an Ember xlive.dll from before its version resource
const File kSidecar{L"SfxtSidecar.dll", L"SFxT Ember"};
const File kOldSidecar{L"SfxtSidecar.dll", L""};              // early betas had no version resource
const File kZlib{L"zlib1.dll", L"zlib"};

bool Has(const std::vector<std::wstring>& names, const wchar_t* name) {
	return std::any_of(names.begin(), names.end(), [&](const std::wstring& n) { return SameName(n, name); });
}

void XliveIsEmbersOnlyByItsResourceOrExport() {
	CHECK(IsEmber(kEmberXlive));
	CHECK(IsEmber(kOldEmberXlive));
	CHECK(!IsEmber(kXlln));
	CHECK(!IsEmber(File{L"XLIVE.DLL", L"XLiveLessNess"}));
	CHECK(IsEmber(File{L"XLIVE.DLL", L"SFxT Ember"})); // names compare case-insensitively
}

void EmberNamesAndResourceCount() {
	for (const wchar_t* name : {L"SfxtLauncher.exe", L"sfxt-ember-launcher.exe", L"SfxtSidecar.run.dll", L"sfxt-bridge.exe",
	                            L"SfxtPatch.exe", L"sfxt.env"})
		CHECK(IsEmber(File{name}));
	CHECK(IsEmber(kOldSidecar));
	CHECK(IsEmber(File{L"something-new.dll", L"SFxT Ember"}));
	for (const File& f : {kGame, kGdf, kZlib, File{L"GGPO.dll"}, File{L"default_input.ini"}, File{L"ember.ini"},
	                     File{L"sfxt_xlive_compat.dll"}})
		CHECK(!IsEmber(f));
}

// The player's case (SFXT-15's bundle): a whole old release unpacked into the game folder.
void UnpackedReleaseMovesWhole() {
	const std::vector<File> folder = {kGame, kGdf, kEmberXlive, kSidecar, File{L"SfxtSidecar.run.dll", L"SFxT Ember"},
	                                  File{L"SfxtLauncher.exe"}, File{L"sfxt-bridge.exe"}, File{L"GGPO.dll"}, File{L"fmt.dll"},
	                                  File{L"spdlog.dll", L"spdlog"}, kZlib, File{L"sentry.dll", L"Sentry Native SDK"},
	                                  File{L"crashpad_handler.exe"}, File{L"crashpad_wer.dll"}, File{L"ember.ini"}};
	const std::vector<std::wstring> move = ToMove(folder, false);
	CHECK_EQ(move.size(), folder.size() - 2); // all but the game's two files
	CHECK(!Has(move, L"SFTK.exe"));
	CHECK(!Has(move, L"GDFSFTK.dll"));
}

// The DLLs other software ships too stay unless Ember's sidecar is beside them.
void SharedNamesNeedTheSidecar() {
	const std::vector<std::wstring> move = ToMove({kGame, kXlln, kZlib, File{L"GGPO.dll"}, File{L"fmt.dll"}}, false);
	CHECK(move.empty());
	const std::vector<std::wstring> withOld = ToMove({kOldSidecar, File{L"GGPO.dll"}, File{L"sfxt-bridge.exe"}}, false);
	CHECK_EQ(withOld.size(), size_t{3}); // an early beta's sidecar (no resource) counts by its name
}

// The install's own xlive.dll (XLiveLessNess, or a third party's offline stub with its sfxt_xlive_compat.dll, as the
// test PC's reference install has) stays beside an Ember left there; folders are never listed (files only).
void TheInstallsXliveStays() {
	const std::vector<std::wstring> move =
		ToMove({kGame, kXlln, File{L"sfxt_xlive_compat.dll"}, File{L"SfxtLauncher.exe"}, kOldSidecar, File{L"GGPO.dll"}}, false);
	CHECK_EQ(move.size(), size_t{3});
	CHECK(!Has(move, L"xlive.dll"));
	CHECK(!Has(move, L"sfxt_xlive_compat.dll"));
	CHECK(Has(move, L"SfxtLauncher.exe"));
}

// An old drop-in (Ember's xlive.dll and ember.ini, the Ember folder gone or inside the game folder) moves; a working
// portable drop-in (ember.ini naming an Ember folder elsewhere) keeps both.
void DropIn() {
	const std::vector<File> folder = {kGame, kOldEmberXlive, File{L"ember.ini"}};
	const std::vector<std::wstring> stale = ToMove(folder, false);
	CHECK_EQ(stale.size(), size_t{2});
	CHECK(Has(stale, L"xlive.dll"));
	CHECK(Has(stale, L"ember.ini"));
	CHECK(ToMove(folder, true).empty());
	const std::vector<std::wstring> mixed = ToMove({kEmberXlive, File{L"ember.ini"}, kSidecar, File{L"GGPO.dll"}}, true);
	CHECK_EQ(mixed.size(), size_t{2}); // a sidecar unpacked there still moves, with its GGPO
	CHECK(!Has(mixed, L"xlive.dll"));
}

void CleanFolderMovesNothing() {
	CHECK(ToMove({}, false).empty());
	CHECK(ToMove({kGame, kGdf, kXlln, File{L"GameuxInstallHelper.dll", L"Game Explorer Install Helper DLL"}}, false).empty());
}

} // namespace

int main() {
	XliveIsEmbersOnlyByItsResourceOrExport();
	EmberNamesAndResourceCount();
	UnpackedReleaseMovesWhole();
	SharedNamesNeedTheSidecar();
	TheInstallsXliveStays();
	DropIn();
	CleanFolderMovesNothing();
	return 0;
}
