#pragma once

// Ember's runtime hosted in SFxT (as SFV Ember's EmberHost hosts it in SFV, EMBER_LIBRARY.md sections 3, 10 and 12), and
// the composition of SFxT Ember's shell side: the overlay on the game's Direct3D 9 device (game/D3D9Hooks, SfxtOverlay),
// the shell over it (SfxtShell), the game's menu pads' owner (game/MenuPadHold) and the sidecar's developer windows.
//
// Every presented frame, on the game thread (the sidecar turns the render thread off), in this order:
//   1. the costumes' work on the frame as the game drew it (SfxtCostumes: the Customize mode driven, a costume's
//      picture taken), then the sidecar's own frame work (its developer pair's network pump);
//   2. from the first frame the game's main menu takes input: once the game data's fingerprint has been read (the build
//      id needs it) and the helper (sf4-net.exe, beside the sidecar, started in a kill-on-close job on a thread of its
//      own at the sidecar's start, while the game boots) is up, it is handed to the runtime, and the runtime starts, with
//      this copy's name and the game ready; from then on Ember's outer tick (ember::Tick: the runtime, the room client
//      and hosted server, the published frame);
//   3. the overlay draws the frame the tick published: the shell, then the developer windows.
// When the game's window closes or the game quits, the room is left as Leave room leaves it (the tick runs until the room
// has heard it, at most two seconds), then the helper stops and the settings still queued are written: always on the game
// thread, outside the tick. A quit on another thread (ExitProcess) asks the game thread to do it in its next frame and
// waits for it, at most three seconds.
//
// The runtime logs through spdlog; its lines go to sfxt.log, marked "ember".

struct IDirect3DDevice9;

#include <filesystem>
#include <string>

namespace sfxt::game {
class HookSet;
}

namespace sf4e::ui {
struct ShellView;
}

namespace sfxte {

// What the sidecar adds: its frame work before Ember's tick, its developer windows inside the overlay's frame (true
// while one takes the keys and the mouse), and a look at each frame once everything is drawn on it, Ember's shell
// included, before it is presented (the developer's grab, SFXT_GRAB). Any may be null. The rest is a lab build's only
// (docs/guides/DEV_SWITCHES.md): a player build leaves it empty.
struct SidecarLayer {
	void (*framePump)() = nullptr;
	bool (*developer)() = nullptr;
	void (*frameDrawn)(IDirect3DDevice9* device) = nullptr;
	// After each Ember tick: the dev room (SFXT_DEV_ROOM, SFXT_DEV_EDIT; src/ember/DevRoom).
	void (*afterTick)() = nullptr;
	// The folder the picker reads the game's pictures from (SFXT_ART_ROOT); empty: the game's own.
	std::filesystem::path artRoot;
	// A test copy's name (SFXT_NAME: the two-copy rig's player1, player2), never saved; empty: the profile's.
	std::string testName;
	// A test rig's pick file, taken at the pick's first use (SfxtPickStore UseRigPickFile); empty: none.
	std::filesystem::path rigPickFile;
	// After the game's part of each frame's shell view: what the bridge would send, stood in for (SFXT_DEV_CLASSES;
	// src/ember/DevBridge). Null: the view as the runtime and the game made it.
	void (*standInView)(sf4e::ui::ShellView& view) = nullptr;
	// A lab harness can exercise the actual shell navigation without a physical pad.
	unsigned (*menuPress)() = nullptr;
};

// DllMain, once: Ember's hooks (ExitProcess, Direct3DCreate9) into the port base's, which DllMain commits. `hookD3D9`
// false (SFXT_OVERLAY=0) installs nothing of Ember (the game keeps its menu pads and its LIVE Battle item);
// `presentHook` false (SFXT_PRESENT_HOOK=0) draws at the frame's end (game::D3D9Frames); `dataDir` is the sidecar's
// data folder where sf4-net.exe writes sf4-net.log.
void InstallEmber(sfxt::game::HookSet& hooks, const SidecarLayer& layer, bool hookD3D9, bool presentHook,
                  std::wstring dataDir);
// DllMain, once, after the hooks InstallEmber attached went in: the helper's process is asked for, on a thread of its
// own that runs once DllMain returns, while the game boots. Nothing when InstallEmber installed nothing.
void StartEmberHelper();

// The runtime has started. Any thread.
bool EmberRuntimeRunning();
// The main menu has been reached and the runtime waits for the game data's fingerprint or the helper's process (the
// shell says Ember is starting), and Ember's text is read (so saying it parses nothing on the game thread). Any thread.
bool EmberStarting();

} // namespace sfxte
