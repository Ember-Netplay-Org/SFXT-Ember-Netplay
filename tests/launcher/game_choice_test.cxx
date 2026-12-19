// The launcher's one owner of the game folder (GameChoice.hxx) and its folder check (GameCheck.hxx): on a PC with both a
// Steam install and the Community copy (fake folders, each with its SFTK.exe), the copy started is always the one the
// player chose or named, never the Steam one; --game is for one start unless --remember-game; each check's result and
// words, and none of the words tells a player to download anything; the sidecar's start word; the kept settings.
#include "GameCheck.hxx"
#include "GameChoice.hxx"
#include "LauncherSettings.hxx"
#include "StartSignal.hxx"
#include "test_support.hxx"

#include <filesystem>
#include <fstream>

using namespace sfxt::gamechoice;
using namespace sfxt::gamecheck;
namespace fs = std::filesystem;

namespace {

bool HasGame(const std::wstring& folder) { return fs::exists(fs::path(folder) / kGameExe); }

void Touch(const fs::path& file) {
	fs::create_directories(file.parent_path());
	std::ofstream(file) << "MZ";
}

void Choosing(const fs::path& root) {
	const fs::path steam = root / "Steam" / "steamapps" / "common" / "Street Fighter X Tekken";
	const fs::path community = root / "Games" / "SFxT Complete PC Fix v1.2";
	Touch(steam / "SFTK.exe");
	Touch(community / "SFTK.exe");
	const std::wstring c = community.wstring(), s = steam.wstring();

	// Nothing chosen and nothing named: none (the folder page asks), however many games Steam has.
	CHECK(Choose(L"", false, L"").folder.empty());
	// The remembered copy (the settings' value), not the Steam library's.
	const Choice kept = Choose(L"", false, c);
	CHECK(kept.folder == c && !kept.remember);
	// A player who chose the Steam copy has that choice: the check, not the choice, says it cannot be played.
	CHECK(Choose(L"", false, s).folder == s);
	// A remembered copy that is gone is still the choice: the launcher shows the player it is gone.
	CHECK(Choose(L"", false, (root / "Gone").wstring()).folder == (root / "Gone").wstring());
	// --game (the folder, or its SFTK.exe): that copy for this start, not remembered...
	const Choice named = Choose(c + L"\\SFTK.exe", false, s);
	CHECK(named.folder == c && !named.remember);
	CHECK(Choose(c + L"\\", false, L"").folder == c);
	// ... unless --remember-game, and then only when it differs.
	CHECK(Choose(c, true, s).remember);
	CHECK(!Choose(c, true, c + L"\n").remember);
	// The one suggestion: the launcher's own folder, when the game is beside it.
	CHECK(Suggestion(c + L"\\", HasGame) == c);
	CHECK(Suggestion((root / "Games").wstring(), HasGame).empty());
}

void Checking() {
	FolderFacts f; // nothing there
	CHECK(Judge(f) == GameCheck::FolderGone);
	f.exists = true;
	CHECK(Judge(f) == GameCheck::NoGame);
	f.exe = true;
	CHECK(Judge(f) == GameCheck::NotTheGame);
	f.data = true;
	CHECK(Judge(f) == GameCheck::Ok); // an SFTK.exe the manifest does not list: the sidecar decides
	f.build = ExeBuild::Community;
	f.release = DataRelease::Target;
	CHECK(Judge(f) == GameCheck::Ok);
	f.release = DataRelease::Outdated;
	CHECK(Judge(f) == GameCheck::OkOffline);
	f.build = ExeBuild::Steam;
	CHECK(Judge(f) == GameCheck::SteamCopy);
	f.build = ExeBuild::Retail2012;
	CHECK(Judge(f) == GameCheck::UnsupportedVersion);
	f.exe = false; // the order the player fixes them in: the missing game first
	CHECK(Judge(f) == GameCheck::NoGame);

	CHECK(Playable(GameCheck::Ok) && Playable(GameCheck::OkOffline) && !Playable(GameCheck::SteamCopy));
	CHECK(ExitCodeText(0xC0000135ul) == "0xC0000135");
	CHECK(BuildOf(false, false, "") == ExeBuild::Unlisted && BuildOf(true, false, "") == ExeBuild::Retail2012 &&
	      BuildOf(true, true, "Steam") == ExeBuild::Steam && BuildOf(true, true, "Community Fix v1.1") == ExeBuild::Community);

	// Every result has a name that reads back, words, and a second try only where it can help; no word says "download",
	// and only the offline result names v1.2.
	for (const Result& r : kResults) {
		CHECK(Parse(r.name) == r.check);
		const std::string line = Line({r.check, "error 5"});
		CHECK(*r.title && !line.empty() && line.find("{}") == std::string::npos);
		CHECK(line.find("ownload") == std::string::npos && std::string(r.title).find("ownload") == std::string::npos);
		CHECK((line.find("v1.2") != std::string::npos) == (r.check == GameCheck::OkOffline));
	}
	CHECK(!Parse("nothing"));
	CHECK(!*Of(GameCheck::SteamCopy).startLabel && !*Of(GameCheck::ExeChanged).startLabel && *Of(GameCheck::FolderGone).startLabel);
	CHECK(Line({GameCheck::WontStart, "Windows error 740"}).find("(Windows error 740). Choose the game folder again") != std::string::npos);
	CHECK(Line({GameCheck::CannotWrite, "D:\\Ember"}).find("write to D:\\Ember.") != std::string::npos);
}

void Signalling(const fs::path& root) {
	using namespace sfxt::startsignal;
	const std::wstring data = (root / "player1-data").wstring();
	fs::create_directories(data);
	CHECK(Read(data, 42) == Signal::None); // no word yet
	for (Signal s : {Signal::Ready, Signal::ExeUnknown, Signal::HooksFailed}) {
		CHECK(Write(data, s, 42));
		CHECK(Read(data, 42) == s);
		CHECK(Read(data, 4) == Signal::None); // an earlier start's word does not answer for this one
		CHECK(Read(data, 420) == Signal::None);
	}
	CHECK(Parse("ready 7\r\n", 7) == Signal::Ready && Parse("", 7) == Signal::None && Parse("readY 7", 7) == Signal::None);
	CHECK(!Write((root / "not-there").wstring(), Signal::Ready, 7));
}

void Remembering() {
	namespace ls = sfxt::launchersettings;
	CHECK(ls::FromJson(nlohmann::json::object()).saveQuestion == ls::SaveQuestion::Unasked);
	ls::Settings s{"D:\\Games\\SFxT", ls::SaveQuestion::StartedFresh};
	const ls::Settings back = ls::FromJson(ls::ToJson(s));
	CHECK(back.gameDirectory == s.gameDirectory && back.saveQuestion == s.saveQuestion);
	// An older store's v1.1 note is not read or written back.
	CHECK(!ls::ToJson(ls::FromJson({{"gameDirectory", "D:\\Games\\SFxT"}, {"offlineNoted", "D:\\Games\\SFxT"}})).contains("offlineNoted"));
	// The library's other launcher keys beside them, and a value of the wrong kind, read as nothing.
	CHECK(ls::FromJson({{"displayName", "player1"}, {"gameDirectory", 5}, {"saveQuestion", "copied"}}).gameDirectory.empty());
	CHECK(ls::FromJson({{"saveQuestion", "copied"}}).saveQuestion == ls::SaveQuestion::Copied);
}
} // namespace

int main() {
	const fs::path root = fs::temp_directory_path() / "sfxt-game-choice-test";
	fs::remove_all(root);
	Choosing(root);
	Checking();
	Signalling(root);
	Remembering();
	fs::remove_all(root);
	return 0;
}
