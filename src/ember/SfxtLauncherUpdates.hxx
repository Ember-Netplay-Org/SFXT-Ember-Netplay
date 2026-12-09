#pragma once

// The launcher's side of Ember's updates (docs/design/SFXT_UPDATER.md). The game finds an update (the library's launch check,
// News and the update prompt) and, on Update now, closes and starts this launcher with the library's update options
// (platform/ApplicationServices StartLauncherAfterExit: `--updates --locale <tag> [--install-offer <channel> <tag> <sha256>]
// --wait-pid <game>`); Updater.exe starts it with `--updates` when a player opens it, with `--updates --update-error` after an
// install that failed, and with nothing after one that worked. The launcher answers them as SF4 Ember's does: the Updates
// window (the library's ui/RecoverySurface) checks again, downloads, verifies and hands the package to Updater.exe, which
// waits for this launcher to end, installs it and starts the launcher again, so the next start is the new version's. An
// update that stopped part way is finished or undone before any start. Updater.exe runs from a copy in %TEMP% and finds the
// Visual C++ runtime the package carries along the PATH the launcher gives it (Launcher.cxx), as SF4 Ember's does.
//
// The options are read here (pure; tests/launcher/updates_test.cxx); the window and the waits are SfxtLauncherUpdates.cxx.

#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sfxte::launcherupdates {

// What the command line asks of updates.
struct Request {
	bool open = false;              // --updates: the Updates window comes before anything else
	bool failed = false;            // --update-error: Updater.exe could not install, and the window says so
	unsigned long waitPid = 0;      // --wait-pid <id>: the game that asked; the window opens once it is gone
	std::vector<std::string> offer; // --install-offer <channel> <tag> <sha256>: the update the player accepted in the game
	std::string locale;             // --locale <tag>: the game's interface language, for this run
};

// Reads the update option at argv[i] into `request`, moving i past the values it takes: true for one of the options above
// (a value missing at the end of the line is left out), false and nothing read for any other argument. The values are
// ASCII as Ember writes them; any other character reads as '?', which no channel, tag, digest or locale holds.
inline bool ReadOption(int argc, const wchar_t* const* argv, int& i, Request& request) {
	const auto value = [&]() -> std::string {
		if (i + 1 >= argc) return {};
		std::string ascii;
		for (const wchar_t* c = argv[++i]; *c; ++c) ascii += *c < 0x80 ? static_cast<char>(*c) : '?';
		return ascii;
	};
	const std::wstring option = argv[i];
	if (option == L"--updates") request.open = true;
	else if (option == L"--update-error") request.failed = true;
	else if (option == L"--wait-pid") request.waitPid = std::strtoul(value().c_str(), nullptr, 10);
	else if (option == L"--locale") request.locale = value();
	else if (option == L"--install-offer") {
		request.offer.clear();
		for (int word = 0; word < 3 && i + 1 < argc; ++word) request.offer.push_back(value());
	} else return false;
	return true;
}

// The launcher's log, a line at a time.
using Log = std::function<void(const std::string& line)>;

// --updates: the Updates window, once the game that asked (--wait-pid) and the launcher that started it have ended: both
// hold the package's files open, and the window may hand Updater.exe the folder at once. The exit code when this launcher
// ends there (the window closed, or Updater.exe took over), nothing when the player chose Start.
std::optional<int> OpenUpdates(const Request& request, const Log& log);

// Before a start: an update that stopped part way (the library's transaction journal in the package folder) goes to
// Updater.exe, which finishes or undoes it and starts the launcher again; one that cannot be restored opens the Updates
// window, and no game starts on half-replaced files. The exit code when this launcher ends here, nothing when it goes on.
std::optional<int> FinishInterruptedUpdate(const Log& log);

} // namespace sfxte::launcherupdates
