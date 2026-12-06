#pragma once

// What Ember makes of the game's present parameters, at the device's creation and at every Reset (D3D9Hooks): with the
// player's Borderless on, a full-screen request becomes a window, and vertical sync goes either way. A windowed D3D9
// device is not lost when its window is minimised or another program takes the focus, where an exclusive device is,
// and Ember then lays the window over the monitor it is on (src/ember/SfxtDisplayWindow). The game's own display
// setting stays what it is, so its full-screen window code (hide, WS_POPUP, SetFocus) stays consistent with it.
// Vertical sync off is SF4 Ember's rule (fD3D::BuildPresentParameters): with it on, Present waits for a vblank, so a
// pacing shift of a few milliseconds costs a whole refresh; the frame limiter keeps 60 fps.
//
// Pure: no Windows call, so the tests take it as it is. Includes: Windows and Direct3D 9.

#include <windows.h>
#include <d3d9.h>

namespace sfxt::game {

class DisplayPolicy {
public:
	explicit DisplayPolicy(bool borderless) : borderless_(borderless) {}
	// The parameters the device is made or reset with, from the game's request. True when the request was full screen
	// and is a window now: the caller lays that window over its monitor once it has been made or reset. The size and
	// every other field stay the game's (its buffer, multisampling and swap effect): only the windowed flag, the
	// refresh rate and the present interval change.
	bool Apply(D3DPRESENT_PARAMETERS& params);
	bool Borderless() const { return borderless_; }

private:
	bool borderless_;
};

inline bool DisplayPolicy::Apply(D3DPRESENT_PARAMETERS& params)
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
