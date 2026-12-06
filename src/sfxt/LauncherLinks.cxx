// The launcher's bringing forward of a game that is already running, after a link was handed to it (LauncherLinks.hxx).
#include "LauncherLinks.hxx"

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

// The browser that took the click started this process, so Windows lets it change the foreground window; when it does
// not, the taskbar button flashes.
void FocusGame(unsigned long pid) {
	if (!pid) return;
	Search search{pid};
	EnumWindows(TakeWindowOf, reinterpret_cast<LPARAM>(&search));
	if (!search.window) return;
	AllowSetForegroundWindow(pid);
	if (IsIconic(search.window)) {
		// What the taskbar sends to a minimized window; the wait is bounded so a game that does not answer cannot hold us.
		DWORD_PTR ignored = 0;
		SendMessageTimeoutW(search.window, WM_SYSCOMMAND, SC_RESTORE, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
	}
	SetForegroundWindow(search.window);
	if (GetForegroundWindow() == search.window) return;
	FLASHWINFO flash{sizeof(flash), search.window, FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0};
	FlashWindowEx(&flash);
}

} // namespace launcherlinks
} // namespace sfxt
