// The port base's address table, one row per field, for both builds, in BattleAddresses.inc's row form (its header has the
// grammar): read by PortAddresses.cxx (the typed table) and by tools/check_addresses.py, which checks every row against an
// exe. The sidecar's boot hooks and patches, fast boot, the console colours and the main menu's LIVE Battle item;
// the guests' sites are GuestSites.cxx's. Nothing else lists these numbers. VAs are at the preferred base 0x400000;
// 0 = absent in that build. A CODE row is code at the VA: a function's start, or a patch site inside one, whose bytes the
// signature names (?? for a byte that differs between the builds, is relocated, or is the byte Ember's own patch writes).
//
// Sources: FRaccie's build table (src/sfxt/Build.cxx before the re-base), docs/design/online/ADDRESSES.md, and the
// verification notes below (moved with the rows from OnlineBuild.cxx); the signatures were read from both exes.
//
// Community Fix v1.1 (fc1d9604, same code as retail 1.4 13d70093): every value checked OK by RX2 in fix11.i64
// (docs/design/online/ADDRESSES.md, verify_online_addresses.py, 2026-11-08), by Hex-Rays and masked byte windows
// against Steam. Steam unpacked (662b50cd): the sources the Community column was ported from (BATTLE_INPUT, RTTI
// names in steam.i64); RX2 also checked the Steam patch-site bytes (75 at the jump, 6A 01 at the push) and the
// vftable's class by RTTI. The single-instance rows sit at the same function offsets in both (+0x1D4/+0x1D9 into
// C sub_56C480 / S sub_56C930).
// The fast boot columns (FAST_BOOT.md §3, §5): Community by RTTI (vf38), masked byte windows and capstone in
// fix11.exe (the countdown window `8B 08 85 C9 7E 08 49 89 08`, DialogOpen's `mov ecx,[ebp+0Ch]` id and `ret 30h`;
// re-read for FB on 2026-11-08); Steam by Hex-Rays in fb-steam.i64 (the same bytes at 0x9FC83B). FB also ported every
// fast boot row Community -> Steam with port_addresses.py's masked windows (one match each in the unpacked Steam
// .text, 32-48 bytes): titlePressWait, dialogOpen, the countdown window, and padDevices (C 0x7C9A40, the getter whose
// `mov eax, 11CB7FCh` returns the list; S 0x7CE650, `mov eax, 11D1A24h`) and padAssign (C 0x7A5420 / S 0x7A5C90,
// called by PadPressed C 0x7A5B10 / S 0x7A6380 at C 0x7A5C1A).
// The notice columns (UNLOCK, 2026-11-09, NOTICES.md): Steam by Hex-Rays in steam.i64 (RTTI names), Community in
// fix11.i64, the two compared byte for byte with relocations masked. mainMenuReady C 0x9F2A30 / S 0x9F7190
// (`mov ecx, 2; push esi; cmp [eax+48h], ecx`): the main menu's notice chain (C 0x9F2A80 / S 0x9F71E0, the GAM_0100,
// TU1_DLG and UNL dialogs) ends in it, and the main menu's enter (C 0x9F3380 / S 0x9F7AE0) calls it at once when there
// is no notice.
// The console colour columns (COLOURS, 2026-11-21), Community only: Hex-Rays and disassembly in a fix11.exe copy
// (F:\sfxt-re\tmp\colours\colours-fix11.i64, dumps in out\sftk\), every byte also read from both 13d70093 and fc1d9604
// (identical at each site). 0x620B0B (`push ebp; mov ebp, esp; mov eax, [ebp+8]`) stores its five arguments and adds
// 64 entries through 0x620A11 (rgba to arg2 +16*i; mode 1 kind 0 and extra4, mode 2 kind 1 and extra3), entries 10-13,
// 22-25, 34-37 and 54-57 all zero; its one caller 0x801281 (in 0x801240, called once from 0x40294F) passes
// 0xFC0310/0xFC0A20/0xFC0E20/0xFC0620/0xFC0318. The table 0xF3EA58 is read only by 0x622C00 (one reference to each
// field in the whole exe): `cmp [ebp-160h], 28h` (imm8 at 0x622D5F), then `mov ax, [eax+0F3EA5Ch]` (0x622D7B), `mov
// ecx, [eax+0F3EA60h]` (0x622DA8), `mov eax, [eax+0F3EA64h]` (0x622DB4), `mov eax, [eax+0F3EA58h]` (0x622DC9).
// Steam: 0 (its sites are matched by pattern only, docs/design/patch/EMBER_PATCH.md).

// Boot: the menu pads' update (stdcall manager: per frame, the 4 menu pad entries of 56 bytes, +0 device, +4 held, +8
// pressed this frame), the asset integrity check (usercall: eax path, edi extension, esi character; 0 = failed), the
// title's first waiting state (Advertise::Title, thiscall title, slot: it counts down to the attract demo) and the CRT's
// encoded _purecall handler (R6025), set to log the caller before the game quits.
CODE(boot, padUpdate, 0x7A67F0, 0x7A5F80, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 53")
CODE(boot, integrityCheck, 0x8C2D90, 0x8BDBA0, "55 8B EC 83 EC 14 53 68 00 40 00 00 50 33 C9 33 D2 E8 ?? ?? ?? FF 8B D8")
CODE(boot, titleWait, 0x9FC6A0, 0x9F7F40, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 A1")
DATA(boot, purecallHandler, 0xFC5810, 0xFBF610)

// Instance: the single-instance boot check (`cmp eax, ERROR_ALREADY_EXISTS` after CreateMutexW, then the short jump that
// skips the "already running" exit: 75 stock, EB built in), the `push 1` that picks the save's user (6A 01: 1 the
// signed-in XUID, 2 the offline one), and the spectator round-2 fix (TEST_PLAN 1.1, ADDRESSES.md spect.fix: in
// Input::Director's round reset, the `jz short +5` that XLLN's quick patch makes `jmp short +5`; Steam: left as it is).
// The single-instance rows sit at the same function offsets in both (+0x1D4 into C sub_56C480 / S sub_56C930).
CODE(instance, multiInstanceCmp, 0x56CB04, 0x56C654, "3D B7 00 00 00 ?? 46")
CODE(instance, saveXuidPush, 0x7FE4F8, 0x7F92F8, "6A ??")
CODE(instance, spectatorRoundJump, 0, 0x82309D, "?? 05")

// Fast boot (FAST_BOOT.md section 6): Advertise::Title vf38, the wait for Start once a user is signed in (thiscall title,
// slot; ret 4); the jle of titleWait's attract countdown (EB 03 frozen); the dialog manager's open (thiscall, 12 stack
// args, ret 30h, the second a std::string* dialog id); the device list's getter (no arguments, the static
// std::vector<Device*>) and the pad manager's assign (usercall eax manager, ecx menu pad, stack device; ret 4).
CODE(fastBoot, titlePressWait, 0x9FBFD0, 0x9F7870, "55 8B EC 83 E4 F8 51 57 8B F9 E8 ?? ?? 19 00 85 C0 74 12 33 C9 51 B8")
CODE(fastBoot, countdown, 0x9FC83F, 0x9F80DF, "?? ?? 49 89 08")
CODE(fastBoot, dialogOpen, 0x9E4C60, 0x9E03A0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 56 57 A1")
CODE(fastBoot, padDevices, 0x7CE650, 0x7C9A40, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00")
CODE(fastBoot, padAssign, 0x7A5C90, 0x7A5420, "55 8B EC 8B 90 E4 00 00 00 83 EC 0C 53 8B 5D 08 56 3B D1 74 35 83 FA FF")

// The console colour customs (Colours.hxx, ADDRESSES.md "COLOURS"), Community only: the Customize palette's builder (cdecl
// count*, rgba float[64][4], kind int32[64], extra4 float[64][4], extra3 float[64][3]), the DLC colour table (40 rows
// {item, colour id, offer, title} of 16 bytes) and, in the DLC manager's table fill, the imm8 of that table's loop bound
// (40) and the four imm32s that address the rows' fields (+0 item, +4 colour id, +8 offer, +0xC title).
CODE(colours, palette, 0, 0x620B0B, "55 8B EC 8B 45 08 A3 ?? ?? ?? ?? 8B 45 0C A3")
DATA(colours, table, 0, 0xF3EA58)
CODE(colours, tableBound, 0, 0x622D5F, "28")
CODE(colours, itemRef, 0, 0x622DC9, "?? ?? ?? ??")
CODE(colours, idRef, 0, 0x622D7B, "?? ?? ?? ??")
CODE(colours, offerRef, 0, 0x622DA8, "?? ?? ?? ??")
CODE(colours, titleRef, 0, 0x622DB4, "?? ?? ?? ??")

// The main menu's LIVE Battle item (MainMenuItems.hxx; ADDRESSES.md top.jt2 and top.case2, ONLINE_FLOW.md): the top window's
// item jump table (in the code section, after its switch), the game's case for the item (the table's entry 2 holds it),
// the selection handler's exit (the builds' frames differ: only its first byte is shared) and the window's busy flag.
CODE(liveBattle, cases, 0xB38758, 0xB33C0C, "?? ?? ?? ??")
CODE(liveBattle, nativeCase, 0xB383F9, 0xB339AB, "8B 83 98 01 00 00 8B 48 0C 8B 50 10 6A FF 6A FF")
CODE(liveBattle, exit, 0xB38731, 0xB33BEC, "8B")
OFFSET(liveBattle, busyOffset, 0x1F0, 0x1DC)

// The costume flags' fill (CostumeLicences.hxx, EMBER_COSTUMES.md section 2): DLC::CharaCostumeAuthorizedFlags's words
// set anew from const.lua's charas (strings "code", "unlock", "default", "costume_num"; stdcall, the flags object, ret 4
// at C 0x7E004A). Community by the corpus (D:\sfxt-re\corpus, 2026-12-04: Hex-Rays of C sub_7DFAD0, callers C 0x7E0050,
// the flags' constructor, 0x7E0B40, 0xAEB380, 0xAEC5C0), Steam its callgraph match S sub_7E4710 (the same strings and
// writes: `[node+28h] = 1`, `|= 101h` for 'default', `|= 7` for costume_num 3); both read from the exes (13d70093, the
// unpacked Steam exe): the same 29 bytes but the SEH handler's and the cookie's addresses.
CODE(costumes, authorizedFill, 0x7E4710, 0x7DFAD0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 90 00 00 00 A1 ?? ?? ?? ?? 33 C5")

// The app's error box (GameErrorBox.hxx): the app object's vtable slot 63 method, MessageBoxW(game window, text,
// caption, 0x1010), the box shown when a non-recoverable display error ends the game. Read from both exes (13d70093 and
// the unpacked Steam exe, 2026-12-06): the bytes are the same but the MessageBoxW call through its import table
// (`FF 15`, an absolute address), hence the ??s. The object's fields the box's own code reads: the game window at
// +0x6EC (`8B 81 EC 06 00 00`), the text at +0x150 (a UTF-16 buffer, `8D 91 50 01 00 00`) and the caption at +0x350
// (`8D 81 50 03 00 00`); quit-with-code (C 0x57B870 / S 0x57BB40) stores the error code at +0x28 (`89 46 28`, both
// builds).
CODE(errors, errorBox, 0x56D2A0, 0x56CDF0, "68 10 10 00 00 8D 81 50 03 00 00 50 8B 81 EC 06 00 00 8D 91 50 01 00 00 52 50 FF 15 ?? ?? ?? ??")
OFFSET(errors, window, 0x6EC, 0x6EC)
OFFSET(errors, text, 0x150, 0x150)
OFFSET(errors, caption, 0x350, 0x350)
OFFSET(errors, code, 0x28, 0x28)

// The app's display mode (DisplayMode.hxx, DisplayPolicy.hxx): its display update (stdcall app, ret 4; once a frame from
// the game's loop C sub_56C870 / S sub_56CD20: it reads the requested mode, lays the window out for a change, applies
// the mode through C sub_57BF10 / S sub_57C1B0) and its config save (stdcall app, ret 4; DISPLAY/* and the pads into
// config.ini, from the exits C sub_56C770 and sub_56C7D0 / S sub_56CC20 and sub_56CC80, and when the player keeps
// changed Graphics Settings, seen in a game run). Community by the corpus (D:\sfxt-re\corpus, Hex-Rays, 2026-12-09);
// Steam by the corpus's name map (callgraph), confirmed by masked bytes (S -> C one match each with
// D:\sfxt-re\tools\port_by_signature.py, windows of 64 and 24 bytes; compare_at.py 1.00 over 64 bytes, 0.99 over 160)
// and the Steam corpus's Hex-Rays reads the same fields. The signatures differ only in the SEH handler, the stack frame
// (C0h / 2A8h) and the cookie. The fields: the requested mode's full-screen word at +0x110 (dword 68: the mode is 19
// dwords at +0xD4, full screen its 16th; the save reads `[a1+68]`, the start-up copy C sub_57C2C0 writes
// $GE/Display/Fullscreen there) and the flag that has the update apply it at +0x124 (dword 73, set by the mode setter
// C sub_57BD90 / S sub_57C030, cleared by C sub_57BF10).
CODE(display, update, 0x56D2D0, 0x56CE20, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC C0 00 00 00 A1 ?? ?? ?? ?? 33 C5")
CODE(display, saveConfig, 0x56EFE0, 0x56EB30, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC A8 02 00 00 A1 ?? ?? ?? ?? 33 C5")
OFFSET(display, fullScreen, 0x110, 0x110)
OFFSET(display, pending, 0x124, 0x124)

// Atom's final planar float conversion before XAudio2 submission. Voice update
// (C 79E160 / S 79E9D0) asks the application's virtual +16 if it is in the
// background and substitutes zero for the normal gain at this one return site.
CODE(audio, background, 0x56D100, 0x56CC50, "8B 81 48 09 00 00 C3")
CODE(audio, voiceReturn, 0x79EA3E, 0x79E1CE, "3B C7 74 05 0F 57 C0 EB 05 F3 0F 10 46 0C")
CODE(audio, interleave, 0x5F213E, 0x5F1C46, "55 8B EC 83 EC 28 8B 45 1C 53 56 8B 75 14 C1 E8 02 33 D2")
