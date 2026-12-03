// The SFxT battle address table, one row per field, for both builds: read twice, by BattleAddresses.cxx (the typed table)
// and by tools/check_addresses.py (which checks every row against an exe). Nothing else lists these numbers.
//
//   CODE(group, field, steam VA, community VA, "signature")   a function: the first bytes, ?? for a byte that differs
//                                                             between the builds or is relocated
//   VTABLE(group, field, steam VA, community VA, "RTTI name") a primary vftable, named by its RTTI type descriptor
//   DATA(group, field, steam VA, community VA)                a global in the image's data section
//
// VAs are at the preferred base 0x400000. 0 = absent in that build. Sources are cited per group; where the design
// document and the exe disagree the exe wins and the group says so.

// System: update and the vftable are in kBuilds (src/sfxt/System.cxx) and ADDRESSES.md (sys.update, bi.system.vft). The
// destructor is NOT slot 0 (slot 0 is a bool query, S 0x830850) and not the S 0x830950 the design guessed (the middle of a
// function). It is the deleting destructor in vtable slot 20 (S 0x4E6990, C 0x4E7210, ret 4, flags), which the System's
// shared_counter calls (S 0x4E7FE0: call [vtable + 0x50]) and which runs ~System (S 0x8309F0, called from nowhere else):
// IDA on the Steam database and the Community file's vftable, both read by tools/check_addresses.py.
CODE(system, update, 0x831140, 0x82BF50, "55 8B EC 83 E4 F8 83 EC 1C 53 56 57 8B F9 8B 47 54 33 DB 89 7C 24 0C 39")
CODE(system, destructor, 0x4E6990, 0x4E7210, "55 8B EC 56 8B F1 E8 ?? ?? 34 00 F6 45 08 01 74 09 56 E8 ?? ?? ?? FF 83")
VTABLE(system, vtable, 0xE3ED1C, 0xE39CEC, ".?AVSystem@Detail@Battle@SFTK@XG@@")

// Input: readPads is in kBuilds and ADDRESSES.md (readpads, thiscall on the Detail::Director). The two vftables are
// BATTLE_INPUT.md and ADDRESSES.md (bi.ddir.vft), confirmed by RTTI.
CODE(input, readPads, 0x828520, 0x823330, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 34 A1 ?? ?? ??")
VTABLE(input, director, 0xE3EFEC, 0xE39FBC, ".?AVDirector@Input@Battle@SFTK@XG@@")
VTABLE(input, detailDirector, 0xE3F034, 0xE3A004, ".?AVDirector@Detail@Input@Battle@SFTK@XG@@")

// Object vftables: time director, chara actor in kBuilds; match director, replay director, projectile actor in the memento
// tables and OnlineBuild (replayDirectorVftable); sound actor and decor actors from EMBER_EFFECTS_ROLLBACK.md 8.g and the
// RTTI walk (the sidecar found them by class name). All by RTTI name in tools/check_addresses.py.
VTABLE(objects, timeDirector, 0xE3F2C0, 0xE3A290, ".?AVDirector@Time@Battle@SFTK@XG@@")
VTABLE(objects, matchDirector, 0xE3F494, 0xE3A464, ".?AVDirector@Match@Battle@SFTK@XG@@")
VTABLE(objects, replayDirector, 0xE3F32C, 0xE3A2FC, ".?AVDirector@Replay@Battle@SFTK@XG@@")
VTABLE(objects, charaActor, 0xE3512C, 0xE300FC, ".?AVActor@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(objects, projectileActor, 0xE3915C, 0xE3412C, ".?AVActor@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, soundActor, 0xE39DCC, 0xE34D9C, ".?AVActor@Detail@Sound@Battle@SFTK@XG@@")
VTABLE(objects, decorActor, 0xE38C64, 0xE33C34, ".?AVActor@Detail@Decor@Battle@SFTK@XG@@")
VTABLE(objects, decorFxActor, 0xE3BCBC, 0xE36C8C, ".?AVActor@Detail@DecorFx@Battle@SFTK@XG@@")

// GameMementoKey: EMBER_ROLLBACK_CORE.md section 10 ([IDA], signatures of 24 and 16 bytes). Checks and audit only.
CODE(mementoKey, findById, 0x47E2E0, 0x47E900, "55 8B EC 51 53 57 8B 7E 08 B9 01 00 00 00 3B F9 72 3C 8B 45 08 8B 50 04")
CODE(mementoKey, initialize, 0x47E1E0, 0x47E800, "55 8B EC 83 E4 F8 83 EC 0C 53 8B 5D 08 56 57 8B F8 E8 ?? ?? FF FF 85 DB")

// Battle Flow scene machine: kBuilds.
CODE(flow, sceneExit, 0x832570, 0x82D380, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 14 53")
CODE(flow, sceneEnter, 0x832390, 0x82D1A0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 3C A1 ?? ?? ??")

// Components: the fighter ActionComponent getter is in kBuilds. The voice component getter (a thunk) is OnlineBuild
// (Community only): its bytes match six places in the Steam file, so Steam stays absent (0).
CODE(components, actionComponent, 0x47E910, 0x481290, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 08 56 57 A1 ??")
CODE(components, voiceComponent, 0x0, 0x4FC680, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")

// RNG: the two seeds are kBuilds globalRngSeeds ([0] the EmRandom singleton's, [1] EmEffect's, not swapped); the EmRandom
// vftable is kBuilds.
DATA(rng, emRandomSingleton, 0x1331994, 0x132B76C)
DATA(rng, emEffectSeed, 0x11D01F8, 0x11C9FF8)
VTABLE(rng, emRandom, 0xE34F84, 0xE2FF54, ".?AVEmRandom@Eva@XG@@")

// Frame end is kBuilds; the limiter it runs is EMBER_ROLLBACK_CORE.md section 10 ([IDA] S, sig 16 for C), re-ported in
// reverse with port_by_signature.py (C 0x56BEF0 -> S 0x56C380 at window 16).
CODE(limiter, frameEnd, 0x577510, 0x577000, "55 8B EC 57 8B F9 8B 87 10 01 00 00 50 E8 ?? ?? 00 00 F3 0F 10 47 28 0F")
CODE(limiter, wait, 0x56C380, 0x56BEF0, "55 8B EC 83 E4 F8 83 EC 30 53 57 8D 44 24 10 50 FF 15 ?? ?? ?? ?? 8B 4C")

// Sound Actor: play/stop/playing/cue/dtor are kBuilds; each is a slot of the Actor's vftable (play 11, playing 12, stop 13,
// cue 14, setCallback 17, setPosition 18). OnlineBuild has setCallback, setPosition, stopCategories, cueSheets for
// Community only; the Steam values are new here: setCallback/setPosition from the Steam vftable slots 17/18, stopCategories
// by signature (sfxt-re tools/port_by_signature.py, Community -> Steam, window 48), cueSheets as the same immediate in
// the Steam twin of the player start (C 0x79DD80 -> S 0x79E5F0: 0x11D1058, the +0x6200 every Eva-era global shifts by).
CODE(sound, play, 0x881870, 0x87C6A0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 53")
CODE(sound, stop, 0x881120, 0x87BF50, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 08 53 56 A1 ??")
CODE(sound, playing, 0x880410, 0x87B240, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 56")
CODE(sound, cue, 0x880320, 0x87B150, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 56")
CODE(sound, setCallback, 0x880220, 0x87B050, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 1C 53 56 57 A1")
CODE(sound, setPosition, 0x8801B0, 0x87AFE0, "55 8B EC 83 EC 08 8B 45 08 50 8D 55 F8 52 8B D1 E8 4B FF FF FF 8B 45 F8")
CODE(sound, stopCategories, 0x49B690, 0x49BE30, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 53 56 57 A1")
CODE(sound, actorDtor, 0x49B0C0, 0x49B7D0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 51 56 A1 ?? ?? ?? ??")
DATA(sound, cueSheets, 0x11D1058, 0x11CAE58)

// HUD cockpit: kBuilds.
CODE(hud, change, 0xBB9440, 0xBB4820, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 53 56 57 A1")
CODE(hud, refresh, 0xBB7230, 0xBB2610, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 53 56 57 A1")
CODE(hud, cancelSwaps, 0xBB9940, 0xBB4D20, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 84 00 00 00 A1")
CODE(hud, cancelEvents, 0xBB8110, 0xBB34F0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC E0 00")

// Patches: itemActorCtor is kBuilds. saveRequest is ADDRESSES.md rank.save (SaveDataControllerImplWin32::vf6; the design
// names kBuilds, which has no such field). suspendStateUpdate is Projectile::Detail::SuspendState vf6 (ROLLBACK_STABILITY.md
// 4c, Steam 0x886F90; Community read from its vftable): the function the camera-clamp CodePatch is found inside.
CODE(patches, itemActorCtor, 0x85BD00, 0x856B20, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 53 56 57 A1 ?? ?? ??")
CODE(patches, saveRequest, 0x8029E0, 0x7FD7E0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 34 56")
CODE(patches, suspendStateUpdate, 0x886F90, 0x881DC0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 53")

// Battle::ReplayIO singleton global and its vftable (idle assertion only): OnlineBuild (BATTLE_INPUT.md).
DATA(replay, io, 0x11CD638, 0x11C7430)
VTABLE(replay, ioVtable, 0xE4047C, 0xE3B44C, ".?AVReplayIO@Battle@SFTK@XG@@")

// Versus without menus (VersusLaunch, docs/design/EMBER_VERSUS_RE.md Q1; docs/design/EMBER_MATCH_FLOW.md). The Request
// builders, the VS screen's character list and the two VersusMode handlers are kBuilds (FRaccie's forced Versus, both
// exes). deviceSlots (the device-per-slot list getter, root vf41) and saveDataManager are EMBER_VERSUS_RE 0.1 (sig 384 /
// OnlineBuild), both read again in the Community IDA database (2026-12-03: create-request C 0x9A4A80 reads the list and
// the options at save manager +0x08). settingDefaults is the Setting's +0x104 block (EMBER_VERSUS_RE 0.1, data 128 B).
CODE(versus, requestCreate, 0x9A9330, 0x9A4A80, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 40 04 00 00 A1")
CODE(versus, charaInit, 0x4252F0, 0x424F30, "33 C0 56 8B F1 89 06 89 46 04 89 46 08 89 46 10 89 46 14 89 46 18 B9 01")
CODE(versus, charaCode, 0x425380, 0x424FD0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 4C A1 ?? ?? ??")
CODE(versus, setChara, 0x817A10, 0x812810, "55 8B EC 53 8B 5D 08 56 8B F0 8B 43 04 8B 88 98 00 00 00 2B 88 94 00 00")
CODE(versus, begin, 0x817440, 0x812240, "55 8B EC 51 53 56 8B F0 8B 45 08 6B F6 2C 8B 4C 06 34 2B 4C 06 30 8D 74")
CODE(versus, commit, 0x8174D0, 0x8122D0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 53 56 57 A1")
CODE(versus, stageLookup, 0x4258B0, 0x425540, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 50 A1 ?? ?? ??")
CODE(versus, stageBgm, 0x450320, 0x450710, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 4C A1 ?? ?? ??")
CODE(versus, created, 0x9A7EE0, 0x9A3630, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56")
CODE(versus, started, 0x9A9D00, 0x9A5450, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC A0 00")
CODE(versus, malloc, 0x624EFB, 0x6249FB, "8B FF 55 8B EC 53 8B 5D 08 83 FB E0 77 6F 56 57 83 3D ?? ?? ?? ?? 00 75")
CODE(versus, charaListInit, 0x425CA0, 0x425950, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 53 56 57 A1")
CODE(versus, sharedReset, 0x426BD0, 0x426BE0, "55 8B EC 83 EC 10 53 8B 5D 08 56 57 8B F0 8D 7D F4 E8 ?? ?? ?? ?? 8B 08")
CODE(versus, charaListAdd, 0x9B9C50, 0x9B5390, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC B0 00 00 00 A1")
CODE(versus, slotNode, 0x53D7A0, 0x456080, "55 8B EC 83 EC 10 6A 28 E8 ?? ?? ?? ?? 33 D2 83 C4 04 3B C2 74 3D 53 8A")
CODE(versus, slotInsert, 0x537730, 0x53D5E0, "55 8B EC 83 EC 08 8B 45 08 8B 55 0C 53 57 8B 78 04 8B 47 04 80 78 15 00")
CODE(versus, deviceSlots, 0x447890, 0x447770, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 56")
CODE(versus, saveDataManager, 0x408940, 0x4089B0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 56")
DATA(versus, settingDefaults, 0xF8A718, 0xF84718)

// The main menu and leaving a battle (MenuFlow, EMBER_VERSUS_RE Q3-Q6). flowRow and the SceneMgr's ctor and deleting
// dtor are kBuilds; mainMenuReady is OnlineBuild (NOTICES.md). sceneMgrOnMenu, battleUpdateTask and the pause menu's
// vftable are EMBER_VERSUS_RE 0.1, the Community side read again in IDA (2026-12-03: OnMenu C 0x9F3710 writes +8 and calls
// the listener at +0x4C; the UPDATE task C 0x9A76B0 reads the pause menu at +0xB0 through vf14 = +0x44 and the battle at
// +0x98, vf9 and vf19).
CODE(menu, flowRow, 0xBD7500, 0xBD2900, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 9C 00 00 00 A1")
CODE(menu, sceneMgrCtor, 0x9F6DC0, 0x9F2660, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 0C 53 56 57 A1")
CODE(menu, sceneMgrDtor, 0x446560, 0x4464B0, "55 8B EC 56 8B F1 E8 ?? ?? ?? ?? F6 45 08 01 74 09 56 E8 ?? ?? ?? ?? 83")
CODE(menu, sceneMgrOnMenu, 0x9F7E70, 0x9F3710, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 40 A1")
CODE(menu, mainMenuReady, 0x9F7190, 0x9F2A30, "B9 02 00 00 00 56 39 48 48 74 3A 89 48 48 8B 40 28 8D 51 FF E8 ?? ?? ?? ??")
CODE(menu, battleUpdateTask, 0x9ABF60, 0x9A76B0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 90 00")
VTABLE(menu, pauseMenu, 0xE25F14, 0xE20EDC, ".?AVMenu@PauseMenu@VersusMode@SFTK@XG@@")
