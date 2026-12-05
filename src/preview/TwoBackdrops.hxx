#pragma once

// The two-backdrop grab (docs/design/EMBER_COSTUMES.md 6.2): one frame of the Customize editor drawn so that its figure
// can be cut out exactly (CutOut.hxx). The editor's frame draws its scene into an offscreen target: first the backdrop
// (four draws with depth testing off: the wall, the poster with the fighter's name, the floor's shade), then the figure
// (from the first depth-tested draw on); the post-processing then reads that target and composites it onto the back
// buffer, and the UI follows. In the frame grabbed:
//   - the backdrop's draws (the scene's draws before its first depth-tested one) are left out: the scene target holds
//     the figure over black, and the game's own post-processing turns it into `finished`, the figure as the game
//     finishes it, over black;
//   - each of the figure's draws (every draw on the scene target from the first depth-tested one on, effects included)
//     is drawn twice more, into two targets of Ember's cleared black and white, each with a depth buffer of its own,
//     multisampled (4x where the device has it) so the figure's edges have coverage;
//   - as the game leaves the scene target, both are resolved and read, and the black one is resolved into the scene
//     target (when that is not multisampled itself), so the post-processing finishes the same anti-aliased figure;
//   - the back buffer is read right after the composite is drawn on it, before the UI.
// The scene target is learnt in the frame before the one grabbed (the target of its last depth-tested draw), so the
// backdrop is told by its target and its place, never by what it looks like; nothing else is changed in that frame.
// The draw hooks are installed with the first Arm and pass every draw through untouched while no grab is armed.
// Game thread (the device's); Direct3D 9.

#include "preview/PreviewImage.hxx"

#include <string>
#include <variant>

struct IDirect3DDevice9;

namespace sfxt::preview::twobackdrops {

struct Frames {
	Bgra black;    // the figure over black, before the post-processing
	Bgra white;    // the same over white
	Bgra finished; // the back buffer as the post-processing left it, over black
};

// What the grabbed frame held, for the log.
struct Counts {
	int backdrop = 0; // the scene's draws left out before the figure
	int figure = 0;   // the scene's draws from the figure's first on, drawn twice more
	int samples = 0;  // Ember's targets' multisampling (0: none)
	int sceneSamples = 0; // the game's scene target's (its MSAA setting; 0: none, and the figure is resolved into it)
};

// Grabs the frame after the next: the next one learns the scene target. Call at a Present, before the game draws on.
void Arm(IDirect3DDevice9* device);

struct Waiting {};
struct Grabbed {
	Frames frames;
	Counts drawn;
};
// The grab once it is over: its frames, or why there are none.
using Taken = std::variant<Waiting, Grabbed, std::string>;
// At each Present after Arm: Waiting while the grabbed frame is still to be drawn; once it is over (grabbed or not),
// Ember's targets are let go.
Taken Take();
// The grab armed is not wanted any more: nothing more is changed, Ember's targets are let go.
void Cancel();
// The device is about to be reset: Ember's targets are let go, as the reset needs every default-pool surface gone, and a
// grab under way fails (its frame can no longer be drawn whole), which the next Take reports.
void DeviceResetting();

} // namespace sfxt::preview::twobackdrops
