#pragma once

// The typed address table of the port base, one per exe build (the rows: PortAddresses.inc, in BattleAddresses.inc's row
// form, which tools/check_addresses.py checks against the exes): the sidecar's boot hooks and patches, fast boot, the
// console colours, the main menu's LIVE Battle item, the costume flags' fill, the app's error box and its display mode.
// The build is game::RunningExe's (BattleAddresses.hxx), the one detection of the process. A field whose VA is 0 is
// absent in that build. Includes: the standard library only.

#include "BattleAddresses.hxx"

#include <cstdint>

namespace sfxt::game {

struct PortAddresses {
	struct Boot { Code padUpdate, integrityCheck, titleWait; Global purecallHandler; } boot;
	struct Instance { Code multiInstanceCmp, saveXuidPush, spectatorRoundJump; } instance;
	struct FastBoot { Code titlePressWait, countdown, dialogOpen, padDevices, padAssign; } fastBoot;
	struct Colours { Code palette, tableBound, itemRef, idRef, offerRef, titleRef; Global table; } colours;
	struct LiveBattle { Code cases, nativeCase, exit; std::uint32_t busyOffset = 0; } liveBattle;
	struct Costumes { Code authorizedFill; } costumes;
	struct Audio { Code interleave, background, voiceReturn; } audio;
	// The app's error box and the app object's fields its own code reads (window, text, caption, exit code).
	struct Errors {
		Code errorBox;
		std::uint32_t window = 0, text = 0, caption = 0, code = 0;
	} errors;
	// The app's display update and config save, and the app object's words they read (the requested mode's full screen,
	// the flag that has the update apply it): game/DisplayMode.
	struct Display {
		Code update, saveConfig;
		std::uint32_t fullScreen = 0, pending = 0;
	} display;
};

const PortAddresses& PortAddressesFor(ExeBuild build);

} // namespace sfxt::game
