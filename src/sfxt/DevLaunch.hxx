#pragma once
// The developer's Versus: a game::BattleLaunch from switches, for one copy (the lab, acceptance runs) or the F9 pair
// (docs/guides/DEV_SWITCHES.md), and the harness's presses. A lab build's only. It goes through the same VersusLaunch
// and MenuFlow a room's match does.
//   SFXT_FORCE_PICKS="RYU/1/1,KEN,KAZ,JIN"  side 1 point, partner, side 2 point, partner; "/costume/colour" from 1, as
//                                            the game's request counts them (a guest has costume 1 only);
//                                            colour 2 takes a fourth number, the palette value of every cluster ("RYU/1/2/5")
//   SFXT_FORCE_STAGE="ELV/0"                 stage code and floor (from 0); default UWZ/0
//   SFXT_FORCE_RULES="3/99"                  rounds and round seconds; default 3/99
//   SFXT_FORCE_SEED=5eed0000                 the fighters' seed base, hex; default 5eed0000
// The launch is armed whenever the main menu is in front: the next Versus, whether the player enters it from the menu
// or the harness asks for it, is that match. <data dir>\command.txt (written by a harness, taken within a quarter
// second): "versus" enters Versus from the main menu with no pad press, "leave" leaves the battle for the main menu.

namespace sfxt::devlaunch {

// Reads the switches, once (DllMain): true when SFXT_FORCE_PICKS names a match.
bool Configure();

// Every pad update, on the game thread.
void Frame();

// The menu pads' update (Match's SetMenuPadDevelopment, a lab build's): SFXT_PRESS=1's press (a hex button mask written
// to <data dir>\press.txt, held on pad 0 for 6 frames), then Frame. `entries`: the 4 menu pad entries of 14 words.
void PadFrame(unsigned long* entries);

} // namespace sfxt::devlaunch
