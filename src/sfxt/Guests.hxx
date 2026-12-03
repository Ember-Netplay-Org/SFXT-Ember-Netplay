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
// classes a fighter is built of, so both machines of a match must run the same set: the game data fingerprint says
// `;guests=on|off` (State). A feature that does not go in takes every other one out with it: all guests or none.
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
// A feature that went in, with its writes, for putting it back.
struct Feature {
	const char* name;
	std::vector<Write> writes;
};
// Every feature's bytes back (the last in first), and the list emptied.
void PutBack(std::vector<Feature>& features);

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

// Pac-Man's model (F7). His model has 238 bones, but the motion's body pose maps fewer of them: the copy into the bone
// matrices leaves the rest zero ("bone not found"). The fill-in takes those from the 51-bone pose of the same motion
// (its aux layer 1), by a fixed bone map. Tags: the counts that mark Pac-Man's poses and model, and his skeleton's
// names at two bones (69 "PLArm1", 66 "PCM_waist").
constexpr int kPacManModelBones = 238, kPacManBodyBones = 207, kPacManAuxBones = 51;
constexpr int kPacManArmBone = 69, kPacManWaistBone = 66;
// The aux pose's bone for a model bone, or -1 (the 46 pairs: 66->1, 67..103 -> 7..43, 104..108 -> 2..6, 196..198 ->
// 48..50).
int BoneSource(int modelBone);
constexpr int kBonePairs = 46;
// The bone checks' caches, emptied at each battle's reset (review F-guests-3: a VirtualQuery per pointer per bone per
// frame cost 10-20 s a battle in a rolled-back Pac-Man match). Within a battle the game's objects the checks read stay
// where they are, so a pointer is queried once.
// - ReadableRanges: the readable regions VirtualQuery has returned (up to kRanges, the oldest replaced).
// - Verdicts: what the checks found for a pointer (a motion is Pac-Man's or not, a skeleton is Pac-Man's or not).
class ReadableRanges {
public:
	static constexpr size_t kRanges = 32;
	// [at, at + n) inside one remembered region.
	bool Covers(const void* at, size_t n) const;
	void Add(const void* begin, const void* end);
	void Clear() { *this = ReadableRanges(); }

private:
	struct Range {
		uintptr_t begin, end;
	} ranges_[kRanges]{};
	size_t count_ = 0, next_ = 0;
};
// A VirtualQuery-like test: true and the region's bounds when `at` is committed, readable and not a guard page.
using RegionQuery = bool (*)(const void* at, const void** begin, const void** end);
// Readable through the cache: a query only when no remembered region covers the bytes.
bool CachedReadable(ReadableRanges& ranges, const void* at, size_t n, RegionQuery query);
class Verdicts;
// Empties every bone-check cache (ResetCaches' pure part).
void ClearBoneCaches(ReadableRanges& readable, Verdicts& motions, Verdicts& skeletons, Verdicts& otherAux);
class Verdicts {
public:
	static constexpr size_t kSlots = 16;
	// The verdict for a pointer, if one is kept.
	bool Find(const void* key, bool& verdict) const;
	void Set(const void* key, bool verdict);
	void Clear() { *this = Verdicts(); }

private:
	struct Slot {
		const void* key;
		bool verdict;
	} slots_[kSlots]{};
	size_t next_ = 0;
};
// Each fighter's aux pose, keyed by the body pose its bone copy reads (one fighter, one key: a Pac-Man mirror match
// keeps two). The motion update sets it right before that fighter's bone copy runs, on every frame and resimulated
// frame, so an entry is only read by the copy of the frame that set it. `last` is the module's single pose, for a copy
// whose key was never set: it does outlive a frame, within one battle; Clear (at each battle's reset) empties both,
// so nothing points into a battle that is gone.
class PoseStore {
public:
	static constexpr size_t kSlots = 8;
	// Sets (or with aux null, drops) the aux pose for a body pose.
	void Set(const void* body, const void* aux);
	// The aux pose for a body pose, or null.
	const void* Find(const void* body) const;
	const void* Last() const { return last_; }
	void Clear() { *this = PoseStore(); }

private:
	struct Slot {
		const void* body;
		const void* aux;
	} slots_[kSlots]{};
	size_t next_ = 0;
	const void* last_ = nullptr;
};
// The model texture alias list (K): the game's 26 Onimusha ogre entries, then Pac-Man's 20 (`packman_<n>.dds` ->
// `PCM_<n>`). Each entry as the list's builder 0x4DC140 lays it out: the file's name (an MSVC std::string, chars inline,
// size at +16, capacity 15 at +20), 4 bytes of padding, the alias (the same at +28), padding.
constexpr size_t kAliasEntry = 56, kOgreAliases = 26, kPacManAliases = 20, kAliases = kOgreAliases + kPacManAliases;
void BuildAliases(uint8_t (&list)[kAliases][kAliasEntry]);

// The arcade's story teams (J): the map build's entries are {id, MSVC std::string code at +4 (size +20, capacity +24),
// padding}; Mega Man's team is 11, Pac-Man's 25. Copies the game's range into `out` and adds an entry for each guest
// in `mask` (MGM, then PCM). The number of entries, or 0 when the range is not a short list of those entries (then the
// game's own range is built, unchanged).
constexpr size_t kStoryEntry = 32, kMaxStoryEntries = 32;
constexpr uint32_t kMegaManTeam = 11, kPacManTeam = 25;
size_t StoryTeams(const uint8_t* begin, const uint8_t* end, uint8_t (&out)[kMaxStoryEntries][kStoryEntry], uint8_t mask);
// The names the arcade's presentation gets for the two (C): Pac-Man's demo overlay files, the VS music of each.
constexpr const char* kDemoOverlay[2] = {"demo_PCM.emz", "demo_PCM.gfx"};
constexpr const char* kVsMusic[2] = {"/ui/sound/BGM_VS_MGM.acb", "/ui/sound/BGM_VS_PCM.acb"};

// The guests whose gate files exist (the Complete PC Fix's own check, v1.2): bit g for `resource\CMN\battle\chara\
// <C>\<C>.bac` and `<C>_01.obj.emo`, both files (not folders). `exists` answers for a path relative to the game folder.
uint8_t PresentGuests(bool (*exists)(const char* relative));
// The writes of a feature's byte sites for the guests in `mask` (kAnyGuest sites once any is).
std::vector<Write> SiteWrites(const Site* sites, size_t count, uint8_t mask, uintptr_t base);
// The online index: for each guest in `mask` whose code string is where the table says, its table entry from "UKN" to
// that string. Empty when a string is not what it should be.
std::vector<Write> CodeWrites(const Sites& sites, uint8_t mask, uintptr_t base);

// What the game data fingerprint says (GameData.cxx, `;guests=<Name(state)>`): every feature for the present guests went in, or none
// is in (not ported or wanted on this build, no guest's data, or one feature met other bytes or could not write, and
// Apply put the others back).
// `on-nobones`: every feature but Pac-Man's bone fill-in (SFXT_GUEST_BONES=0, for the lab's off/on run: a peer with
// it on is refused, in case the bones reach the sim).
enum class State { Off, On, OnNoBones };
const char* Name(State state);
State CurrentState();
// The guests the patches made playable (a Guest mask; 0 when CurrentState() is Off).
uint8_t Playable();
// A guest's code ("MGM"...): the guests have one costume (their data has no second), so a room or a forced pick
// clamps theirs to the first.
bool IsGuest(const char* code);

// DllMain, once the build is known and the patch overlay's hooks are in (the gate files are read through them):
// every feature, each with its I10 line. SFXT_GUESTS=0 leaves the game as it is (the `guests=off` peer of the tests).
void Apply(const OnlineBuild& build);
// DLL unload (not process exit): every feature's bytes back.
void Restore();
// After Apply, something the guests rely on did not go in (the sidecar's main hook commit, whose IntegrityHook lets
// Mega Man's and Pac-Man's files through): every guest feature is put back and the state is off, so the fingerprint
// (read later, on GameData's thread) says `guests=off` and the peer plays without them. Logs why, once.
void Withdraw(const char* why);
// Withdraw's rule on its parts (the tests): nothing when the guests are off already; else every feature back, the state
// off, nothing playable. True when it withdrew.
bool Withdraw(std::vector<Feature>& features, State& state, uint8_t& playable);
// A match starts, in every mode (MatchStart, Sidecar.cxx MatchSeedHook): forgets the poses, the readable regions and
// the verdicts of the match before, whose objects may be gone. Offline battles have no other reset.
void ResetCaches();
// A stepped battle starts (netplay, the lab: the sidecar's reset of its per-battle state): ResetCaches, and logs the
// battle before's bone cost if nothing did.
void BattleReset();
// Once per battle, at its result: `sidecar: guests: bones: <n> queries, <x> us`, the VirtualQuery calls of Pac-Man's
// bone checks and the time in them since the last line (nothing when there were none).
void LogBoneCost();

} // namespace sfxt::guests
