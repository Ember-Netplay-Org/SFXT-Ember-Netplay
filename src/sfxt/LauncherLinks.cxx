// The launcher's bringing forward of a game that is already running, after a link was handed to it (LauncherLinks.hxx).
#include "LauncherLinks.hxx"

#include "launcher/WindowForward.hxx"

#include <windows.h>

namespace sfxt {
namespace launcherlinks {

namespace {

struct Search {
	DWORD pid;
	HWND window = nullptr;
};

// The game's own window: a visible top-level one of its process, with no owner.
BOOL CALLBACK TakeWindowOf(HWND window, LPARAM parameter) {
	auto& search = *reinterpret_cast<Search*>(parameter);
	DWORD owner = 0;
	GetWindowThreadProcessId(window, &owner);
	if (owner != search.pid || !IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
	search.window = window;
	return FALSE;
}

} // namespace

void FocusGame(unsigned long pid) {
	if (!pid) return;
	Search search{pid};
	EnumWindows(TakeWindowOf, reinterpret_cast<LPARAM>(&search));
	if (search.window) sf4e::launcher::BringForward(search.window, pid);
}

} // namespace launcherlinks
} // namespace sfxt
