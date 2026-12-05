#pragma once

// The controller layer's thread (pads/PadSlots.hxx): SDL3, through the library's SDL pad source (common/SdlPadSource),
// reads the pads the game cannot read through XInput, and each one gets an XInput slot no real XInput pad holds (the
// library's Slots), where the game's XInput reads find it (pads/GameImports).
//
// SDL lives on this thread alone: its start, its reads, opening and closing pads, their motors and its end. SDL's Windows
// backends start COM on the thread that starts them, and SF4 Ember's layer, which ran SDL on the game's thread, made the
// game's pad detection the risky site (notes/triage/CRASH_TRIAGE_PAD_HOTPLUG_2026-10-30.md). The game's thread only
// reads what this thread publishes.
//
// SDL is linked statically: no SDL3.dll comes with the sidecar.

namespace sfxt::pads {

// Starts the layer's thread, which first asks `wanted` (the player's setting, settings.json's controllerLayer; read on
// the layer's thread, off the game's) and then starts SDL, or says why the game reads the pads itself. DllMain, once,
// after PatchGameImports succeeded; returns at once (the thread runs once DllMain has returned).
void StartLayer(bool (*wanted)());

// The game's exit: the thread lets every pad go (motors stopped, slots back to XInput, SDL quit) on its own thread. Waits
// for it at most kStopWaitMs; any thread.
constexpr unsigned long kStopWaitMs = 500;
void StopLayer();

} // namespace sfxt::pads
