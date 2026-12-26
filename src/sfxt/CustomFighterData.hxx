#pragma once
// The data of the custom fighters (roster::Adopt, docs/design/EMBER_CUSTOM_FIGHTERS.md) as two copies compare it. The
// Ember SFxT Patch's manifest lists the built-in roster's files only, so its fingerprint says nothing about a fighter a
// game's const.lua adds; this hash does, and the game data fingerprint carries it (GameData.cxx, `;custom=<hash>`).
// Two copies whose custom fighters' files differ never meet in a room.
//
// What is read, for each fighter code, in the game folder (where the game's own fighters keep theirs):
//   <tree>\CMN\battle\chara\<CODE>\**           tree: patch, resource, stream
//   <tree>\CMN\battle\regulation\<any>\<CODE>\**
// Every file counts by its path (lower case, from the game folder) and size; a move, command or voice cue file (.bac,
// .bcm, .acb: the classes the patch calls gameplay) by its bytes too. A fighter with no file at all still counts by its code.
//
// No game code: folders and files only, so the tests run it on folders of their own.
#include <cstdint>
#include <string>
#include <vector>

namespace sfxt::customdata {

// The hash of the fighters' data under `game`, the codes in the order given (the roster's). `unreadable` gets what
// could not be read (a folder that stopped listing, a file whose size or bytes were refused), as paths from the game
// folder: the hash is then of what was read, and another copy's will differ.
std::uint64_t Hash(const std::wstring& game, const std::vector<std::string>& codes, std::vector<std::string>* unreadable = nullptr);

} // namespace sfxt::customdata
