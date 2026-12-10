#pragma once

// What the player's Borderless makes of the game's display, in two places. The game's mode (game/DisplayMode): with
// Borderless on, the game stays on its own full-screen path whatever its display setting says, and the player's own
// setting is what its config keeps. The present parameters at the device's creation and at every Reset (D3D9Hooks):
// with Borderless on, the full-screen request becomes a window, and vertical sync goes either way. A windowed D3D9
// device is not lost when its window is minimised or another program takes the focus, where an exclusive device is,
// and Ember then lays the window over the monitor it is on (src/ember/SfxtDisplayWindow).
//
// Why the game's full-screen path and not its windowed one: a windowed game puts its window back to its resolution's
// size at every WM_SIZE that differs from it and after every Reset (its display update, C 0x56CE20 / S 0x56D2D0), and
// takes a resize by the player as its new resolution (WM_EXITSIZEMOVE); its full-screen path does none of that, and its
// window code (hide, WS_POPUP, SetFocus) stays consistent with a window Ember lays over the monitor.
// Vertical sync off is SF4 Ember's rule (fD3D::BuildPresentParameters): with it on, Present waits for a vblank, so a
// pacing shift of a few milliseconds costs a whole refresh; the frame limiter keeps 60 fps.
//
// Pure: no Windows call, so the tests take it as it is. Includes: Windows and Direct3D 9.

#include <windows.h>
#include <d3d9.h>

#include <optional>

namespace sfxt::game {

// The game's display request as its app object holds it when its display update starts: the requested mode's full-screen
// word, and the flag that has this update apply the mode (the game's mode setter raises it: its options, Alt+Enter, a
// window size that differs from a windowed mode's).
struct ModeRequest {
	bool fullScreen = false;
	bool pending = false;
	bool operator==(const ModeRequest&) const = default;
};

class DisplayPolicy {
public:
	explicit DisplayPolicy(bool borderless) : borderless_(borderless) {}

	// The request the game's display update goes on with, from the one it holds, every frame. With Borderless on, a
	// windowed request becomes a full-screen one, raised so this update applies it: at the first frame a game started
	// in its windowed setting makes its own change to full screen (one Reset of the device it started with), and later
	// the game's full-screen option and Alt+Enter change nothing. The size is the game's: its resolution option still
	// works. The first request seen is the game's start-up mode, from its config: its full screen is the player's own
	// (SavedFullScreen).
	ModeRequest Hold(ModeRequest request);
	// The full screen the game's config save writes, from its mode's: the player's own while Borderless holds the mode,
	// so the game's setting is theirs when Borderless is off again.
	bool SavedFullScreen(bool modes) const;

	// The parameters the device is made or reset with, from the game's request. True when the request was full screen
	// and is a window now: the caller lays that window over its monitor once it has been made or reset. The size and
	// every other field stay the game's (its buffer, multisampling and swap effect): only the windowed flag, the
	// refresh rate and the present interval change.
	bool Apply(D3DPRESENT_PARAMETERS& params) const;

private:
	bool borderless_;
	std::optional<bool> playersOwn_; // the game's full screen at its first display update, under Borderless
};

inline ModeRequest DisplayPolicy::Hold(ModeRequest request)
{
	if (!borderless_) return request;
	if (!playersOwn_) playersOwn_ = request.fullScreen;
	if (!request.fullScreen) request = {.fullScreen = true, .pending = true};
	return request;
}

inline bool DisplayPolicy::SavedFullScreen(bool modes) const
{
	return playersOwn_.value_or(modes);
}

inline bool DisplayPolicy::Apply(D3DPRESENT_PARAMETERS& params) const
{
	const bool becameWindow = borderless_ && !params.Windowed;
	if (becameWindow) {
		params.Windowed = TRUE;
		params.FullScreen_RefreshRateInHz = 0; // a window has no refresh rate, and D3D9 refuses one with Windowed
	}
	if (params.PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE) params.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
	return becameWindow;
}

} // namespace sfxt::game
