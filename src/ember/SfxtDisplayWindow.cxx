// The game's window under the player's Borderless setting (SfxtDisplayWindow.hxx).
#include "ember/SfxtDisplayWindow.hxx"

#include "ember/SfxtSettings.hxx"
#include "game/DisplayPolicy.hxx"
#include "netplay/PlayerPreferences.hxx"
#include "netplay/PlayerPreferencesRead.hxx"
#include "netplay/SettingsStore.hxx"
#include "sfxt/Sfxt.hxx"

#include <string>

namespace sfxte::display {

namespace game = sfxt::game;

namespace {

HWND s_window;      // the game's window (D3D9Frames::created)
bool s_borderless;  // the device just built is Ember's borderless window: the game asked for full screen

game::DisplayPolicy& Policy()
{
	// The player's choice, read at the game's first display update (before its first device) on the game thread, once for
	// the process.
	static game::DisplayPolicy policy(BorderlessChosen());
	return policy;
}

// The whole monitor the game's window is on. The game laid the window out as a full-screen one (WS_POPUP); its size and
// the device's buffers stay what the game asked for, so its picture, HUD and inputs are its own.
void LayOut(HWND window)
{
	if (!window) return;
	const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
	MONITORINFO info = {static_cast<DWORD>(sizeof info)};
	if (!monitor || !GetMonitorInfoW(monitor, &info)) {
		sfxt::Log("display: no monitor for the game's window (Win32 %lu): it keeps the game's own placement", GetLastError());
		return;
	}
	const RECT& area = info.rcMonitor;
	const LONG_PTR frame = WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
	const LONG_PTR edge = WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME;
	const LONG_PTR popup = static_cast<LONG_PTR>(WS_POPUP | WS_VISIBLE);
	SetWindowLongPtrW(window, GWL_STYLE, (GetWindowLongPtrW(window, GWL_STYLE) & ~frame) | popup);
	SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) & ~edge);
	const int width = static_cast<int>(area.right - area.left), height = static_cast<int>(area.bottom - area.top);
	if (!SetWindowPos(window, nullptr, area.left, area.top, width, height, SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED)) {
		sfxt::Log("display: the game's window could not be laid over its monitor (Win32 %lu)", GetLastError());
		return;
	}
	sfxt::Log("display: the game fills %ld,%ld %dx%d, the monitor its window is on", area.left, area.top, width, height);
}

} // namespace

bool BorderlessFrom(const nlohmann::json& launcher)
{
	sf4e::netplay::PlayerPreferences preferences;
	sf4e::netplay::ReadPlayerPreferences(launcher, preferences);
	return preferences.borderless;
}

bool BorderlessChosen()
{
	std::string error;
	const auto saved = settings::ReadSaved(settings::Store(), settings::View::Launcher, error);
	if (!saved) {
		sfxt::Log("display: Borderless off: the settings could not be read (%s)", error.c_str());
		return false;
	}
	const bool on = BorderlessFrom(*saved);
	sfxt::Log("display: Borderless %s", on ? "on: the game fills its monitor in a window, whatever its own display setting"
	                                        : "off: the game keeps its own display mode");
	return on;
}

game::ModeRequest ModeRequested(game::ModeRequest request)
{
	const game::ModeRequest held = Policy().Hold(request);
	if (held != request)
		sfxt::Log("display: the game asked for a window%s; Borderless keeps it on its full-screen path",
			request.pending ? "" : " at its start (its own setting)");
	return held;
}

bool SavedFullScreen(bool modes)
{
	const bool saved = Policy().SavedFullScreen(modes);
	if (saved != modes) sfxt::Log("display: the game's config keeps the player's own display setting (%s)", saved ? "full screen" : "windowed");
	return saved;
}

void PresentParameters(D3DPRESENT_PARAMETERS* params)
{
	if (!params) return;
	const DWORD interval = params->PresentationInterval;
	s_borderless = Policy().Apply(*params);
	if (interval != params->PresentationInterval)
		sfxt::Log("display: vertical sync off (present interval was 0x%lx)", static_cast<unsigned long>(interval));
}

void DeviceCreated(IDirect3DDevice9*, HWND window)
{
	s_window = window;
	if (s_borderless) LayOut(s_window);
}

void ResetFinished(IDirect3DDevice9*, HRESULT result)
{
	if (SUCCEEDED(result) && s_borderless) LayOut(s_window);
}

} // namespace sfxte::display
