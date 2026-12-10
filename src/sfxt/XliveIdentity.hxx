#pragma once
// The xlive.dll this game runs on, as rooms compare it (item 27). Ember's (the launcher's redirect, or the drop-in's in the
// game folder) answers the game's GFWL calls and touches none of the game's code. The game folder's own (XLiveLessNess on
// the Community Fix, which the launcher starts only with SFXT_XLIVE=game) loads its modules, and its SFxT module rewrites
// the game's code where Ember patches it its own way (the costume fill, C 0x7DFFC0, the sidecar's "0 fighters widened").
// Every field copy whose room battles parted at checkpoint 30 (item 27, Beta 19 and 20) ran it against a copy on Ember's.
// The room's build id names it (sfxte::ReadBuildId), so two copies on different xlives never meet in a room.
#include <string>

namespace sfxt::xlive_identity {

enum class Xlive { Embers, Games };

// Ember's when the xlive.dll's version resource names Ember's product (LeftOvers.hxx kProduct), the game's otherwise. Pure.
Xlive FromProductName(const std::wstring& product);
// The xlive.dll loaded in this process, read once (a version resource: never from DllMain). Any thread.
Xlive Running();
// "ember" or "game", as the build id and the log name it.
const char* Name(Xlive xlive);

} // namespace sfxt::xlive_identity
