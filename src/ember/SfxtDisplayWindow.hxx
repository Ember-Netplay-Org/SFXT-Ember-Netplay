#pragma once

// The game's window under the player's Borderless setting (game/DisplayPolicy): SFxT Ember's answer to the exclusive
// full-screen device. A D3D9 device in exclusive full screen is lost when its window is minimised or another program
// takes the focus; the game can then keep running with a black, topmost window, and the error box it shows when it
// gives up is owned by that window and hidden with it (notes/sfxt/field/triage-blackscreen-2026-12-06.md, H1 and H2).
//
// With Borderless on, the game runs on its own full-screen path whatever its display setting says (game/DisplayMode): a
// game set to windowed makes its change to full screen at its first frame (one Reset of the device it started with),
// and its full-screen option and Alt+Enter change nothing while Borderless is on. Its config keeps the player's own
// setting, so the game starts as they set it once Borderless is off. Where the game asks for full screen Ember builds a
// windowed device of the game's own size and lays the game's WS_POPUP window over the whole monitor it is on. The
// contract is split: Ember owns the rectangle, the device's windowed mode and the mode's full screen; the game keeps
// the rest of its full-screen behaviour, focus included (its display code, 0x56CE20, calls SetFocus on every frame),
// and its resolution option still works. The layout follows the device's creation and every successful Reset, and
// nothing else: with a windowed device a monitor change or a DPI change loses no device and causes no Reset, so the
// window keeps the place it had. The setting (PlayerPreferences::borderless, off by default) is read from this copy's
// launcher settings at the game's first device or display update, whichever comes first, as the player's name is
// (PlayerName), and a change applies at the next start.
//
// These are DisplayModeCalls' and D3D9Frames' calls (EmberHost composes the latter with the overlay's): game thread, in
// the game's order. Includes: Windows, Direct3D 9, the game's display policy and the Ember library.

#include <windows.h>
#include <d3d9.h>

#include <nlohmann/json.hpp>

#include "game/DisplayPolicy.hxx"

namespace sfxte::display {

// The preferences a launcher snapshot holds, narrowed to the one the device's policy reads: Borderless, off when the
// snapshot has nothing to say (the preferences' defaults).
bool BorderlessFrom(const nlohmann::json& launcher);

// The player's Borderless for this copy: the launcher settings beside the sidecar, read once (through the preferences'
// one reader, as the runtime reads them). False when they cannot be read.
bool BorderlessChosen();

// DisplayModeCalls::requested: the request the game's display update goes on with (DisplayPolicy::Hold).
sfxt::game::ModeRequest ModeRequested(sfxt::game::ModeRequest request);
// DisplayModeCalls::saved: the full screen the game's config save writes (DisplayPolicy::SavedFullScreen).
bool SavedFullScreen(bool modes);

// D3D9Frames::presentParameters: the device's parameters from the game's request (DisplayPolicy), remembering whether
// this device is Ember's borderless window so its creation and resets lay that window out.
void PresentParameters(D3DPRESENT_PARAMETERS* params);
// D3D9Frames::created: the game's window, laid over its monitor when this device is Ember's borderless window.
void DeviceCreated(IDirect3DDevice9* device, HWND window);
// D3D9Frames::afterReset's side: a successful reset lays the borderless window out again. The game does not reposition
// it after a full-screen reset (it only shows and focuses it), so the layout made here holds.
void ResetFinished(IDirect3DDevice9* device, HRESULT result);

} // namespace sfxte::display
