#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "GuestSites.hxx"
#include "OnlineBuild.hxx"

// The five PS3/Vita guest characters (GUESTS; research sfxt-ps3chars-2026-11-22.md): Mega Man (MGM), Pac-Man (PCM),
// Toro (WHC), Kuro (BLC) and Cole (CMG). Their data ships with the Complete PC Fix, but the PC exe hides them; the
// Complete PC Fix's XLiveLessNess module patches that out, and Ember does not load that module. So the sidecar makes
// the same game changes itself, from its own code and tables (the ids, offsets and bytes are facts of the game).
// Community builds only (OnlineBuild::guests); Steam is not ported and keeps the game as it is.
// Each feature checks every original byte before it writes any, and goes in whole or not at all (a write that fails
// part-way puts back what it wrote). One I10 line per feature: `sidecar: guests: <feature> on|off (why)`.
// Netplay: what the features change runs before the battle (the lists, the select, the online index) or picks which
// classes a fighter is built of, so both machines of a match must run the same set: the room's fingerprint says
// `;guests=on|off|failed` (State).
// The rules are plain functions on byte arrays, so the unit tests run them; Apply patches the running game.
namespace sfxt::guests {

// One write of a feature: `size` bytes at `at`, which must hold `from` before and get `to`.
struct Write {
	uint8_t* at;
	uint8_t size;
	uint8_t from[kMaxSiteBytes];
	uint8_t to[kMaxSiteBytes];
};
enum class Outcome {
	On,      // every write is in
	Unknown, // some site holds other bytes (another build, or something patched it): nothing written
	Failed,  // a page could not be made writable: whatever was written is put back
};
// Checks every write's `from`, then writes them in order. `bad` (when given) gets the first write whose bytes differ
// or that failed.
Outcome WriteAll(const std::vector<Write>& writes, size_t* bad = nullptr);
// Puts each write's `from` back where it holds `to` (the last first).
void UndoAll(const std::vector<Write>& writes);

// A byte site of the table, rebased: its orig and patched bytes at `base + (va - 0x400000)`.
Write ByteWrite(const Site& site, uintptr_t base);
// A pointer that must hold `from` and gets `to` (both already rebased).
Write PointerWrite(uintptr_t at, uint32_t from, uint32_t to);

// A hook site's write: `jmp target` (or `call target`, the same five bytes the game's own call had) over its first
// bytes, the rest NOPs.
Write HookWrite(const Site& site, uintptr_t base, const void* target, bool call = false);

// The props (F5): the battle factory picks each fighter's UniqueControlComponent class by its code, so a guest's
// copy of the code becomes the class whose component carries its prop (Cody's holds the item on an option bone,
// Yoshimitsu's Mega Man's gun). The factory's copy only: the fighter keeps its code.
struct PropFlags {
	bool unflipped; // Toro's fan, Kuro's bat: Cody's component without its item's axis flip
	bool cole;      // Cole's amp: Cody's component with the amp's glow
};
// Rewrites the factory's copy of a fighter code (an MSVC std::string: 16 bytes of chars inline below capacity 16,
// size at +16, capacity at +20) when it is a guest's in `mask`, and says which of CDY's component copies it gets.
PropFlags RemapCode(uint8_t* code, uint8_t mask);
// Mega Man's menu model (F6): the customize preview's copy of his code (the same std::string layout) becomes YOS, whose
// menu component carries the gun. True when it did (Mega Man in `mask`).
bool MenuGunCode(uint8_t* code, uint8_t mask);
// The guests' item placement (CDY's vf18 places its knife with the axis vector 1,-1,-1,1 on both): 1,1,1,1, on option
// bone 22.
constexpr int kPropBone = 22;
extern const float kUnflipped[4];
// Cole's glow (his component's vf30, after CDY's own): the parameter CDY's pulse wrote at +0x3C0, scaled.
float ColeGlow(float pulse);
constexpr float kColeGlowY = 0.01f, kColeGlowZ = 0.005f;
// A copy of a vftable with its RTTI locator first (vftable[-1]) and 48 slots, the way CDY's component's is laid out
// (0xC4 bytes from the locator): copy[1] is the copy's vftable.
constexpr size_t kVftableCopy = 49;
void CopyVftable(const void* const* vftable, const void* (&copy)[kVftableCopy]);

// The guests whose gate files exist (the Complete PC Fix's own check, v1.2): bit g for `resource\CMN\battle\chara\
// <C>\<C>.bac` and `<C>_01.obj.emo`, both files (not folders). `exists` answers for a path relative to the game folder.
uint8_t PresentGuests(bool (*exists)(const char* relative));
// The writes of a feature's byte sites for the guests in `mask` (kAnyGuest sites once any is).
std::vector<Write> SiteWrites(const Site* sites, size_t count, uint8_t mask, uintptr_t base);
// The online index: for each guest in `mask` whose code string is where the table says, its table entry from "UKN" to
// that string. Empty when a string is not what it should be.
std::vector<Write> CodeWrites(const Sites& sites, uint8_t mask, uintptr_t base);

// What the room's fingerprint says (`;guests=<Name(state)>`): every feature for the present guests went in, none
// is ported or wanted on this build (or no guest's data is there), or one met other bytes or could not write.
enum class State { Off, On, Failed };
const char* Name(State state);
State CurrentState();
// The guests the patches made playable (a Guest mask; 0 unless CurrentState() is On).
uint8_t Playable();

// DllMain, once the build is known and the patch overlay's hooks are in (the gate files are read through them):
// every feature, each with its I10 line. SFXT_GUESTS=0 leaves the game as it is (the `guests=off` peer of the tests).
void Apply(const OnlineBuild& build);
// DLL unload (not process exit): every feature's bytes back.
void Restore();

} // namespace sfxt::guests
