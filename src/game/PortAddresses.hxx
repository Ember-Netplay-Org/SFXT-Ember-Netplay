#pragma once

// The typed address table of the port base, one per exe build (the rows: PortAddresses.inc, in BattleAddresses.inc's row
// form, which tools/check_addresses.py checks against the exes): the sidecar's boot hooks and patches, fast boot, the
// console colours, the main menu's LIVE Battle item and the costume flags' fill. The build is game::RunningExe's (BattleAddresses.hxx),
// the one detection of the process. A field whose VA is 0 is absent in that build. Includes: the standard library only.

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
};

const PortAddresses& PortAddressesFor(ExeBuild build);

} // namespace sfxt::game
