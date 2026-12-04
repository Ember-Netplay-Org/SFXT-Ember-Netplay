// Where the PS3/Vita guest characters' patches go (GuestSites.hxx): the Community build's sites, the only build they are
// ported to.
#include "GuestSites.hxx"

namespace sfxt::guests {
namespace {

// The guest columns (GUESTS, 2026-11-22), Community only: the sites the Complete PC Fix's XLiveLessNess module patches
// for the five PS3/Vita characters (research sfxt-ps3chars-2026-11-22.md, F1-F8), Hex-Rays and disassembly in a fix11.exe
// copy (F:\sfxt-re\tmp\ps3chars\ps3-fix11.i64, dumps in out\a1.txt-a3.txt), every original byte read from both
// 13d70093 and fc1d9604 (identical at each site, and what the module checks before it writes). The code table 0xF84CD0
// holds 0xE0BC08 ("UKN") at 19, 45 and 52-54, the exe's code strings sit at the VAs below (each read as the 3 letters
// and a 0). select: 0x9BE42C/474/4B8 are `jnb +5` of the `code == "WHC"|"BLC"|"CMG"` compares in the select roster
// builder 0x9BDA80 (`+0` makes "equal" impossible, so the slot keeps its code), 0x9BECDC/0x9BED01/0x9BED19 the jumps of
// "is selectable" 0x9BEBD0 that return 0 for them (`jnz` -> `jmp`; `jz -44h`/`jz -5Ch` -> `jz +0`). props: the
// factory 0x8C6560 (ActorFactory@Chara vf6) fills its code copy with 0x403DC0 (`lea ecx, [ebp-34h]`, size [ebp-24h],
// capacity [ebp-20h] = 15 before it) right before 0x8C7493, and calls 0x8C2FB0 at 0x8C7679 (`push eax; call`, its
// result in ecx after); 0x8C2FB0 (`__stdcall`) writes the vftable 0xE30B94 (RTTI CDY::UniqueControlComponent, COL at
// -4), the second one at +0x18 and 22 at +0x1C; that vftable's slots 18/30/37 hold 0x8C1F90 (`0x89F2B0(this, a2, 22,
// &E30690, &E30690)`, E30690 = 1,-1,-1,1), 0x89F5A0 and 0x4BF1F0 (read from both files). Mega Man and Pac-Man
// (MGM/PCM, each site's compare names its string, a1.txt): 0x7E0274/0x7E02B9 the `jnb +5` of the skip in const.lua's
// character table reader 0x7E0050; 0x9BE6AD/6F3 the roster builder's blanking; 0x9C06EC/731 the online select's
// random/lock check 0x9C02B0; 0xBAA162/1B8 (`jnz` -> `jmp`) the select info 0xBAA080 that shows them as RYU/KEN;
// 0xB088CA/ACF (`jnz rel32` -> `jmp rel32`, the same target) in 0xB08870; 0xA46BD8 the replay list's PCM. load: the
// factory 0x8C6010's blanking (0x8C6136 `jnz +16h` -> `+0`, 0x8C614B `jz` -> `jmp`), and 0x8BF940's "required" for
// each guest .bac/.bcm/.eff.bac (`jnz` -> `jmp`). menuGun: 0xB08E00 fills [ebp-2Ch] with 0x403DC0 right before
// 0xB091E7 (size [ebp-1Ch], capacity [ebp-18h]) and then compares it with BLR, IBK, PSN, RLN and YOS. Pac-Man's
// model (GUESTS step 4, re-g\g.i64 copy of the db, o1-o17.txt): ActionComponent@Chara vf68 0x8E74E0 calls 0x8E1BA0
// with this + 0x5C0 (ebx there), whose 0x8E1D7F calls 0x773680; Chara PostMain 0x8D6B70 -> 0x8D53D0 runs that vf68
// and then 0x787FF0 (`push edi; mov eax, esi; call 0x787F20`), so each fighter's blend comes right before its own
// bone copy; 0x787F20 pushes ebp, ecx, ebx, esi, edi (the pose: [ebp-10h]), keeps the model in edi and the matrix in
// ebx, and its `jns` at 0x787FA2 skips 0x787FA4..0x787FB2 for a bone the pose maps. The alias list's local array is
// built with 0x4DC140 26 times right before 0xB0AB0F, which pushes its end and begin for the call after 0xB0AB1F.
// cache: 0x78815C (0x7880F0's key match, `jz +37h`), 0xB8D925/9E9/A79 in TextureResource vf0 0xB8D8E0, 0x44DA94
// (0x44DA60's `mov al, 1`, the VS model preload list's "same entry"). Arcade: 0xBD9527/0xBD9571 the imm8 ids that
// 0xBD8C40 maps "MGM"/"PCM" to (`push 1`); 0x7D32E6 `call 0x4685D0` (ret 0Ch) in 0x7D2CD0 with the "JAC_BRY"/"CHR_LEI"
// ranges; 0xB98ADA/0xB98914 the imm32 of `mov edx, 0E0A6ACh` after `mov edx, 0E39100h|0E39110h` ("demo_JAC.emz|gfx")
// in 0xB98A00/0xB98860; the VS music table 0xF7E708 (read by 0xB48560) holds 0xE3E110 "/ui/sound/BGM_VS.acb" at 1 and 2.
constexpr guests::Site kCommunityGuestSelect[] = {
	{0x9BE42C, guests::kWHC, 1, {0x05}, {0x00}},
	{0x9BE474, guests::kBLC, 1, {0x05}, {0x00}},
	{0x9BE4B8, guests::kCMG, 1, {0x05}, {0x00}},
	{0x9BECDC, guests::kWHC, 1, {0x75}, {0xEB}},
	{0x9BED01, guests::kBLC, 1, {0xBC}, {0x00}},
	{0x9BED19, guests::kCMG, 1, {0xA4}, {0x00}},
	{0x7E0274, guests::kMGM, 1, {0x05}, {0x00}},
	{0x7E02B9, guests::kPCM, 1, {0x05}, {0x00}},
	{0x9BE6AD, guests::kMGM, 1, {0x05}, {0x00}},
	{0x9BE6F3, guests::kPCM, 1, {0x05}, {0x00}},
	{0x9C06EC, guests::kMGM, 1, {0x05}, {0x00}},
	{0x9C0731, guests::kPCM, 1, {0x05}, {0x00}},
	{0xBAA162, guests::kMGM, 1, {0x75}, {0xEB}},
	{0xBAA1B8, guests::kPCM, 1, {0x75}, {0xEB}},
	{0xB088CA, guests::kMGM, 6, {0x0F, 0x85, 0xEB, 0x01, 0x00, 0x00}, {0xE9, 0xEC, 0x01, 0x00, 0x00, 0x90}},
	{0xB08ACF, guests::kPCM, 6, {0x0F, 0x85, 0xFC, 0x01, 0x00, 0x00}, {0xE9, 0xFD, 0x01, 0x00, 0x00, 0x90}},
	{0xA46BD8, guests::kPCM, 1, {0x05}, {0x00}},
};
constexpr guests::Site kCommunityGuestLoad[] = {
	{0x8C6136, guests::kMGM, 1, {0x16}, {0x00}},
	{0x8C614B, guests::kPCM, 1, {0x74}, {0xEB}},
	{0x8C0913, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0945, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0977, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0AD8, guests::kPCM, 1, {0x75}, {0xEB}},
	{0x8C0B0A, guests::kPCM, 1, {0x75}, {0xEB}},
	{0x8C0B3C, guests::kPCM, 1, {0x75}, {0xEB}},
};
constexpr guests::Site kCommunityGuestCache[] = {
	{0x78815C, guests::kPCM, 2, {0x74, 0x37}, {0x74, 0x00}},
	{0xB8D925, guests::kPCM, 2, {0x3B, 0xC6}, {0x39, 0xC0}},
	{0xB8D9E9, guests::kPCM, 2, {0x74, 0x2B}, {0xEB, 0x2B}},
	{0xB8DA79, guests::kPCM, 2, {0x75, 0x35}, {0x75, 0x00}},
	{0x44DA94, guests::kPCM, 2, {0xB0, 0x01}, {0xB0, 0x00}},
};
constexpr guests::Site kCommunityGuestStory[] = {
	{0xBD9527, guests::kMGM, 1, {0x01}, {0x0B}},
	{0xBD9571, guests::kPCM, 1, {0x01}, {0x19}},
};
constexpr guests::Sites kCommunityGuests = {
	0xF84CD0, 0xE0BC08, {0xE1EBF0, 0xE1530C, 0xE0D2BC, 0xE0D2C0, 0xE0D2B8}, {19, 45, 52, 53, 54},
	kCommunityGuestSelect, sizeof kCommunityGuestSelect / sizeof *kCommunityGuestSelect,
	{0x8C7493, guests::kAnyGuest, 7, {0xC6, 0x45, 0xFC, 0x1F, 0x8B, 0x75, 0xDC}},
	{0x8C7679, guests::kAnyGuest, 5, {0xE8, 0x32, 0xB9, 0xFF, 0xFF}},
	0x8C2FB0, 0xE30B94, 0x8C1F90, 0x89F2B0, 0x89F5A0, 0x4BF1F0,
	kCommunityGuestLoad, sizeof kCommunityGuestLoad / sizeof *kCommunityGuestLoad,
	{0xB091E7, guests::kMGM, 9, {0x6A, 0x03, 0xC6, 0x45, 0xFC, 0x0D, 0x8B, 0x45, 0xE4}},
	{0x8E1D7F, guests::kPCM, 5, {0xE8, 0xFC, 0x18, 0xE9, 0xFF}},
	{0x787FA4, guests::kPCM, 15, {0xC7, 0x03, 0, 0, 0, 0, 0xC7, 0x43, 0x04, 0, 0, 0, 0, 0xEB, 0x12}},
	{0xB0AB0F, guests::kPCM, 16, {0x8D, 0x94, 0x24, 0x84, 0x06, 0x00, 0x00, 0x52, 0x8D, 0x84, 0x24, 0xD8, 0x00, 0x00, 0x00, 0x50}},
	0x773680, 0x787FC5,
	kCommunityGuestCache, sizeof kCommunityGuestCache / sizeof *kCommunityGuestCache,
	kCommunityGuestStory, sizeof kCommunityGuestStory / sizeof *kCommunityGuestStory,
	{0x7D32E6, guests::kAnyGuest, 5, {0xE8, 0xE5, 0x52, 0xC9, 0xFF}},
	0x4685D0,
	{0xB98ADA, 0xB98914}, 0xE0A6AC,
	{0xF7E70C, 0xF7E710}, 0xE3E110,
};

} // namespace

const Sites* SitesFor(game::ExeBuild build) {
	return build == game::ExeBuild::Community ? &kCommunityGuests : nullptr;
}

} // namespace sfxt::guests
