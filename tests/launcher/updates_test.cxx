// SFxT Ember's updates (docs/design/SFXT_UPDATER.md) where they are SFxT's own and the library's machinery is not: the
// repository its update check reads and the channel a beta starts on, its releases as that check reads them, the launcher's
// update options as the game writes them (SfxtLauncherUpdates.hxx), the package files the updater allows beyond its
// inventory (SfxtPackageFiles.cxx) and the update words, which name SFxT Ember and its game, never SF4's.
#include "common/Localization.hxx"
#include "common/PackageInventory.hxx"
#include "common/ProductIdentity.hxx"
#include "ember/SfxtLauncherUpdates.hxx"
#include "launcher/update/InstallOffer.hxx"
#include "launcher/update/github_release_client.hxx"
#include "test_support.hxx"

#include <nlohmann/json.hpp>

#include <cwchar>
#include <string>
#include <vector>

namespace {

using namespace sf4e::launcher;

std::string Lower(std::string text) {
	for (char& c : text) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
	return text;
}

void TheUpdateCheckReadsSfxtEmbersRepository() {
	const ember::ProductIdentity& product = ember::Product();
	CHECK_EQ(std::string(product.stableRepo), std::string("Ember-Netplay-Org/SFXT-Ember-Netplay"));
	CHECK_EQ(std::string(product.nightlyRepo), std::string());
	CHECK_EQ(std::string(product.releaseZipPrefix), std::string("sfxt-ember-"));
	CHECK(std::wstring(product.launcherExe) == L"sfxt-ember-launcher.exe" && std::wstring(product.updaterExe) == L"Updater.exe");
	CHECK(std::wstring(product.updateLog) == L"sfxt-ember-update.log");
	// A beta's player starts on Beta, which reads the repository above and takes its pre-releases; a finished release's
	// player starts on Stable, which reads the same one. Nightly has no repository: its check asks nothing.
	CHECK(ResolveUpdateChannel(std::nullopt, "1.0.0-beta.19") == UpdateChannel::Beta);
	CHECK(ResolveUpdateChannel(std::nullopt, "1.0.0") == UpdateChannel::Stable);
	CHECK_EQ(std::string(UpdateChannelRepo(UpdateChannel::Beta)), std::string(product.stableRepo));
	CHECK_EQ(std::string(UpdateChannelRepo(UpdateChannel::Stable)), std::string(product.stableRepo));
	CHECK_EQ(std::string(UpdateChannelRepo(UpdateChannel::Nightly)), std::string());
}

// A release as SFxT Ember publishes one (scripts/deploy.ps1): a pre-release v<version>, its zip and the zip's .sha256,
// the zip's digest from GitHub.
nlohmann::json Release(const std::string& version, const std::string& digest) {
	return {{"tag_name", "v" + version}, {"prerelease", true}, {"draft", false}, {"body", "SFxT Ember " + version},
		{"html_url", "https://github.com/Ember-Netplay-Org/SFXT-Ember-Netplay/releases/tag/v" + version},
		{"assets", nlohmann::json::array({
			{{"name", "sfxt-ember-" + version + ".zip.sha256"}, {"browser_download_url", "sums"}},
			{{"name", "sfxt-ember-" + version + ".zip"}, {"browser_download_url", "zip-" + version}, {"url", "api-" + version},
				{"digest", "sha256:" + digest}}})}};
}

void ABetaPlayerIsOfferedTheNextBeta() {
	const std::string digest(64, 'b');
	nlohmann::json releases = nlohmann::json::array({Release("1.0.0-beta.20", digest), Release("1.0.0-beta.19", std::string(64, 'a'))});
	// The repository's rolling "nightly" release is not a version, and is never offered.
	nlohmann::json rolling = Release("1.0.0-beta.21", digest);
	rolling["tag_name"] = "nightly";
	releases.push_back(rolling);
	const UpdateCheckResult found = ParseGithubReleases(releases.dump(), "1.0.0-beta.19", UpdateChannel::Beta);
	CHECK(found.ok && found.updateAvailable);
	CHECK_EQ(found.latestVersion, std::string("v1.0.0-beta.20"));
	CHECK_EQ(found.zipDownloadUrl, std::string("zip-1.0.0-beta.20"));
	CHECK_EQ(found.expectedSha256, digest);
	CHECK(!ParseGithubReleases(releases.dump(), "1.0.0-beta.20", UpdateChannel::Beta).updateAvailable);
	// beta.10 is newer than beta.9: the number, not the text.
	const nlohmann::json tens = nlohmann::json::array({Release("1.0.0-beta.10", digest)});
	CHECK(ParseGithubReleases(tens.dump(), "1.0.0-beta.9", UpdateChannel::Beta).updateAvailable);
	// Stable skips pre-releases, so a beta's player who chose Stable waits for 1.0.0.
	CHECK(!ParseGithubReleases(releases.dump(), "1.0.0-beta.19", UpdateChannel::Stable).updateAvailable);
	// SF4 Ember's zip in the same list is not SFxT Ember's package.
	nlohmann::json other = Release("1.0.0-beta.22", digest);
	other["assets"][1]["name"] = "sf4-ember-netplay-1.0.0-beta.22.zip";
	CHECK(!ParseGithubReleases(nlohmann::json::array({other}).dump(), "1.0.0-beta.19", UpdateChannel::Beta).ok);
}

// The game's Update now starts the launcher with ApplicationServices' words (StartLauncherAfterExit): these.
void TheLauncherReadsTheGamesUpdateOptions() {
	const InstallOffer offer{UpdateChannel::Beta, "v1.0.0-beta.20", std::string(64, 'c')};
	const std::wstring line = L"--updates --locale ja" + InstallOfferArguments(offer) + L" --wait-pid 4242 --game D:\\SFxT";
	std::vector<std::wstring> words;
	for (std::size_t at = 0; at < line.size();) {
		const std::size_t space = line.find(L' ', at);
		words.push_back(line.substr(at, space == std::wstring::npos ? std::wstring::npos : space - at));
		at = space == std::wstring::npos ? line.size() : space + 1;
	}
	std::vector<const wchar_t*> argv{L"sfxt-ember-launcher.exe"};
	for (const std::wstring& word : words) argv.push_back(word.c_str());
	sfxte::launcherupdates::Request request;
	std::vector<std::wstring> others;
	for (int i = 1; i < static_cast<int>(argv.size()); ++i)
		if (!sfxte::launcherupdates::ReadOption(static_cast<int>(argv.size()), argv.data(), i, request)) others.push_back(argv[i]);
	CHECK(request.open && !request.failed);
	CHECK_EQ(request.waitPid, 4242ul);
	CHECK_EQ(request.locale, std::string("ja"));
	CHECK(ParseInstallOffer(request.offer) == offer);
	CHECK(others == (std::vector<std::wstring>{L"--game", L"D:\\SFxT"}));

	// Updater.exe's after a failed install; an offer cut short at the end of the line is no offer.
	const wchar_t* failed[] = {L"sfxt-ember-launcher.exe", L"--updates", L"--update-error", L"--install-offer", L"prerelease", L"v1.0.0-beta.20"};
	sfxte::launcherupdates::Request after;
	for (int i = 1; i < 6; ++i) CHECK(sfxte::launcherupdates::ReadOption(6, failed, i, after));
	CHECK(after.open && after.failed && after.waitPid == 0);
	CHECK(!ParseInstallOffer(after.offer));
}

void AllowedIs(const wchar_t* path, bool allowed) {
	if (sf4e::package::IsAllowed(path) != allowed) std::fwprintf(stderr, L"%ls %ls\n", allowed ? L"refused" : L"allowed", path);
	CHECK(sf4e::package::IsAllowed(path) == allowed);
}

// What of a package the updater takes beyond the inventory's list: the costumes' own pictures by their names, and the
// library's button prompts and flags; nothing else in their folders, which is the player's.
void ThePackageAllowsSfxtEmbersPictures() {
	for (const wchar_t* path : {L"assets\\looks\\RYU-1.png", L"assets\\looks\\KAZ-3.cut.png", L"assets\\looks\\CMY-2.png",
			L"assets\\input\\xbox_a.png", L"assets\\flags\\flags.json", L"Updater.exe", L"PackageInventory.inc", L"patch\\manifest.json"}) {
		AllowedIs(path, true);
	}
	for (const wchar_t* path : {L"assets\\looks\\RYU-4.png", L"assets\\looks\\ryu-1.png", L"assets\\looks\\RYU-1.jpg",
			L"assets\\looks\\c1\\RYU-1.png", L"assets\\looks\\RYU-1-c2-00000000000000000000.png",
			L"assets\\looks\\mine.png", L"assets\\looks\\.png", L"assets\\selection\\RYU\\portrait.png", L"SfxtSidecar.run.dll",
			L"sfxt.env", L"..\\SFTK.exe", L"\\Windows\\x.dll"}) {
		AllowedIs(path, false);
	}
}

// The words the Updates window, Updater.exe and the game's update messages show, in every language: SFxT Ember's.
void TheUpdateWordsNameSfxtEmber() {
	std::string error;
	if (!sf4e::loc::testing::LayerOverlays(ember::Product().localeOverlays, error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		CHECK(false);
	}
	for (const char* language : {"en", "ja", "de", "fr", "es"}) {
		sf4e::loc::SetActive(sf4e::loc::ResolveLocale(language, "", {}));
		for (const char* key : {"launcher.update_failed", "recovery.d3d_failed", "updates.install_detail", "updates.close_detail",
				"updates.start_game", "updates.start_game_detail", "services.update_prepared", "update.no_zip_asset", "update.close_sf4",
				"update.download_failed", "update.missing_binaries", "update.notice.waiting_launcher", "update.notice.reopens"}) {
			const std::string text = Lower(sf4e::loc::T(key));
			const bool sf4 = text.find("sf4") != std::string::npos || text.find("ssfiv") != std::string::npos ||
				text.find("street fighter iv") != std::string::npos || text.find(" sidecar.dll") != std::string::npos ||
				text.find(" launcher.exe") != std::string::npos || text.find("sf4e") != std::string::npos;
			if (sf4) std::fprintf(stderr, "%s %s: %s\n", language, key, text.c_str());
			CHECK(!sf4);
		}
	}
	sf4e::loc::SetActive(sf4e::loc::ResolveLocale("en", "", {}));
	CHECK(std::string(sf4e::loc::T("update.missing_binaries")).find("sfxt-ember-launcher.exe") != std::string::npos);
}

} // namespace

int main() {
	TheUpdateCheckReadsSfxtEmbersRepository();
	ABetaPlayerIsOfferedTheNextBeta();
	TheLauncherReadsTheGamesUpdateOptions();
	ThePackageAllowsSfxtEmbersPictures();
	TheUpdateWordsNameSfxtEmber();
	return 0;
}
