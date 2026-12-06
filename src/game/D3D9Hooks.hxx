#pragma once

// The game's Direct3D 9 device, as an overlay draws on it: Direct3DCreate9, then the first device's CreateDevice, Present,
// Reset and its swap chain's Present, hooked once (every device shares d3d9.dll's code). The caller's present-parameters
// policy is applied at the device's creation and at each Reset (SF4 Ember's rule: vertical sync off, as fD3D::
// BuildPresentParameters does; with it on, Present waits for a vblank, so a pacing shift of a few milliseconds costs a
// whole refresh, and the frame limiter keeps 60 fps). It also makes the player's Borderless device (DisplayPolicy), where
// the game asked for full screen. While Present keeps failing, one line every 5 s says the state the game's window and
// device are in (an exclusive device a focus loss took, H2 of the black screen note).
//
// A finished frame reaches the overlay once, just before it is shown: through the device's Present (the usual place),
// through the swap chain's own Present when the game presents that way, or at the game's frame end (FrameEnded) when
// Present stopped passing the hook (another overlay's hook, or something that restores d3d9's bytes, took its entry
// after this one: lariat_tubman, Beta 9). Everything runs on the game thread: the sidecar turns the game's render thread
// off before the exe's entry point. Includes: Windows, Direct3D 9 and Detours.

#include <windows.h>
#include <d3d9.h>

#include "HookSet.hxx"

namespace sfxt::game {

// What the overlay does with the game's frames; any member may be null.
struct D3D9Frames {
	// The game's device was made, on `window` (its focus window, which takes the input). Again for a device made later.
	void (*created)(IDirect3DDevice9* device, HWND window) = nullptr;
	// The game's present parameters just before a device is made and before each Reset, never null: the caller's policy
	// (the display module's Borderless and vertical sync, game/DisplayPolicy).
	void (*presentParameters)(D3DPRESENT_PARAMETERS* params) = nullptr;
	// One finished frame, on the device that presents it, just before it is shown.
	void (*present)(IDirect3DDevice9* device) = nullptr;
	// Before the device's Reset (a window size or display mode change): what lives in the default pool goes now.
	void (*beforeReset)(IDirect3DDevice9* device) = nullptr;
	// After it, with its result; the back buffer may have a new size.
	void (*afterReset)(IDirect3DDevice9* device, HRESULT result) = nullptr;
	// One line for the log (a hook that failed, the device's mode, a fallback taken).
	void (*note)(const char* line) = nullptr;
};

// Direct3DCreate9's detour into the caller's hooks (a mismatch there when d3d9.dll has none), which hooks the rest as
// the game makes its first device, each step a HookSet of its own (a failure said through `note`). `presentHook` false
// leaves the device's Present alone, so every frame reaches the overlay at the frame end (SFXT_PRESENT_HOOK=0, the lab's
// way there).
void AttachD3D9(HookSet& hooks, const D3D9Frames& frames, bool presentHook);

// The game's frame end, called by its limiter's hook each frame: after two frame ends without a Present through the
// hook, on a device that is not lost, the frame goes to the overlay here.
void FrameEnded();

// Draws on the device's back buffer whatever the game left bound at Present (its offscreen target in some display modes:
// an overlay drawn there is never shown), with the states an overlay's draw needs set plain (the colour write mask, clip
// planes, vertex blending, sRGB, texture transforms, instancing, the mip range), inside its own scene; then every state
// and the game's target go back, as the game caches its states. False (said through `note`) when nothing could be drawn.
bool DrawOnBackBuffer(IDirect3DDevice9* device, void (*draw)(void* context), void* context);

} // namespace sfxt::game
