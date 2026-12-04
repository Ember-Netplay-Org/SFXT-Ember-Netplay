#pragma once

// The host for Ember's interface on SFxT: Dear ImGui drawn into the game's own Direct3D 9 frames (the device's hooks
// are game/D3D9Hooks), with the keyboard and the mouse routed to it. What it draws is plugged in with SetOverlayUi: the
// shell (SfxtShell) and the sidecar's developer windows. This file is only the D3D9 side, as SF4 Ember's sf4e__Overlay is
// SF4's: the ImGui context, its DX9 and Win32 backends, Ember's pictures and the window procedure.
//
// One ImGui context for the process, made at the first frame: a device Reset (a window size or mode change) only lets
// the DX9 backend's default-pool objects go before it and makes them again at the next frame, so the font atlas and the
// pictures (managed textures) survive it, and nothing is baked twice in the game's 32-bit address space (SF4's EMBER-70).
// A new device (the game made another) takes the backends and the pictures over to it.
//
// Threads: the game thread presents (the sidecar turns the render thread off) and runs the window procedure. Window
// messages reach ImGui through Ember's Win32 input bridge, applied at the start of each frame
// (ui/Win32InputBridge.hxx), and the context is replaced only under Ember's OverlayLifecycle.

#include "ui/Win32Input.hxx"

#include <windows.h>
#include <d3d9.h>

#include <filesystem>
#include <functional>

namespace sfxte {
class PictureStore;
}

namespace sfxte::overlay {

struct OverlayUi {
	// Before ImGui's frame, after the backends': the frame's input that is not the window's (the pads).
	std::function<void()> beginFrame;
	// Inside the frame: what the interface shows. `capture`: its menus take the keys and the mouse (with the focus).
	struct Shown {
		bool capture = false;
		sf4e::ui::F10Owner f10 = sf4e::ui::F10Owner::Game;
	};
	std::function<Shown()> draw;
	// Inside the frame, after `draw`: the sidecar's developer windows; true while one takes the keys and the mouse.
	std::function<bool()> developer;
	// The window's thread, for each key message ImGui has seen: true keeps it from the game.
	std::function<bool(unsigned message, unsigned key)> takesKey;
	// The window's thread, for every message before Ember's menus see it: true when it was taken (go now's Enter, fight
	// chat's keys).
	// `free`: the window has the focus and nothing of Ember's holds its keys.
	std::function<bool(UINT message, WPARAM w, LPARAM l, bool free)> takesMessage;
	// Any time: something of the interface besides its menus holds the keys now (fight chat's message box).
	std::function<bool()> holdsKeys;
	// The window lost the focus, or the display is about to be reset: what held the keys lets go.
	std::function<void()> released;
	// The game's window is closing (WM_CLOSE): once, before the game handles it.
	std::function<void()> closing;
	// The player's interface size, times the picture's own scale (1 at 1080 lines).
	std::function<float()> interfaceScale;
	// Where the game's pictures are read (Pictures): empty, the game's folder; a lab build's test folder (SFXT_ART_ROOT; an
	// empty one shows the picker with none of them).
	std::filesystem::path artRoot;
};

// The interface; until one is set the overlay draws nothing and the game keeps every input. Before the first frame.
void SetOverlayUi(OverlayUi ui);

// The device hooks' calls (game::D3D9Frames). Game thread.
void DeviceCreated(IDirect3DDevice9* device, HWND window);
void Frame(IDirect3DDevice9* device);
void BeforeReset(IDirect3DDevice9* device);
void AfterReset(IDirect3DDevice9* device, HRESULT result);

// The game's window, once its device is made; null before. Any thread.
HWND GameWindow();
// The game's window has the focus (WM_ACTIVATEAPP). Any thread.
bool GameWindowFocused();

// The device the overlay draws on, for a screen that makes textures of its own (Ember's pictures come through
// sf4e::ui::MenuArt(), EMBER_SHELL.md): null before the first frame. Game thread, inside a frame. A texture made on it
// belongs to that device: one made in D3DPOOL_MANAGED survives a Reset; when DeviceGeneration changes, the overlay has
// moved to a new device and every texture of the old one must be released.
IDirect3DDevice9* Device();
unsigned DeviceGeneration();

// The game's own pictures as textures on Device() (SfxtPictures: the faces and stage pictures of the picker and of the
// shared screens), made for the game's folder at the first call, then told each frame's number and device. Game thread,
// inside a frame.
PictureStore& Pictures();

} // namespace sfxte::overlay
