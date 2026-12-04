// The PS3/Vita guest characters' sites (GUESTS, Guests.hxx), Community only (the Steam column 0: not ported), in
// BattleAddresses.inc's row form: read by GuestSites.cxx (the typed guests::Sites) and by tools/check_addresses.py, which
// checks every row against an exe. Two row kinds beside CODE, VTABLE and DATA:
//
//   SITE(list, name, steam VA, community VA, "guest", "original", "patched")   a run of game bytes a guest feature changes:
//                     what the build holds there (checked) and what the patch makes of it (empty for a hook site, whose
//                     jump the sidecar writes to its own code); "guest" is the code it is for (MGM, PCM, WHC, BLC, CMG) or
//                     ANY. `list` is the feature's list (select, load, cache, story) or `one` for a site Sites names
//                     alone (its field).
//   TEXT(group, field, steam VA, community VA, "text")   a NUL-terminated string the code reads (checked byte for byte)
//
// A row's group is `guests` for a field of Sites, else the array it fills: codeStrings (by guest), demoOverlay (emz, gfx),
// vsMusic (by guest). Nothing else lists these numbers.
//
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

// F1: the online index's fighter code table, its "UKN" entries, and the exe's own code strings.
DATA(guests, codeTable, 0, 0xF84CD0)
TEXT(guests, unknownCode, 0, 0xE0BC08, "UKN")
TEXT(codeStrings, MGM, 0, 0xE1EBF0, "MGM")
TEXT(codeStrings, PCM, 0, 0xE1530C, "PCM")
TEXT(codeStrings, WHC, 0, 0xE0D2BC, "WHC")
TEXT(codeStrings, BLC, 0, 0xE0D2C0, "BLC")
TEXT(codeStrings, CMG, 0, 0xE0D2B8, "CMG")

// F1/F2: the character list and the select screens.
SITE(select, whc1, 0, 0x9BE42C, "WHC", "05", "00")
SITE(select, blc1, 0, 0x9BE474, "BLC", "05", "00")
SITE(select, cmg1, 0, 0x9BE4B8, "CMG", "05", "00")
SITE(select, whc2, 0, 0x9BECDC, "WHC", "75", "EB")
SITE(select, blc2, 0, 0x9BED01, "BLC", "BC", "00")
SITE(select, cmg2, 0, 0x9BED19, "CMG", "A4", "00")
SITE(select, mgm1, 0, 0x7E0274, "MGM", "05", "00")
SITE(select, pcm1, 0, 0x7E02B9, "PCM", "05", "00")
SITE(select, mgm2, 0, 0x9BE6AD, "MGM", "05", "00")
SITE(select, pcm2, 0, 0x9BE6F3, "PCM", "05", "00")
SITE(select, mgm3, 0, 0x9C06EC, "MGM", "05", "00")
SITE(select, pcm3, 0, 0x9C0731, "PCM", "05", "00")
SITE(select, mgm4, 0, 0xBAA162, "MGM", "75", "EB")
SITE(select, pcm4, 0, 0xBAA1B8, "PCM", "75", "EB")
SITE(select, mgm5, 0, 0xB088CA, "MGM", "0F 85 EB 01 00 00", "E9 EC 01 00 00 90")
SITE(select, pcm5, 0, 0xB08ACF, "PCM", "0F 85 FC 01 00 00", "E9 FD 01 00 00 90")
SITE(select, pcm6, 0, 0xA46BD8, "PCM", "05", "00")

// F5: the props (battle load): the fighter factory's two sites, CDY's component constructor, its vftable and the slots
// whose functions the copies call.
SITE(one, propRemap, 0, 0x8C7493, "ANY", "C6 45 FC 1F 8B 75 DC", "")
SITE(one, propCtorCall, 0, 0x8C7679, "ANY", "E8 32 B9 FF FF", "")
CODE(guests, cdyCtor, 0, 0x8C2FB0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00")
VTABLE(guests, cdyVftable, 0, 0xE30B94, ".?AVUniqueControlComponent@CDY@Detail@Chara@Battle@SFTK@XG@@")
CODE(guests, cdyVf18, 0, 0x8C1F90, "55 8B EC 83 E4 F8 8B 45 08 68 ?? ?? ?? ?? 68")
CODE(guests, optionPlace, 0, 0x89F2B0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00")
CODE(guests, glowVf30, 0, 0x89F5A0, "55 8B EC 83 E4 F0 6A FF 68")
CODE(guests, glowVf37, 0, 0x4BF1F0, "33 C0 C3")

// F3: the battle load's blanking and the regulation check's "required".
SITE(load, mgm1, 0, 0x8C6136, "MGM", "16", "00")
SITE(load, pcm1, 0, 0x8C614B, "PCM", "74", "EB")
SITE(load, mgm2, 0, 0x8C0913, "MGM", "75", "EB")
SITE(load, mgm3, 0, 0x8C0945, "MGM", "75", "EB")
SITE(load, mgm4, 0, 0x8C0977, "MGM", "75", "EB")
SITE(load, pcm2, 0, 0x8C0AD8, "PCM", "75", "EB")
SITE(load, pcm3, 0, 0x8C0B0A, "PCM", "75", "EB")
SITE(load, pcm4, 0, 0x8C0B3C, "PCM", "75", "EB")

// F6: Mega Man's gun in the menus.
SITE(one, menuGun, 0, 0xB091E7, "MGM", "6A 03 C6 45 FC 0D 8B 45 E4", "")

// F7: Pac-Man's model: the pose blend's call, the bone copy's "not found" branch and where it goes, the texture aliases.
SITE(one, bonesBlendCall, 0, 0x8E1D7F, "PCM", "E8 FC 18 E9 FF", "")
SITE(one, bonesMissing, 0, 0x787FA4, "PCM", "C7 03 00 00 00 00 C7 43 04 00 00 00 00 EB 12", "")
SITE(one, textureAliases, 0, 0xB0AB0F, "PCM", "8D 94 24 84 06 00 00 52 8D 84 24 D8 00 00 00 50", "")
CODE(guests, poseBlend, 0, 0x773680, "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04")
CODE(guests, bonesMissingDone, 0, 0x787FC5, "46 83 C3 40 3B 77 44 7C")
SITE(cache, pcm1, 0, 0x78815C, "PCM", "74 37", "74 00")
SITE(cache, pcm2, 0, 0xB8D925, "PCM", "3B C6", "39 C0")
SITE(cache, pcm3, 0, 0xB8D9E9, "PCM", "74 2B", "EB 2B")
SITE(cache, pcm4, 0, 0xB8DA79, "PCM", "75 35", "75 00")
SITE(cache, pcm5, 0, 0x44DA94, "PCM", "B0 01", "B0 00")

// F8: arcade and presentation: the story team ids, the story teams' build and its call, the demo overlay's file-name
// imm32s (vf1 the .emz, vf5 the .gfx) and the empty string they get, the VS music table's entries and their default.
SITE(story, mgm1, 0, 0xBD9527, "MGM", "01", "0B")
SITE(story, pcm1, 0, 0xBD9571, "PCM", "01", "19")
SITE(one, storyTeamsCall, 0, 0x7D32E6, "ANY", "E8 E5 52 C9 FF", "")
CODE(guests, storyTeamsBuild, 0, 0x4685D0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00")
CODE(demoOverlay, emz, 0, 0xB98ADA, "?? ?? ?? ??")
CODE(demoOverlay, gfx, 0, 0xB98914, "?? ?? ?? ??")
TEXT(guests, emptyString, 0, 0xE0A6AC, "")
DATA(vsMusic, MGM, 0, 0xF7E70C)
DATA(vsMusic, PCM, 0, 0xF7E710)
TEXT(guests, vsMusicDefault, 0, 0xE3E110, "/ui/sound/BGM_VS.acb")
