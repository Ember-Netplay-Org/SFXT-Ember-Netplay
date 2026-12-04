// The launcher's one owner of the game folder (GameChoice.hxx): on a PC with both a Steam install and the Community copy
// (a fake Steam library beside the chosen copy, each with its SFTK.exe), the copy started is always the one the player
// named or chose before, never the Steam one, and a choice that lost its game is asked again.
#include "GameChoice.hxx"
#include "test_support.hxx"

#include <filesystem>
#include <fstream>

using namespace sfxt::gamechoice;
namespace fs = std::filesystem;

namespace {

bool HasGame(const std::wstring& folder) { return fs::exists(fs::path(folder) / kGameExe); }

void Touch(const fs::path& file) {
	fs::create_directories(file.parent_path());
	std::ofstream(file) << "MZ";
}

} // namespace

int main() {
	const fs::path root = fs::temp_directory_path() / "sfxt-game-choice-test";
	fs::remove_all(root);
	const fs::path steam = root / "Steam" / "steamapps" / "common" / "Street Fighter X Tekken";
	const fs::path community = root / "Games" / "SFxT Complete PC Fix v1.2";
	Touch(steam / "SFTK.exe");
	Touch(root / "Steam" / "steamapps" / "appmanifest_209120.acf");
	Touch(community / "SFTK.exe");
	const std::wstring c = community.wstring(), s = steam.wstring();

	// Named with --game (the folder, or its SFTK.exe): that copy, remembered for the next starts.
	Choice named = Choose(c, L"", HasGame);
	CHECK(named.folder == c && named.remember);
	CHECK(Choose(c + L"\\SFTK.exe", L"", HasGame).folder == c);
	CHECK(Choose(c + L"\\", L"", HasGame).folder == c);
	// The same folder named again is not written again.
	CHECK(!Choose(c, c + L"\n", HasGame).remember);
	// Nothing named: the remembered copy (the file's line), not the Steam library's.
	Choice kept = Choose(L"", c + L"\r\n", HasGame);
	CHECK(kept.folder == c && !kept.remember);
	// A player who chose the Steam copy gets it: the choice is theirs, not a lookup's.
	CHECK(Choose(L"", s, HasGame).folder == s);
	// A remembered copy that is gone, or nothing remembered: no folder (the launcher asks), however many games Steam has.
	CHECK(Choose(L"", (root / "Gone").wstring(), HasGame).folder.empty());
	CHECK(Choose(L"", L"", HasGame).folder.empty());
	// A named folder without the game is no choice either (the launcher says so).
	CHECK(Choose((root / "Games").wstring(), c, HasGame).folder.empty());

	fs::remove_all(root);
	return 0;
}
