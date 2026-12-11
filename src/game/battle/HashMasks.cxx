#include "game/battle/HashMasks.hxx"

#include <algorithm>
#include <cassert>

#include "game/battle/FighterTail.hxx"
#include "game/battle/MotionTracks.hxx"
#include "game/battle/ProjectileFacing.hxx"

namespace sfxt::game {
namespace {

// FRaccie's GameplayStates numbered a memento's bytes from its +4 (he dropped its vftable word); one word of his list.
constexpr ByteRange HisWord(std::uint32_t his) {
	return {his + 4, his + 8};
}
constexpr ByteRange HisRange(std::uint32_t begin, std::uint32_t end) {
	return {begin + 4, end + 4};
}

constexpr const char* kPerMachine =
	"heap and image pointers and fields left uninitialised: equal in one process, never between two (FRaccie's PC/Deck "
	"frame-0 diff)";
constexpr ByteRange kWhole[] = {kWholeEntry};

// THE DISCOVERY RUNS (lab/CoverageAudit, X6; EMBER_ROLLBACK_INGAME.md "Results", 2026-12-03, Community exe, three battles:
// Ryu/Guile v Ken/Dhalsim, Cody/Vega v Pac-Man/Cole, Kazuya/Heihachi v Mega Man/Raven): every object recorded twice
// into two ring entries, its two mementos compared word by word. Two kinds of words differ, both of the ENTRY, not of
// the state, so a replayed save (written to another entry) differs there too and both scopes mask them:
//   own-buffer: pointers into the entry itself (its component table, sub-memento pointers);
//   entry-owned: the heap buffers each entry's own containers hold, std::vector {first, last, end} triples (the logged
//   values: first == last or a few elements on, end at the capacity, all in the heap), and words a record leaves as an
//   older record of that entry wrote them (the unused tail of a std::string's 16-byte inline buffer).
// The vectors' contents are hashed by value in both scopes (ClassMask::vectors, GameplayHash): their elements are the
// saved state itself (a record copies the object's vector into the entry's own), so a replay must reproduce them, and
// two machines must hold them alike but for the element words their PeersOnly groups mask (heap and image pointers).
constexpr const char* kOwnBuffer = "pointers into the memento's own entry (X6 discovery: an entry's own address)";
constexpr const char* kEntryOwned =
	"the heap buffers of containers each memento entry owns (std::vector first/last/end; X6 discovery): another entry, "
	"other addresses";

// The game's std::vector (MSVC 2010, as the scene request's std::string shows: its text at +0, size +0x10, capacity
// +0x14, the allocator +0x18): 16 bytes, {first, last, end, allocator}. Vectors back to back (Run, below) and their whole
// 16 bytes as masks (Whole).
// Whole vectors are masked: the allocator word holds no state, and its padding bytes are whatever the entry's memory
// held when the memento was built (no record writes them), so they differ between entries even in an empty vector,
// whose pointers X6 cannot see differ (the first in-game synctest, Windows desktop, 2026-12-03: a restore of frame 888
// "differed" in Projectile::Detail::Actor +0x208 in all 16 projectiles: the allocator of an empty vector at +0x1FC,
// the first of the array whose other six X6 found at +0x20C).
constexpr std::uint32_t kVectorSize = 16;
template <std::size_t N> constexpr std::array<ByteRange, N> Whole(const std::array<HashedVector, N>& vectors) {
	std::array<ByteRange, N> r{};
	for (std::size_t i = 0; i < N; ++i) r[i] = {vectors[i].offset, vectors[i].offset + kVectorSize};
	return r;
}
template <class T, std::size_t... N> constexpr auto Join(const std::array<T, N>&... parts) {
	std::array<T, (N + ...)> all{};
	std::size_t at = 0;
	((std::copy(parts.begin(), parts.end(), all.begin() + static_cast<std::ptrdiff_t>(at)), at += N), ...);
	return all;
}
constexpr std::array<ByteRange, 1> Range(std::uint32_t begin, std::uint32_t end) {
	return {{{begin, end}}};
}

// The Action component's three holders, each a std::vector of entries that embed a Collision::RectangleCollision
// (vftable, then {x, y, w, h}: its slots 2 and 3, S 0x4389E0 and S 0x579F30, return &x and &w). The fighter's memento
// and the projectile's copy the three vectors at the same distances from the first (Action::Component's memento,
// vf3_o28 S 0x88C040): the AttackHolder's 0x54-byte entries, the HitHolder's 0x50-byte ones 0x20C on, the BodyHolder's
// 0x34-byte ones 0x364 on.
// The rectangle is the entry's box in the world. S 0x88CD60 (attack) and S 0x88B810 (hit) write all four words for every
// entry the holder's category lists name (holder +0x98..+0x158: filled by vf8, S 0x88BA10, emptied by vf1, S 0x88B990),
// from the entry's box floats (+0x0..+0x10) and the actor's position and scale (each update: fighter S 0x8DC030,
// projectile S 0xB54360), and the collision code reads a rectangle only through those lists (S 0x8CDAF0, S 0x8CD760,
// S 0x8CEA70). A new entry is built on the stack with its rectangle left unwritten (S 0x496740 attack, S 0x496A10 hit:
// vftable set, the four words not), so an entry no list names carries whatever that stack held, and a replay's stack
// held other bytes. No code reads a body entry's rectangle in place (no call through an entry's +0x20 in the corpus).
// So the rectangle is either made from hashed words or never read, and the vftable before it is an image pointer every
// construction and copy sets (S 0x4970C0, S 0x4971E0, S 0x4976A0, S 0x497740, S 0x497800), the same in every entry of a
// process and another between Windows and Wine (0x0101F80C on the desktop, 0x00E2F80C under Proton: the camcross
// pair of 2026-12-04). The whole collision is masked in every entry; the rest of the entry (the attack entry's hit count
// +0x4C and pending-hit flag +0x50, AttackHolder vf5 S 0x88CBB0 and vf2 S 0x88CBE0) is hashed. Seen differing between
// a first play and its replay, all stack bytes in unlisted entries: desktop synctest, ELV/0 and MSR/0, frame 3681, projectile attack entry 2 +0x44, 0x1C7CA89A first, 0x1C7CA91A replayed; Proton, MSR/0,
// frame 1048, fighter #2's attack entry 0 +0x44, 0 first, 0x1492B290 replayed; desktop, 2026-12-03, frames 898 and 1125,
// fighter hit entries ({-1.48, 0, 0, 1.0} first, two heap words and the floats moved on by 8 replayed) and frame 1205,
// a fighter body entry's +0x24; Proton, HFP/0, Rolento/Poison v Law/Bryan, frame 3129 (1v1): a projectile's new hit
// entry {2, 0x639755FF, 0x168076D0, 0} first and 0x63975577 in the second word replayed, and its new attack entry
// {0x12129E80, 2, 0x639755FF, 0x168076D0}, the same stack words one word along (the 2v2 battle at 2280 alike).
constexpr const char* kHolderCollision =
	"an Action holder entry's embedded RectangleCollision: an image pointer and the world rectangle, made from hashed words "
	"for the entries the collision code reads and stack bytes in the others (HashMasks.cxx, the holders)";
constexpr std::uint32_t kCollisionSize = 0x14; // vftable, x, y, w, h
constexpr ByteRange CollisionAt(std::uint32_t at) {
	return {at, at + kCollisionSize};
}
constexpr ByteRange kAttackCollision[] = {CollisionAt(0x38)};
constexpr ByteRange kHitCollision[] = {CollisionAt(0x34)};
constexpr ByteRange kBodyCollision[] = {CollisionAt(0x20)};
constexpr MaskGroup kAttackEntry[] = {{MaskScope::Both, MaskWhen::Always, kAttackCollision, kHolderCollision}};
constexpr MaskGroup kHitEntry[] = {{MaskScope::Both, MaskWhen::Always, kHitCollision, kHolderCollision}};
constexpr MaskGroup kBodyEntry[] = {{MaskScope::Both, MaskWhen::Always, kBodyCollision, kHolderCollision}};

// What a vector's elements hold. Values: small integers, equal between two machines, hashed in both scopes. Pointers:
// every element a heap address of the battle's objects (16-aligned or an object's member), another on every machine and
// the same across a replay: hashed in one process, their count alone between peers. PointerRecords: 12-byte records
// {a heap pointer, 0, a word}, the pointer masked between peers.
constexpr const char* kHeapPointers =
	"heap pointers to the battle's objects: equal in one process, other addresses on every machine (camcross pair, "
	"2026-12-04)";
constexpr ByteRange kFirstWord[] = {{0, 4}};
constexpr MaskGroup kPointerElement[] = {{MaskScope::PeersOnly, MaskWhen::Always, kFirstWord, kHeapPointers}};
enum class Holds : std::uint8_t { Values, Pointers, PointerRecords };
using enum Holds;
constexpr HashedVector Vector(std::uint32_t at, Holds holds) {
	switch (holds) {
	case Pointers: return {at, 4, kPointerElement};
	case PointerRecords: return {at, 12, kPointerElement};
	case Values: return {at};
	}
	return {at};
}
// Vectors back to back from `first`, each holding what `holds` says.
template <std::size_t N>
constexpr std::array<HashedVector, N> Run(std::uint32_t first, const std::array<Holds, N>& holds) {
	std::array<HashedVector, N> r{};
	for (std::size_t i = 0; i < N; ++i) r[i] = Vector(first + kVectorSize * static_cast<std::uint32_t>(i), holds[i]);
	return r;
}

// A holder as its constructor lays it out (Community exe): {vftable, its entries' vector at +4, ..., its category
// lists}, each list 16 bytes made by C 0x5466F0: a std::vector of pointers to the holder's own entries, which the
// holder's slots fill from an attack's categories and empty (the HitHolder's vf8 S 0x88BA10 and vf1 S 0x88B990) and
// through which the collision code reads the entries (above). So every list holds Pointers, whichever categories a
// fighter's moves use. The field desync of 2026-12-04 (notes/sfxt/field/2026-12-04-desync): the lists were typed by
// what runs had seen in them, and the ones never seen filled were hashed by value; Steve's moves fill the HitHolder's
// ninth list (fighter memento +0x1FB4) and Bob's the AttackHolder's sixth (+0x1D7C) with one entry's address (the hit
// lists' elements are 0x50 apart, the hit entry's size), which ended matches between two healthy machines.
struct HolderLayout {
	std::uint32_t entrySize;
	std::span<const MaskGroup> entryGroups;
	std::uint32_t listsAt; // the first category list, from the holder
	std::size_t lists;
};
constexpr std::uint32_t kHolderEntries = 4; // every holder's entries vector, after its vftable
constexpr HolderLayout kAttackHolder{0x54, kAttackEntry, 0x9C, 6}; // C 0x478D00
constexpr HolderLayout kHitHolder{0x50, kHitEntry, 0x98, 12};      // C 0x478F00: 3 groups of 4 lists
constexpr HolderLayout kBodyHolder{0x34, kBodyEntry, 0x14, 1};     // C 0x479110
template <const HolderLayout& H> constexpr std::array<HashedVector, 1 + H.lists> Holder(std::uint32_t holder) {
	std::array<HashedVector, 1 + H.lists> r{};
	r[0] = {holder + kHolderEntries, H.entrySize, H.entryGroups};
	for (std::size_t i = 0; i < H.lists; ++i)
		r[1 + i] = Vector(holder + H.listsAt + kVectorSize * static_cast<std::uint32_t>(i), Pointers);
	return r;
}
// The three holders, from the attack holder's entries vector: the hit holder 0x20C after it, the body holder 0x364.
constexpr auto ActionHolders(std::uint32_t attackVector) {
	const std::uint32_t attack = attackVector - kHolderEntries;
	return Join(Holder<kAttackHolder>(attack), Holder<kHitHolder>(attack + 0x20C), Holder<kBodyHolder>(attack + 0x364));
}

// Chara::Detail::Actor, the fighter (his "Chara@Battle@SFTK@XG@@" rows; the coordinator was excluded from them).
constexpr ByteRange kFighterPose[] = {HisRange(0x12C, 0x1A2C)};
// The component table's six words (src/sfxt/Sfxt.hxx kFighterComponentTable) and two more own-buffer words (X6).
constexpr ByteRange kFighterOwnBuffer[] = {{0x1BF8, 0x1C10}, {0x21C4, 0x21CC}};
// The Action holders' entries at +0x1C94, +0x1EA0 and +0x1FF8 and their lists (ActionHolders), then two runs typed by
// what their elements were seen to hold (local dumps of every lab and determinism run kept on 2026-12-04, about 2,000
// saves over every profile, and the camcross pair of 2026-12-04: the fighter's +0x206C was a Peers difference).
constexpr auto kFighterVectors = Join(ActionHolders(0x1C94), Run(0x204C, std::array{Values, Pointers, Pointers}),
                                      Run(0x2564, std::array{PointerRecords}));
// A vector of pointers each entry allocates anew (a record clones what they point at: the desktop synctest, 2026-12-03,
// the first restore of frame 888: four words 0x50 apart in the heap, other ones after the restore's record, in every
// fighter). Its elements are entry-owned like the triple; what they point at (a component sub-memento's own clones) is
// not hashed: a known gap, the next layer down.
constexpr auto kFighterPointerVectors = std::array{HashedVector{0x2030}};
constexpr auto kFighterEntryOwned = Join(Whole(kFighterVectors), Whole(kFighterPointerVectors), Range(0x2770, 0x2774),
                                         Range(0x277C, 0x2780), Range(0x28D4, 0x28D8));
constexpr ByteRange kFighterPerMachine[] = {
	HisWord(0x128),  HisWord(0x1B00), HisWord(0x1B20), HisWord(0x1B40), HisWord(0x1BD4), HisWord(0x1BDC), HisWord(0x1BE0),
	HisWord(0x1C0C), HisWord(0x1C84), HisWord(0x1C88), HisWord(0x1C8C), HisWord(0x1E98), HisWord(0x1FF0), HisWord(0x203C),
	HisWord(0x2040), HisWord(0x2044), HisWord(0x207C), HisWord(0x2080), HisWord(0x20CC), HisWord(0x20D0), HisWord(0x211C),
	HisWord(0x2120), HisWord(0x216C), HisWord(0x2170), HisWord(0x21BC), HisWord(0x21CC), HisWord(0x257C), HisWord(0x2580),
	HisWord(0x25AC), HisWord(0x260C), HisWord(0x263C), HisWord(0x28CC),
};
constexpr MaskGroup kFighter[] = {
	{MaskScope::Both, MaskWhen::Always, kFighterPose,
	 "the animation pose and bone matrices: render state a resimulation does not reproduce and gameplay does not read "
	 "(FRaccie: 12000 frames, 21 rollbacks; also 1 ULP apart between Windows and Proton)"},
	{MaskScope::Both, MaskWhen::Always, kFighterOwnBuffer, kOwnBuffer},
	{MaskScope::Both, MaskWhen::Always, kFighterEntryOwned, kEntryOwned},
	{MaskScope::PeersOnly, MaskWhen::Always, kFighterPerMachine, kPerMachine},
};

// Projectile::Detail::Actor (his "Actor@Detail@Projectile" rows, and SkipCameraRows).
constexpr ByteRange kProjectileCameraRows[] = {HisRange(net::kProjectileRowsBegin, net::kProjectileRowsEnd)};
constexpr ByteRange kProjectilePerMachine[] = {
	HisWord(0xBC),  HisWord(0xC0),  HisWord(0xEC),  HisWord(0x164), HisWord(0x168), HisWord(0x16C),
	HisWord(0x204), HisWord(0x378), HisWord(0x4D0), HisWord(0x51C), HisWord(0x520), HisWord(0x56C),
};
constexpr ByteRange kProjectileOwnBuffer[] = {{0xE4, 0xEC}, {0x510, 0x514}};
// The Action holders' entries at +0x174, +0x380 and +0x4D8 and their lists (ActionHolders). Memento +0x1FC..+0x20C is
// no vector: it is the attack holder's +0x8C..+0x9C (counters the constructor zeroes and the attack flags word, C5),
// hashed as the fighter's +0x1D1C..+0x1D2C are (until 2026-12-04 a vector of unseen contents, its triple masked).
constexpr auto kProjectileVectors = ActionHolders(0x174);
constexpr auto kProjectileEntryOwned = Whole(kProjectileVectors);
constexpr MaskGroup kProjectile[] = {
	{MaskScope::Both, MaskWhen::Always, kProjectileOwnBuffer, kOwnBuffer},
	{MaskScope::Both, MaskWhen::Always, kProjectileEntryOwned, kEntryOwned},
	{MaskScope::Both, MaskWhen::FacesCamera, kProjectileCameraRows,
	 "matrix rows 0..2 of a projectile facing the camera: the camera's render product (R26, ProjectileFacing.hxx)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kProjectilePerMachine, kPerMachine},
};

// Team::Detail::Actor and Vfx::PostEffectActor: one word each between peers (his "Team@Battle" and "PostEffectActor@Vfx"
// rows), and what X6 found.
constexpr ByteRange kHisWordC[] = {HisWord(0xC)};
constexpr ByteRange kTeamOwnBuffer[] = {{0xC, 0x10}};
constexpr auto kTeamVectors = Run(0x64, std::array{Values});
constexpr auto kTeamEntryOwned = Whole(kTeamVectors);
constexpr MaskGroup kTeam[] = {
	{MaskScope::Both, MaskWhen::Always, kTeamOwnBuffer, kOwnBuffer},
	{MaskScope::Both, MaskWhen::Always, kTeamEntryOwned, kEntryOwned},
	{MaskScope::PeersOnly, MaskWhen::Always, kHisWordC, kPerMachine}};
constexpr ByteRange kWord4[] = {{0x4, 0x8}};
constexpr ByteRange kPostEffectEntryOwned[] = {{0x14, 0x18}};
constexpr MaskGroup kPostEffect[] = {
	{MaskScope::Both, MaskWhen::Always, kWord4, kOwnBuffer},
	{MaskScope::Both, MaskWhen::Always, kPostEffectEntryOwned, kEntryOwned},
	{MaskScope::PeersOnly, MaskWhen::Always, kHisWordC, kPerMachine}};

// The coordinators, the blackout and the projectile manager: entry-owned words only (X6).
constexpr auto kCharaCoordinatorVectors = Run(0x4, std::array{Pointers, Pointers});
constexpr auto kCharaCoordinatorEntryOwned = Whole(kCharaCoordinatorVectors);
constexpr MaskGroup kCharaCoordinator[] = {{MaskScope::Both, MaskWhen::Always, kCharaCoordinatorEntryOwned, kEntryOwned}};
constexpr auto kProjectileCoordinatorVectors = Run(0x4, std::array{Pointers});
constexpr auto kProjectileCoordinatorEntryOwned = Whole(kProjectileCoordinatorVectors);
constexpr MaskGroup kProjectileCoordinator[] = {{MaskScope::Both, MaskWhen::Always, kProjectileCoordinatorEntryOwned, kEntryOwned}};
// BlackOut: a std::deque at +0x10..+0x28 (IDA, Steam: the record and restore S 0x82C0B0 / 0x82C060 copy it with
// S 0x4ECC70, cleared by S 0x554520: {container proxy +0x10, map +0x14, map size +0x18, offset +0x1C, size +0x20, the
// allocator +0x24}). X6 saw only the proxy differ (empty then); during a super's blackout the map is a heap buffer too,
// different in every process (reference runs, EMBER_DETERMINISM.md cause C4). Its size is hashed; its structure is
// entry-owned (proxy, map, map size) or the deque's own history (offset), and its elements, the queued blackout
// requests, are not read: a known gap. (It was listed as a vector until 2026-12-03: see GameplayHash's vector rule.)
constexpr ByteRange kBlackOutEntryOwned[] = {{0x10, 0x20}, {0x24, 0x28}};
constexpr MaskGroup kBlackOut[] = {{MaskScope::Both, MaskWhen::Always, kBlackOutEntryOwned, kEntryOwned}};

// Whole classes (his blanked classes, R66, and the input director he never reached).
// The camera: hashed in one process, where a replay must reproduce it exactly (its own state is E12, BattleExtras.hxx).
// Until 2026-12-04 it was masked whole as "render state a resimulation leaves a few ULP off": it was the camera actor
// stepped again by every replay, up to 0.395 off. Between peers only the words the display decides are masked
// (EMBER_DETERMINISM.md section 7: two processes at 4:3 and 16:9, two 16:9 sizes, Windows and Proton, low and high
// quality): the aspect ratio, the field of view the camera derives from it and the projection's two scale terms. The
// position, target, distance and easing are hashed.
//
// Except the camera motion's aim, in both scopes (EMBER_DETERMINISM.md section 7, EMBER-207): vf15 (S 0x8A0610) starts
// a motion towards a point its caller takes on a fighter, and the motion's first update (S 0x8A09D0) puts its eye
// halfway from the shown camera's. A rollback leaves that point a few ULP off: a replay of a field match with one side's
// inputs 3 frames late (SFXT_DEV_REPLAY, 2026-12-11) played every checkpoint as the on-time replay did but 25560, where
// the aim set at frame 25550 differed by 1-60 ULP while every hashed word of both fighters was equal (the point comes
// from what no hash reads: the fighters' pose, masked above for the same reason). The aim is presentation: the shown
// EmCamera takes it over the easing of the other two, the view of the shown one and View::Director's copy of it follow,
// and no simulation code reads any of them (the projectiles' one read of the camera is R25's, skipped in netplay). The
// shown EmCamera's position and view are rebuilt every update from the two source EmCameras, the blend and the aim
// (S 0xAF8070, then S 0x8A0280), so masking them hides no state of their own: the sources and the blend stay hashed.
constexpr const char* kAimedView =
	"the shown camera's view, which carries the camera motion's aim: a point on a fighter that a rollback leaves a few "
	"ULP off (EMBER_DETERMINISM.md 7, EMBER-207)";
constexpr const char* kDisplayTerms = "each machine's display aspect: the projection's scale terms (EMBER_DETERMINISM.md 7)";
// View::Director's memento: +0x10 the view matrix and the projection's two scale terms, copied from the shown EmCamera.
constexpr ByteRange kViewMatrix[] = {{0x10, 0x50}};
constexpr ByteRange kViewProjection[] = {{0x50, 0x54}, {0x64, 0x68}};
constexpr MaskGroup kCamera[] = {{MaskScope::Both, MaskWhen::Always, kViewMatrix, kAimedView},
                                 {MaskScope::PeersOnly, MaskWhen::Always, kViewProjection, kDisplayTerms}};
// E12's region of the actor's +0xE0..+0x100: the motion's eye and target.
constexpr MaskGroup kCameraAim[] = {{MaskScope::Both, MaskWhen::Always, kWhole,
                                     "the camera motion's eye and target: a point on a fighter that a rollback leaves a "
                                     "few ULP off (EMBER_DETERMINISM.md 7, EMBER-207)"}};
// E12, each EmCamera (saved from its +0x10, past the padding its constructor S 0xAF85B0 never writes): +0x50 and +0x64
// the projection's scale terms, +0xD4 the aspect ratio and +0xD8 the field of view from it. The camera actor's own state
// (its regions without its unwritten padding) has no display word: hashed whole but for the aim.
constexpr std::uint32_t kLensBegin = 0x10;
constexpr ByteRange kLensDisplayTerms[] = {
	{0x50 - kLensBegin, 0x54 - kLensBegin}, {0x64 - kLensBegin, 0x68 - kLensBegin}, {0xD4 - kLensBegin, 0xDC - kLensBegin}};
// And +0xCC, +0xD0: the frustum's side-plane terms (the cosine and sine of half the field of view) that S 0xB5ECA0
// builds with the C runtime's tan and sqrt; Windows' and Wine's runtimes put them 1 ULP apart. Read by the Eva renderer's
// culling only (EMBER_DETERMINISM.md section 7).
constexpr ByteRange kLensRuntimeTerms[] = {{0xCC - kLensBegin, 0xD4 - kLensBegin}};
constexpr MaskGroup kLensDisplay = {
	MaskScope::PeersOnly, MaskWhen::Always, kLensDisplayTerms,
	"each machine's display: the aspect ratio, its field of view and the projection's scale terms (EMBER_DETERMINISM.md 7)"};
constexpr MaskGroup kLensRuntime = {
	MaskScope::PeersOnly, MaskWhen::Always, kLensRuntimeTerms,
	"sin/cos of half the field of view from each machine's C runtime: 1 ULP apart between Windows and Wine; feeds only the "
	"projection"};
constexpr MaskGroup kCameraLens[] = {kLensDisplay, kLensRuntime};
// The shown EmCamera (the actor's +0x64) also carries the aim: its view matrix (+0x10..+0x50) and its position and target
// (+0x90..+0xB0).
constexpr ByteRange kShownAim[] = {{0x10 - kLensBegin, 0x50 - kLensBegin}, {0x90 - kLensBegin, 0xB0 - kLensBegin}};
constexpr MaskGroup kShownLens[] = {kLensDisplay, kLensRuntime, {MaskScope::Both, MaskWhen::Always, kShownAim, kAimedView}};
constexpr ByteRange kAiOwnBuffer[] = {{0x1A4, 0x1A8}};
constexpr MaskGroup kAi[] = {{MaskScope::Both, MaskWhen::Always, kAiOwnBuffer, kOwnBuffer},
                             {MaskScope::PeersOnly, MaskWhen::Always, kWhole,
                              "the CPU player's own state, each machine's (FRaccie blanked it between peers)"}};
// Four std::strings (28 bytes each from +0x0: allocator word, 16-byte buffer, size, capacity). X6's values: a long
// string's buffer holds its heap pointer (each entry its own, 0x80 apart) and garbage after it; a short one keeps an
// older record's bytes past its end (0xE/0xF, 6/0xF in an unchanged director). The sizes stay hashed.
// With each string's allocator word (+0x18 of it), as the vectors' (see Vectors).
constexpr ByteRange kTrainingStringBuffers[] = {{0x4, 0x14}, {0x1C, 0x30}, {0x38, 0x4C}, {0x54, 0x68}, {0x70, 0x74}};
constexpr MaskGroup kTraining[] = {
	{MaskScope::Both, MaskWhen::Always, kTrainingStringBuffers,
	 "the buffers of four std::strings: an entry's own heap pointer, or an older record's bytes past the end (X6)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole, "the training options, each machine's own (FRaccie blanked it between peers)"}};
constexpr ByteRange kProjectileManagerEntryOwned[] = {{0x28, 0x2C}};
constexpr MaskGroup kProjectileManager[] = {
	{MaskScope::Both, MaskWhen::Always, kProjectileManagerEntryOwned, kEntryOwned},
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "R66: hashed in one process; between peers once package B5 lists its per-machine words"}};
// The container's memento (record S 0x87B640, size S 0x87B6A0 = (arena + 23) & ~15): +4 points at the arena's copy,
// 16-aligned inside the entry, so +0x10 in an entry that starts aligned; +0x8..+0x10 is padding no record writes (the
// desktop synctest, 2026-12-03: a replay at frame 927 "differed" there, Vfx::Impl::Container #3 +0xC, 01/00).
constexpr ByteRange kVfxContainerPadding[] = {{0x8, 0x10}};
constexpr MaskGroup kVfxContainer[] = {
	{MaskScope::Both, MaskWhen::Always, kWord4, kOwnBuffer},
	{MaskScope::Both, MaskWhen::Always, kVfxContainerPadding,
	 "the padding before the arena's 16-aligned copy: bytes no record writes (an older record's)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "its arena of pooled effects holds heap pointers (FRaccie blanked it); hashed in one process, where R13's kills show"}};
constexpr MaskGroup kInputRings[] = {
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "its pad rings were never in FRaccie's proven peer sum (his walk did not reach them): unproven between peers"}};

// The gap regions (BattleExtras.hxx), in their saved bytes.
constexpr auto kTailLive = [] {
	std::array<ByteRange, std::size(net::kFighterTailLive)> live{};
	for (std::size_t i = 0; i < live.size(); ++i) {
		live[i] = {static_cast<std::uint32_t>(net::kFighterTailLive[i].begin - net::kFighterTailBegin),
		           static_cast<std::uint32_t>(net::kFighterTailLive[i].end - net::kFighterTailBegin)};
	}
	return live;
}();
constexpr ByteRange kMotionActionWords[] = {{static_cast<std::uint32_t>(kMotionAction - kMotionBegin),
                                             static_cast<std::uint32_t>(kMotionAction - kMotionBegin + kMotionActionSize)}};
constexpr auto kTrackWords = [] {
	std::array<ByteRange, net::kMotionTracks> tracks{};
	for (std::size_t i = 0; i < tracks.size(); ++i) {
		const auto at = static_cast<std::uint32_t>(net::MotionTrackOffset(i));
		tracks[i] = {at, at + static_cast<std::uint32_t>(sizeof(net::TrackWords))};
	}
	return tracks;
}();
// THE REFERENCE RUNS (EMBER_DETERMINISM.md; tools/refdiff.py on two processes of one lab battle, desktop and Proton,
// and the first two-copy netplay battles): words that differ between two healthy processes from the battle's first
// frame while every gameplay memento agrees. In the tail (offsets from kFighterTailBegin): three words the fighter's
// constructor (Steam 0x8DD8F0, which writes every other word from +0x1C2C to +0x3718) never writes: the allocator words
// of the std::vectors at +0x1C3C (vf3's list) and +0x3698 (the hit vector), a stateless std::allocator that nothing
// reads, and +0x371C, the padding after the memento ring that ends the 0x3720-byte object (malloc 0x3730, 16-aligned).
// Each holds what the heap held: "MN_M", 1.0f, 2 or 0 in one process, other bytes in another.
constexpr ByteRange kTailUnwritten[] = {{0x1C48 - net::kFighterTailBegin, 0x1C4C - net::kFighterTailBegin},
                                        {0x36A4 - net::kFighterTailBegin, 0x36A8 - net::kFighterTailBegin},
                                        {0x371C - net::kFighterTailBegin, 0x3720 - net::kFighterTailBegin}};
// In the motion block (offsets from kMotionBegin): the constructor (0x8E74D0) lays out {pointer, -1, -1, 0} records at
// +0x820, +0x830, +0x844, +0x854, +0x864 and a pointer pair at +0x874, which the intro fills with heap pointers; and it
// never writes +0x8D4..+0x8E0, which hold heap leftovers ("opFlags" in one copy) for the whole battle.
constexpr ByteRange kMotionPointers[] = {{0x820, 0x824}, {0x830, 0x834}, {0x844, 0x848}, {0x854, 0x858}, {0x864, 0x868},
                                         {0x874, 0x87C}};
constexpr ByteRange kMotionUnwritten[] = {{0x8D4, 0x8E0}};
constexpr MaskGroup kTailGroups[] = {
	{MaskScope::Both, MaskWhen::Always, kTailLive,
	 "the live words no restore writes (FighterTail.hxx: vf3's list, the state machine, the hit vector, the memento ring)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kTailUnwritten,
	 "words no code writes (two vectors' allocator words, the object's end padding): each process's heap leftovers"}};
constexpr MaskGroup kMotionGroups[] = {
	{MaskScope::Both, MaskWhen::Always, kMotionActionWords, "the current Action shared_ptr, which no restore writes"},
	{MaskScope::PeersOnly, MaskWhen::Always, kTrackWords,
	 "the 80 track shared_ptrs: heap pointers set once per battle (MotionTracks.hxx)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kMotionPointers, "the motion records' heap pointers (constructor 0x8E74D0)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kMotionUnwritten, "bytes the constructor never writes: heap leftovers"}};
constexpr RegionMask kRegions[] = {{RegionKind::FighterTail, kTailGroups}, {RegionKind::Motion, kMotionGroups},
                                   {RegionKind::CameraAim, kCameraAim}, {RegionKind::CameraLens, kCameraLens},
                                   {RegionKind::ShownLens, kShownLens}};

} // namespace

std::array<ClassMask, kMaskedClasses> ClassMasks(const BattleAddresses& a) {
	const auto& o = a.objects;
	return {{
		{o.charaActor, "Chara::Detail::Actor", kFighter, kFighterVectors, "Chara::Detail::Actor vectors"},
		{o.projectileActor, "Projectile::Detail::Actor", kProjectile, kProjectileVectors, "Projectile::Detail::Actor vectors"},
		{o.teamActor, "Team::Detail::Actor", kTeam, kTeamVectors, "Team::Detail::Actor vectors"},
		{o.postEffectActor, "Vfx::PostEffectActor", kPostEffect},
		{o.viewDirector, "View::Director", kCamera},
		{o.aiActor, "AI::Detail::Actor", kAi},
		{o.trainingDirector, "Training::Director", kTraining},
		{o.projectileManager, "Projectile::Detail::Manager", kProjectileManager},
		{o.vfxContainer, "Vfx::Impl::Container", kVfxContainer},
		{a.input.detailDirector, "Input::Detail::Director", kInputRings},
		{o.charaCoordinator, "Chara::Detail::Coordinator", kCharaCoordinator, kCharaCoordinatorVectors,
		 "Chara::Detail::Coordinator vectors"},
		{o.projectileCoordinator, "Projectile::Detail::Coordinator", kProjectileCoordinator, kProjectileCoordinatorVectors,
		 "Projectile::Detail::Coordinator vectors"},
		{o.blackOutDirector, "BlackOut::Director", kBlackOut},
		// Hashed whole in both scopes, as FRaccie's sum hashed them (X6 found no word of theirs that differs per entry).
		{o.vfxActor, "Vfx::Impl::Actor", {}},
		{o.itemActor, "ItemActor", {}},
		{o.itemBlrMask, "ItemActor_BLR_Mask", {}},
		{o.itemBlrClaw, "ItemActor_BLR_Claw", {}},
		{o.itemCdyKnife, "ItemActor_CDY_Knife", {}},
		{o.timeDirector, "Time::Director", {}},
		{o.matchDirector, "Match::Director", {}},
		{o.rankDirector, "Rank::Director", {}},
		{o.replayDirector, "Replay::Director", {}},
	}};
}

std::span<const RegionMask> RegionMasks() {
	return kRegions;
}

std::size_t HashedParts(std::span<const MaskGroup> groups, HashScope scope, bool facesCamera, ByteRange entry,
                        std::span<ByteRange, kMaxHashedParts> parts) {
	// At most one part more than there are masked ranges.
	std::array<ByteRange, kMaxHashedParts - 1> masked;
	std::size_t count = 0;
	for (const MaskGroup& group : groups) {
		if (group.scope == MaskScope::PeersOnly && scope != HashScope::Peers) continue;
		if (group.when == MaskWhen::FacesCamera && !facesCamera) continue;
		for (const ByteRange& r : group.ranges) {
			const ByteRange clipped{std::max(r.begin, entry.begin), std::min(r.end, entry.end)};
			if (clipped.begin >= clipped.end) continue;
			assert(count < masked.size() && "a mask row with more ranges than kMaxHashedParts - 1");
			if (count < masked.size()) masked[count++] = clipped;
		}
	}
	std::sort(masked.begin(), masked.begin() + count, [](ByteRange x, ByteRange y) { return x.begin < y.begin; });
	std::size_t written = 0;
	std::uint32_t at = entry.begin;
	for (std::size_t i = 0; i < count; ++i) {
		if (masked[i].begin > at) parts[written++] = {at, masked[i].begin};
		at = std::max(at, masked[i].end);
	}
	if (at < entry.end) parts[written++] = {at, entry.end};
	return written;
}

} // namespace sfxt::game
