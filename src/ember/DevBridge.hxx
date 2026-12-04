#pragma once

// A lab build's stand-in for what SFxT's bridge would send the shell, which is not deployed yet (docs/design/EMBER_RANKS.md),
// so the screens that show it can be looked at with test players (docs/guides/DEV_SWITCHES.md):
//
//   SFXT_DEV_CLASSES=<name>:<band>[,<name>:<band>...]   each named player's class, band 1 to 10 (0: placing, the "?" a
//                                                        player with no settled rating shows), on every room member of
//                                                        that name and, for this copy's own name (SFXT_NAME), on the
//                                                        player's card as the rankings standing would give it
//   SFXT_DEV_POINTS=<fighter points>,<account points>   the player's own points as the bridge's points answer would
//                                                        count them, on the card (FP and AP)
//
// Only the shell's view of a frame is changed, after the runtime and the game have filled it (ShellGame::FillView): nothing
// is saved or sent, and a player build compiles none of it (cmake/sfxt_80_lab_sidecar.cmake).

namespace sf4e::ui {
struct ShellView;
}

namespace sfxte {

// Every frame, after the game's own part of the view. Game thread.
void FillDevBridge(sf4e::ui::ShellView& view);

} // namespace sfxte
