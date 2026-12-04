#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "../game/MemoryReader.hxx"
#include "../game/PortAddresses.hxx"

// Every costume the game data has is offered in the game's own menus, the Customize editor's costume pages above all
// (docs/design/EMBER_COSTUMES.md section 2; the maintainer's decision 2026-12-04: everything stays unlocked).
//
// The game keeps, per fighter, a word of costume flags in DLC::CharaCostumeAuthorizedFlags (holder C 0x11C8434 / S
// 0x11CE63C): a std::map<std::string, std::uint16_t> keyed by the fighter's code. Its fill from const.lua (C 0x7DFAD0 /
// S 0x7E4710, stdcall, the flags object) sets each fighter's word anew: bit 0, bits 0-2 for a fighter whose
// costume_num is 3 (the costumes in the data), 0x100 for unlock = 'default'. A licensed DLC content's costume records
// then add bit c and bit c + 8 for each costume c it sells (C 0x7E1670 / S 0x7E62B0). The menus offer costume c (0
// Original, 1 Swap, 2 Alternate) only while bit c + 8 is set: the editor's category window counts its costume pages by it
// (C 0x9725C0 / S CategoryWindow::vf53 0x976E70, the loop over 0x200 and 0x400), and its other checks read it through
// C 0x7E0950 / S 0x7E5590 (flags & 1 << (c + 8)). The battle's loader reads none of it: every costume's files are in
// every copy's data and a battle loads any of them.
//
// With every licence of the install's packs granted (Ember's xlive, Content.hxx), the words end with Swap's bit and not
// Alternate's: the editor offered Original and Swap (EMBER_COSTUMES.md). Ember's rule, at the fill that owns the words:
// a costume the data has (bits 0-2) is authorized (the same bit + 8); the licences can only add to it. Nothing a room
// sends or a battle reads changes; the save's custom colours of an Alternate costume become editable.
//
// The rules are plain functions over a reader of the game's memory, so the unit tests run them on maps they lay out;
// Apply hooks the running game.
namespace sfxt::costumes {

// The word's two halves: the costumes in the data (bits 0-2), and the costumes the menus offer (bits 8-10).
constexpr std::uint16_t kCostumesInData = 0x0007;
constexpr int kAuthorizedShift = 8;

// `flags` with every costume the data has authorized.
constexpr std::uint16_t WithEveryCostume(std::uint16_t flags)
{
	return static_cast<std::uint16_t>(flags | (flags & kCostumesInData) << kAuthorizedShift);
}

// Where the words are: the flags object the fill is given holds its std::map<std::string, std::uint16_t> (MSVC 2010,
// 32-bit: MemoryReader.hxx msvc) with the head node at +8 and the size at +0xC; a node holds the fighter's code at
// msvc::kNodeValue, its word at +0x28 (S 0x7E5590: *(_WORD *)(node + 40)) and its "is nil" byte at +0x2D.
constexpr std::size_t kFlagsHead = 0x08, kFlagsSize = 0x0C, kNodeFlags = 0x28, kNodeIsNil = 0x2D;
static_assert(kNodeFlags >= game::msvc::kNodeValue + game::msvc::kStringBytes, "the word comes after the key");
// The game's roster is 55; the map holds one word per fighter.
constexpr std::size_t kMaxNodes = 256;

// Every fighter's word in the flags object at `flags`, WithEveryCostume: the number of words it changed. Nothing is
// written unless the whole map reads as one first (every link and "is nil" byte readable, as many nodes as its size says,
// at most kMaxNodes): none otherwise. Its reads go through `memory`; its writes are the process's own.
std::optional<int> AuthorizeEveryCostume(const game::MemoryReader& memory, std::uintptr_t flags);

// DllMain, once the build is known: the fill's hook, with one line (`sidecar: costumes: ...`) each time the game fills.
void Apply(const game::PortAddresses::Costumes& sites);

} // namespace sfxt::costumes
