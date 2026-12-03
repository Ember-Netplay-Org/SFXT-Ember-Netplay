// The SFxT battle address table, one row per field, for both builds: read twice, by BattleAddresses.cxx (the typed table)
// and by tools/check_addresses.py (which checks every row against an exe). Nothing else lists these numbers.
//
//   CODE(group, field, steam VA, community VA, "signature")   a function: the first bytes, ?? for a byte that differs
//                                                             between the builds or is relocated
//   VTABLE(group, field, steam VA, community VA, "RTTI name") a primary vftable, named by its RTTI type descriptor
//   DATA(group, field, steam VA, community VA)                a global in the image's data section
//   RING(group, field, key offset)                            the memento ring of VTABLE row group.field's class (one
//                                                             offset for both builds; see the RING rows)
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

// Object vftables: time director, chara actor in kBuilds; match, replay, rank, training, view and black-out directors and
// the projectile actor in the memento tables (the four directors added by package B2 for the memento key checks) and
// OnlineBuild (replayDirectorVftable); sound actor and decor actors from EMBER_EFFECTS_ROLLBACK.md 8.g and the
// RTTI walk (the sidecar found them by class name). All by RTTI name in tools/check_addresses.py.
VTABLE(objects, timeDirector, 0xE3F2C0, 0xE3A290, ".?AVDirector@Time@Battle@SFTK@XG@@")
VTABLE(objects, matchDirector, 0xE3F494, 0xE3A464, ".?AVDirector@Match@Battle@SFTK@XG@@")
VTABLE(objects, replayDirector, 0xE3F32C, 0xE3A2FC, ".?AVDirector@Replay@Battle@SFTK@XG@@")
VTABLE(objects, rankDirector, 0xE3F398, 0xE3A368, ".?AVDirector@Rank@Battle@SFTK@XG@@")
VTABLE(objects, trainingDirector, 0xE3F254, 0xE3A224, ".?AVDirector@Training@Battle@SFTK@XG@@")
VTABLE(objects, viewDirector, 0xE3EF78, 0xE39F48, ".?AVDirector@View@Battle@SFTK@XG@@")
VTABLE(objects, blackOutDirector, 0xE3EF0C, 0xE39EDC, ".?AVDirector@BlackOut@Battle@SFTK@XG@@")
VTABLE(objects, charaActor, 0xE3512C, 0xE300FC, ".?AVActor@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(objects, projectileActor, 0xE3915C, 0xE3412C, ".?AVActor@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, soundActor, 0xE39DCC, 0xE34D9C, ".?AVActor@Detail@Sound@Battle@SFTK@XG@@")
VTABLE(objects, decorActor, 0xE38C64, 0xE33C34, ".?AVActor@Detail@Decor@Battle@SFTK@XG@@")
VTABLE(objects, decorFxActor, 0xE3BCBC, 0xE36C8C, ".?AVActor@Detail@DecorFx@Battle@SFTK@XG@@")

// The recording classes the RING rows below need (package B3): the memento tables' vftables of every class whose slot 6
// records into a ring of its own, named here so a RING row can name its class.
VTABLE(objects, charaCoordinator, 0xE3401C, 0xE2EFEC, ".?AVCoordinator@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(objects, projectileCoordinator, 0xE38E98, 0xE33E68, ".?AVCoordinator@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, projectileManager, 0xE3944C, 0xE3441C, ".?AVManager@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, vfxActor, 0xE39F34, 0xE34F04, ".?AVActor@Impl@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, vfxContainer, 0xE3A3EC, 0xE353BC, ".?AVContainer@Impl@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, postEffectActor, 0xE3A948, 0xE35918, ".?AVPostEffectActor@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, teamActor, 0xE3BA6C, 0xE36A3C, ".?AVActor@Detail@Team@Battle@SFTK@XG@@")
VTABLE(objects, aiActor, 0xE3C2E0, 0xE372B0, ".?AVActor@Detail@AI@Battle@SFTK@XG@@")
VTABLE(objects, itemActor, 0xE3C0A4, 0xE37074, ".?AVItemActor@Battle@SFTK@XG@@")
VTABLE(objects, itemBlrMask, 0xE3BDB4, 0xE36D84, ".?AVItemActor_BLR_Mask@Battle@SFTK@XG@@")
VTABLE(objects, itemBlrClaw, 0xE3BE74, 0xE36E44, ".?AVItemActor_BLR_Claw@Battle@SFTK@XG@@")
VTABLE(objects, itemCdyKnife, 0xE3BFCC, 0xE36F9C, ".?AVItemActor_CDY_Knife@Battle@SFTK@XG@@")

// GameMementoKey: EMBER_ROLLBACK_CORE.md section 10 ([IDA], signatures of 24 and 16 bytes). Checks and audit only.
CODE(mementoKey, findById, 0x47E2E0, 0x47E900, "55 8B EC 51 53 57 8B 7E 08 B9 01 00 00 00 3B F9 72 3C 8B 45 08 8B 50 04")
CODE(mementoKey, initialize, 0x47E1E0, 0x47E800, "55 8B EC 83 E4 F8 83 EC 0C 53 8B 5D 08 56 57 8B F8 E8 ?? ?? FF FF 85 DB")
// The input director's ring (package B3): Input::Director slot 6 hands the id to this record of its Detail::Director
// (the 19th caller of Initialize), which skips mode 2 (+0x88 == 2) and keeps the key at +0x2012C (the signature's
// 2C 01 02 00), always 50 deep. MementoStore reaches it through Input::Director +0x54.
CODE(mementoKey, inputRecord, 0x828D70, 0x823B80, "55 8B EC 53 8B 5D 08 83 BB 88 00 00 00 02 74 61 83 BB 2C 01 02 00 00 56")

// The memento rings (package B3; MementoStore.hxx, "THE RINGS, PER CLASS"):
//
//   RING(group, field, key offset)   the class whose vftable is row group.field records into the GameMementoKey at
//                                    object + key offset. tools/check_addresses.py reads the class's slot 6 (through a
//                                    one-jump thunk) in each exe: it must be the record template, `cmp dword ptr
//                                    [ebx+key], 0; lea edi, [ebx+key]` at +0x32 with a call of mementoKey.initialize;
//                                    and every call of Initialize in the exe must lie in one of these records or in
//                                    inputRecord, so no class records into a ring this table does not list.
//
// Read in the Steam database (each class's vf6) and confirmed in both exe files by the tool; the offsets are the same in
// both exes. The directors' are the ones package B2 read from their slot 4.
RING(objects, timeDirector, 0x58)
RING(objects, matchDirector, 0x1CC)
RING(objects, rankDirector, 0x118)
RING(objects, replayDirector, 0x68)
RING(objects, trainingDirector, 0x1DC)
RING(objects, viewDirector, 0x11C)
RING(objects, blackOutDirector, 0x80)
RING(objects, charaActor, 0x3704)
RING(objects, charaCoordinator, 0xC0)
RING(objects, projectileActor, 0x130)
RING(objects, projectileCoordinator, 0x78)
RING(objects, projectileManager, 0xB4)
RING(objects, vfxActor, 0x70)
RING(objects, vfxContainer, 0x8C0)
RING(objects, postEffectActor, 0x58)
RING(objects, teamActor, 0x64)
RING(objects, aiActor, 0x21C)
RING(objects, itemActor, 0x1A8)
RING(objects, itemBlrMask, 0x1A8)
RING(objects, itemBlrClaw, 0x1A8)
RING(objects, itemCdyKnife, 0x1A8)

// Battle Flow scene machine: exit and enter are kBuilds.
CODE(flow, sceneExit, 0x832570, 0x82D380, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 14 53")
CODE(flow, sceneEnter, 0x832390, 0x82D1A0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 3C A1 ?? ?? ??")
// The Fight scene's vftable (FlowState::InFight; the sidecar matched its RTTI name): IDA, the type descriptor's complete
// object locator in both databases (package B2).
VTABLE(flow, fightScene, 0xE3E4AC, 0xE3947C, ".?AVFight@Main@Flow@Battle@SFTK@XG@@")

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
