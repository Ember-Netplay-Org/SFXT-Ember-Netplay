// The SFxT battle address table, one row per field, for both builds: read twice, by BattleAddresses.cxx (the typed table)
// and by tools/check_addresses.py (which checks every row against an exe). Nothing else lists these numbers.
//
//   CODE(group, field, steam VA, community VA, "signature")   a function: the first bytes, ?? for a byte that differs
//                                                             between the builds or is relocated
//   VTABLE(group, field, steam VA, community VA, "RTTI name") a primary vftable, named by its RTTI type descriptor
//   DATA(group, field, steam VA, community VA)                a global in the image's data section
//   OFFSET(group, field, steam, community)                    a field offset inside an engine object, read in the
//                                                             disassembly; no exe can check it (0: not verified there)
//   RING(group, field, key offset)                            the memento ring of VTABLE row group.field's class (one
//                                                             offset for both builds; see the RING rows)
//   SEED(group, field, steam ctor, community ctor, offset)    VTABLE row group.field's class embeds an EmRandom at that
//                                                             offset, written by the constructor at the VAs (see the
//                                                             SEED rows)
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
VTABLE(objects, charaVisual, 0xE37530, 0xE32500, ".?AVVisualComponent@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(objects, projectileActor, 0xE3915C, 0xE3412C, ".?AVActor@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, soundActor, 0xE39DCC, 0xE34D9C, ".?AVActor@Detail@Sound@Battle@SFTK@XG@@")
VTABLE(objects, decorActor, 0xE38C64, 0xE33C34, ".?AVActor@Detail@Decor@Battle@SFTK@XG@@")
VTABLE(objects, decorFxActor, 0xE3BCBC, 0xE36C8C, ".?AVActor@Detail@DecorFx@Battle@SFTK@XG@@")
VTABLE(objects, fieldActor, 0xE377C4, 0xE32794, ".?AVActor@Detail@Field@Battle@SFTK@XG@@")
// The battle camera (no memento; its state is the gap list's E12, BattleExtras.hxx). Its update (S 0x8A2D70 / C 0x89DB90,
// slot 1) overrides the shared XG::SFTK::Actor::vf1.
VTABLE(objects, cameraActor, 0xE3755C, 0xE3252C, ".?AVActor@Detail@Camera@Battle@SFTK@XG@@")
// The two components that own an Eva effect (the orphan audit, EvaOwners.hxx): a Vfx object's particle visual (+0x108)
// and a stage effect actor's particle component (+0x14).
VTABLE(objects, vfxParticleVisual, 0xE3A8DC, 0xE358AC, ".?AVParticleVisualComponent@Impl@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, decorFxParticle, 0xE3BD44, 0xE36D14, ".?AVParticleComponent@DecorFx@Battle@SFTK@XG@@")
// A Vfx object's other visual: a sword trail (XG::Eva::EmTraceEngine's trace, the same link words as the particle visual's:
// +0x104 resource, +0x108 the trace's control block, +0x10C a shared_ptr with a no-op deleter; kill vf17 S 0x86E740).
VTABLE(objects, vfxTraceVisual, 0xE3A9BC, 0xE3598C, ".?AVTraceVisualComponent@Impl@Vfx@Battle@SFTK@XG@@")

// The recording classes the RING rows below need (package B3): the memento tables' vftables of every class whose slot 6
// records into a ring of its own, named here so a RING row can name its class.
VTABLE(objects, charaCoordinator, 0xE3401C, 0xE2EFEC, ".?AVCoordinator@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(objects, projectileCoordinator, 0xE38E98, 0xE33E68, ".?AVCoordinator@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, projectileManager, 0xE3944C, 0xE3441C, ".?AVManager@Detail@Projectile@Battle@SFTK@XG@@")
VTABLE(objects, vfxActor, 0xE39F34, 0xE34F04, ".?AVActor@Impl@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, vfxContainer, 0xE3A3EC, 0xE353BC, ".?AVContainer@Impl@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, postEffectActor, 0xE3A948, 0xE35918, ".?AVPostEffectActor@Vfx@Battle@SFTK@XG@@")
VTABLE(objects, teamActor, 0xE3BA6C, 0xE36A3C, ".?AVActor@Detail@Team@Battle@SFTK@XG@@")
VTABLE(objects, teamStatus, 0xE3BBAC, 0xE36B7C, ".?AVStatusComponent@Detail@Team@Battle@SFTK@XG@@")
VTABLE(objects, aiActor, 0xE3C2E0, 0xE372B0, ".?AVActor@Detail@AI@Battle@SFTK@XG@@")
VTABLE(objects, itemActor, 0xE3C0A4, 0xE37074, ".?AVItemActor@Battle@SFTK@XG@@")
VTABLE(objects, itemBlrMask, 0xE3BDB4, 0xE36D84, ".?AVItemActor_BLR_Mask@Battle@SFTK@XG@@")
VTABLE(objects, itemBlrClaw, 0xE3BE74, 0xE36E44, ".?AVItemActor_BLR_Claw@Battle@SFTK@XG@@")
VTABLE(objects, itemCdyKnife, 0xE3BFCC, 0xE36F9C, ".?AVItemActor_CDY_Knife@Battle@SFTK@XG@@")
// The HUD cockpit, found by the lab's tag reader (lab/TeamWatch.cxx, which holds its offsets; both exes).
VTABLE(objects, hudCockpit, 0xE3C744, 0xE37714, ".?AVActor@Detail@Cockpit@HUD@Battle@SFTK@XG@@")
// The battle System's message (XG::SFTK::Battle::SystemMessage, RTTI-verified in both exes by tools/check_addresses.py):
// {vftable, the name's 16-byte inline buffer, size, capacity}, 0x1C bytes. The game's own Rematch posts a "Restart" one
// through the System's vf10 (vtable slot 10), whose listeners (Match::Director::vf0_o72, S 0x81CAF0 / C 0x8178F0) turn it
// into a "MatchRestart" Request: the next game starts in the same battle. game/VersusRematch builds and posts it.
VTABLE(objects, systemMessage, 0xE120E0, 0xE0D0B0, ".?AVSystemMessage@Battle@SFTK@XG@@")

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
// The intro demo's "is the skip button pressed" check (game/battle/DemoSkips): thiscall on the demo step, the match
// director through the step's own getter (Steam 0xB973B0, Community 0xB92790; the corpus, both builds' bodies the same
// but for addresses). It runs only while the time state's +0x1F4 holds bit 0x10, returns 1 when the time state's +0x20
// is set, else asks the game's skip query (S 0xB96B60 / C 0xB91F40) with Start (0x4000). A clear menu pad is not a
// negative answer: both C 0xB91B20 and C 0xB91B90 can still ask the local device list (C 0x7C81A0).
CODE(flow, introSkip, 0xB973B0, 0xB92790, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
// FloorChangeDemo's Start check, with the same step interface but bit 0x100 at time state +0x1F4. Skip only
// the cutscene through its own check: the next round still starts on the floor the stage chose.
CODE(flow, floorSkip, 0xB96FA0, 0xB92380, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
// Result and outro Start checks use the same query. A local fast-forward here would let one copy reset its round
// before the others. The game still decides when each animation finishes naturally.
CODE(flow, roundResultSkip, 0xB970B0, 0xB92490, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
CODE(flow, matchResultSkip, 0xB96E90, 0xB92270, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
CODE(flow, outroStart, 0xB972A0, 0xB92680, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
// The outro demo's skip check (game/battle/DemoSkips), the win quote's confirm: the same shape as the intro's, called by
// OutroDemo's states (S 0xB6D340, 0xB6D610), gated on the time state's +0x1F4 bit 0x80, asking the skip query with LK
// (0x40, `mov edi, 40h` before the call at S 0xB9722A / C 0xB9260A) where every other demo asks Start. LK stays on the
// pads in an Ember battle, so a press on one machine ended its outro alone (EMBER-196, 2026-12-07). Both exes' bytes
// read 2026-12-07 (Steam 0xB971C0, Community 0xB925A0).
CODE(flow, outroSkip, 0xB971C0, 0xB925A0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")

// Components: the fighter ActionComponent getter is in kBuilds. Community 0x481290, not 0x47EE50 (which the decompile
// corpus's call-graph match pairs with S 0x47E910): the two getters differ only by their type key, and the fighter's
// memento save (S 0x8D3A40 / C 0x8CE850) calls C 0x481290 where Steam calls 0x47E910 (the first component, its
// IMementoable at +0x1C, memento +0x1C10) and C 0x47EE50 where Steam calls 0x47EA90 (the second, slot 140); C 0x481290's
// callers are S 0x47E910's (the projectile states S 0x886910.. = C 0x881740..). The voice component getter (a thunk) is OnlineBuild
// (Community only): its bytes match six places in the Steam file, so Steam stays absent (0).
CODE(components, actionComponent, 0x47E910, 0x481290, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 08 56 57 A1 ??")
CODE(components, voiceComponent, 0x0, 0x4FC680, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")

// RNG: the two seeds are kBuilds globalRngSeeds ([0] the EmRandom singleton's, [1] EmEffect's, not swapped); the EmRandom
// vftable is kBuilds.
DATA(rng, emRandomSingleton, 0x1331994, 0x132B76C)
DATA(rng, emEffectSeed, 0x11D01F8, 0x11C9FF8)
VTABLE(rng, emRandom, 0xE34F84, 0xE2FF54, ".?AVEmRandom@Eva@XG@@")

// E9's classes (BattleExtras, the embedded seeds): every memento class whose objects embed an XG::Eva::EmRandom (its
// vftable word, then the 32-bit seed), at the EmRandom's offset in the object. tools/check_addresses.py reads each row's
// constructor in each exe: up to its first `ret` before int3 padding it must write the class's vftable at [reg] and
// rng.emRandom's at [reg + offset]. The list is complete for the memento table: an exe-wide search of rng.emRandom's
// immediate (2026-12-03, both exes) finds it written at [reg + disp] by these two classes' constructors and destructors
// (S 0x8DD170, 0x8579E0) and otherwise only in classes no memento table lists (Decor::RemixComponent +0x28,
// Decor::ReactionComponent +0xC8, a Field::Detail::Resource part +0x100, Eva's effect objects +0x9C, +0x80, +0x130),
// in mementos themselves (S 0x47DD40: the fighter's memento +0x1B78, +0x1BD8) and in the global singletons. The lab's
// seed audit (lab/SeedAudit) scans live objects and reports any class or offset this table misses.
SEED(objects, charaActor, 0x8DD8F0, 0x8D8700, 0x1C28)
SEED(objects, aiActor, 0x857E90, 0x852CB0, 0x210)

// The job scheduler singleton (XG::SFTK::JobScheduler, made by S 0x7A53F0; [IDA] S, Community by the bytes of
// JobManager_RunList's call, `mov edi, offset scheduler; call JobList_RunWithWorkers`, one match). Its +0x40 says whether
// job lists go to the worker threads (SimFrame runs simulated updates with it cleared).
DATA(jobs, scheduler, 0x11D1060, 0x11CAE60)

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

// The stub callbacks and the voice chain: OnlineBuild's sound and voice columns (the former src/sfxt/OnlineBuild.cxx, BETA13, the
// Community Fix v1.1 database), moved here from the sound module's own table (package B4). Community only: Steam has
// none of them, which keeps its voices out of the simulation (BattleSound::Voices). The callbacks: the member binder's
// invoke (what a SetCallback functor carries), the voice chain callback and the voice's own Pan/PDR_EFX tail it is cut
// to, and the two effect Pans. The chain: the voice event (stdcall component, event, flag), a component's owner, the
// owner's partner, and the shared_ptr release the chain's parts end with.
CODE(soundCallbacks, binderInvoke, 0x0, 0x4987B0, "55 8B EC 8B 4D 10 8B 45 08 8B 10 51 8B 4D 0C 51 8B 48 04 03 48 08 FF D2")
CODE(soundCallbacks, voiceChain, 0x0, 0x8AB680, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 20 53")
CODE(soundCallbacks, voice, 0x0, 0x8AA010, "55 8B EC 83 E4 F0 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 38 53")
CODE(soundCallbacks, effect, 0x0, 0xBA6B30, "55 8B EC 8B 45 0C 8B 55 08 50 52 E8 ?? ?? ?? ?? B8 01 00 00 00 5D C2 08")
CODE(soundCallbacks, effectTracked, 0x0, 0xBA6B50, "55 8B EC 83 E4 F0 83 EC 1C 56 8D 44 24 10 50 8B F1 E8 ?? ?? ?? ?? 85 C0")
CODE(voiceChain, event, 0x0, 0x8AAFE0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 20 53 56 57 A1")
CODE(voiceChain, owner, 0x0, 0x8A9FF0, "55 8B EC 83 EC 08 56 C7 45 FC 00 00 00 00 E8 ?? ?? ?? ?? 8B C6 8B E5 5D")
CODE(voiceChain, partner, 0x0, 0x47CEB0, "55 8B EC 83 EC 08 8B 06 8B 50 68 8B CE C7 45 FC 00 00 00 00 FF D2 50 57")
CODE(voiceChain, sharedRelease, 0x0, 0x412D90, "56 8B 70 04 85 F6 74 2B 8D 4E 04 83 CA FF F0 0F C1 11 75 1F 8B 06 8B 50")
// Where the CRI player keeps its start time in ms (BattleSoundGame.cxx SetStartMs: Community by disassembly, run on the
// Complete PC Fix v1.2; Steam not ported, so a start time is never written there).
OFFSET(criPlayer, startMs, 0x0, 0x48)

// HUD cockpit (kBuilds): the undo of the newest n history entries, the cockpit's and the bars' (HudUndo.hxx).
CODE(hud, cancelSwaps, 0xBB9940, 0xBB4D20, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 84 00 00 00 A1")
CODE(hud, cancelEvents, 0xBB8110, 0xBB34F0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC E0 00")
// Announce's shared movie wrapper and the pending-update consumer used by the GFx manager.
DATA(hud, announceMovie, 0x13344C8, 0x132E298)
CODE(hud, advanceAnnounce, 0x5BF300, 0x5BF0D0, "55 8B EC 83 EC 3C 53 8B 1D ?? ?? ?? ?? 56 8B 35 ?? ?? ?? ?? 33 C0 89 75")

// Patches: itemActorCtor is kBuilds. saveRequest is ADDRESSES.md rank.save (SaveDataControllerImplWin32::vf6; the design
// names kBuilds, which has no such field). suspendStateUpdate is Projectile::Detail::SuspendState vf6 (ROLLBACK_STABILITY.md
// 4c, Steam 0x886F90; Community read from its vftable): the function the camera-clamp CodePatch is found inside.
CODE(patches, itemActorCtor, 0x85BD00, 0x856B20, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 53 56 57 A1 ?? ?? ??")
CODE(patches, saveRequest, 0x8029E0, 0x7FD7E0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 34 56")
CODE(patches, suspendStateUpdate, 0x886F90, 0x881DC0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 53")
// MatchStart's fighter seeding (stdcall director): kBuilds matchSeed (the 41st address column of src/sfxt/System.cxx).
CODE(patches, matchSeed, 0x8B8270, 0x8B3090, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 53 56 57 A1")
// Action::AttackHolder's constructor (stdcall holder, returns it; the fighters' and projectiles' ActionComponent +0x90):
// it zeroes +0x18..+0x98 and never writes +0x98, the attack flags word the holder's per-frame reset (vf3, S 0x88CC50 /
// C 0x887A70: `mov [ecx+98h], 0C000h`) and its full reset (vf1) set and vf8 ORs an attack's bits 14..17 into. The
// fighter's memento copies +0x18..+0x9C (EMBER_DETERMINISM.md cause C5). [IDA] S, Community by names-community.tsv
// (method hash); the signature runs to the holder's vftable store.
CODE(patches, attackHolderCtor, 0x478900, 0x478D00, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B 7D 08 8D 4F 04 33 F6 C7 07")

// Effects under rollback (EMBER_EFFECTS_ROLLBACK.md 6.2, 8.c, 8.d, 8.g, 9.4), moved here from the effects module's own
// EffectBuild table (package C5): the XG::Eva::EmEffect manager object and its vftable; the functions the Vfx container's
// slot 14 (reclaim, the "VfxDelete" task) and a Vfx object's slot 15 (alive getter) hold, which VfxReclaim hooks in the
// vftables objects.vfxContainer and objects.vfxActor; XG::SFTK::Actor::vf1, the update every actor shares (slot 1 of the
// container's and both decor vftables), which PresentationActors detours; Lua_Effect_Create and DecorFx_EcbDeleter, the
// only paths that make or free a stage effect, which the DecorFx guard watches.
DATA(effects, manager, 0x11D0158, 0x11C9F58)
VTABLE(effects, managerVtable, 0xE4CA24, 0xE47884, ".?AVEmEffect@Eva@XG@@")
// The sword trails' engine (EmTraceEngine_GlobalCtor S 0x77E8A0): four pools a battle's traces live in (TraceState.hxx).
DATA(effects, traceEngine, 0x11CFFA0, 0x11C9DA0)
VTABLE(effects, traceEngineVtable, 0xE4CAF4, 0xE47954, ".?AVEmTraceEngine@Eva@XG@@")
CODE(effects, containerReclaim, 0x87B720, 0x876550, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 20 53")
CODE(effects, actorAlive, 0x49BE40, 0x49C650, "8B 41 5C 8B 00 C3")
CODE(effects, actorUpdate, 0x4779C0, 0x478150, "55 8B EC 53 56 57 8B D9 8B 7B 3C 2B 7B 38 33 F6 C1 FF 03 85 FF 74 1D 8B")
CODE(effects, luaEffectCreate, 0xB562D0, 0xB51720, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 70 A1")
CODE(effects, decorFxDeleter, 0xB55C70, 0xB510C0, "55 8B EC B8 01 00 00 00 84 05 ?? ?? ?? ?? 75 18 09 05 ?? ?? ?? ?? E8 ??")
// The stage's own script (Field::Detail::Actor, presentation: PresentationActors.hxx): its update (time, the queued
// signals' "OnReceiveSignal", "OnUpdate"; S 0x89C2D0), its signal post (vf23: queued for the next update, and handed to
// the decor) and its message handler (vf24: "OnReceiveMessage" at once).
CODE(effects, fieldUpdate, 0x89C2D0, 0x8970F0, "55 8B EC 83 E4 F0 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 88 00 00 00 A1")
CODE(effects, fieldSignal, 0x899C30, 0x894A50, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 1C 53 56 A1")
CODE(effects, fieldMessage, 0x89C7A0, 0x8975C0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 30 A1")

// Battle::ReplayIO singleton global and its vftable: OnlineBuild (BATTLE_INPUT.md).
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
// The Versus pause menu's step while it is closed (PauseMenu::Menu vf3 calls it when Menu +0x4C is 0; Steam names it,
// the corpus matches the two bodies byte for byte but for addresses, 2026-12-18). It opens the menu and pauses the
// battle (DirectorMediator vf20 with 1 << player: System +0x54 [5], which stops System::Update's substeps) on Start from
// the menu pads, or for player 0 from any listed device (C 0x7C81A0, the keyboard's devices among them) or the system
// UI flag (C 0x11C161F). The menu pads' Start mask does not reach the device query.
CODE(menu, pauseOpen, 0x9A4A80, 0x9A01D0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 20 53 56 57 A1")

// The fighter's states (FighterReader, the frame meter: docs/design/EMBER_TRAINING.md). Chara::Detail::StateMachine (the
// fighter's +0x3690 shared_ptr) keeps its current state at +8, one singleton per class taken from the state table (S
// 0x11CC590, filled at run time) by the state change S 0x8AAFC0; each state's primary vftable, found by its RTTI name in
// both exes (2026-12-04).
VTABLE(fighterStates, stand, 0xE36AF4, 0xE31AC4, ".?AVStandState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, crouch, 0xE36B44, 0xE31B14, ".?AVCrouchState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, standToCrouch, 0xE36E64, 0xE31E34, ".?AVStandToCrouchState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, crouchToStand, 0xE36EB4, 0xE31E84, ".?AVCrouchToStandState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, takeoff, 0xE36B94, 0xE31B64, ".?AVTakeoffState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, jump, 0xE36BE4, 0xE31BB4, ".?AVJumpState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, landing, 0xE36C34, 0xE31C04, ".?AVLandingState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, turnStand, 0xE36F04, 0xE31ED4, ".?AVTurnSState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, turnCrouch, 0xE36F54, 0xE31F24, ".?AVTurnCState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, turnWalk, 0xE36FA4, 0xE31F74, ".?AVTurnWState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, forward, 0xE36C84, 0xE31C54, ".?AVForwardState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, backward, 0xE36CD4, 0xE31CA4, ".?AVBackwardState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, dash, 0xE36D24, 0xE31CF4, ".?AVDashState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, backdash, 0xE36D74, 0xE31D44, ".?AVBackdashState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, guardStand, 0xE36DC4, 0xE31D94, ".?AVGuardSState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, guardCrouch, 0xE36E14, 0xE31DE4, ".?AVGuardCState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, guard, 0xE37134, 0xE32104, ".?AVGuardState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, skill, 0xE36FF4, 0xE31FC4, ".?AVSkillState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, hit, 0xE37184, 0xE32154, ".?AVHitState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, blow, 0xE371D4, 0xE321A4, ".?AVBlowState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, bound, 0xE37224, 0xE321F4, ".?AVBoundState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, down, 0xE37274, 0xE32244, ".?AVDownState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, riseNeutral, 0xE372C4, 0xE32294, ".?AVRiseNState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, riseForward, 0xE37314, 0xE322E4, ".?AVRiseFState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, riseBack, 0xE37364, 0xE32334, ".?AVRiseBState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, sequence, 0xE373B4, 0xE32384, ".?AVSequenceState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, assault, 0xE370E4, 0xE320B4, ".?AVAssaultState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, ringIn, 0xE37044, 0xE32014, ".?AVRingInState@Detail@Chara@Battle@SFTK@XG@@")
VTABLE(fighterStates, ringOut, 0xE37094, 0xE32064, ".?AVRingOutState@Detail@Chara@Battle@SFTK@XG@@")

// The game's Training mode without menus (TrainingMode, docs/design/EMBER_TRAINING.md), read in the decompile corpus on
// both exes (2026-12-04; Community by the handler list of TrainingMode::ModeEvent vf1, C 0x9B2D70 / S 0x9B7620, entry by
// entry). requestCreate: thiscall on the ModeEvent, called by the CharaSelect Created handler before its Transit Next:
// Request kind 8, rules +0x00 = 2, timer -2, side 1's players from device slots 0 and 1, the dummy side's two CPU
// records, the saved options over the Setting's +0x104 block. Its Transit Next shows the game's chara select, so Ember
// calls it itself and skips that state; any later is too late: the VS screen reads the mode's character list (+0xD8) as
// its state is entered, before VersusEvent::Created (the first runs, 2026-12-04: an access violation in the VS screen's
// character loader, C 0x9B5DA0). modeCtor: the ModeEvent's constructor (stdcall, the mode's memory, returns it; it
// stores the primary vftable modeEvent and empties the Request and the character list). pauseTask: the Training
// battle's task that reads the pause menu at BattleEvent +0xA0 through vf14 (= Menu +0x30) each frame: 0 Transit T2GC,
// 1 CharaSelect, 2 Terminal, else nothing.
CODE(training, requestCreate, 0x9B6680, 0x9B1DD0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC A4 06 00 00 A1")
CODE(training, modeCtor, 0x9B5D20, 0x9B1470, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 10 56 57 A1 ??")
VTABLE(training, modeEvent, 0xE24A74, 0xE1FA3C, ".?AVModeEvent@TrainingMode@SFTK@XG@@")
CODE(training, pauseTask, 0x9B8A60, 0x9B41B0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 60 A1")
VTABLE(training, pauseMenu, 0xE25014, 0xE1FFDC, ".?AVMenu@PauseMenu@TrainingMode@SFTK@XG@@")
// padsPlayback (PadIo, Watch and Training): thiscall on the input director's four pad words (+0x2C), one argument the
// replay director: an offline battle's last writer of the words before they are queued for the frame (Input::Director vf9
// S 0x82A7A0 -> S 0x82A290: `lea ecx,[esi+2Ch]; push replayDir; call`): a lock leaves Start alone in them, then each slot
// the game's own recorder plays is written from its track (ReplayIO vf9). Read in the corpus, 2026-12-04.
CODE(replay, padsPlayback, 0x822F00, 0x81DD00, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 18 53 56 57 A1")

// The Customize mode and the custom colours (docs/design/EMBER_COSTUMES.md "Addresses"; CustomizeData, CustomizeEditor).
// Read in Hex-Rays on Steam with names and the decompile corpus, ported to Community by masked signature (2026-12-03).
// commit: stdcall(editor context), the editor's nine working blocks of one fighter into CharaCustomizeData (Set's only
// caller), called as the player leaves the editor; editorFrame: the editor manager's per-frame state (thiscall), whose
// `this` is the manager; modeStart: CharaCustomize::ModeEvent slot 1 (thiscall, `this` the mode + 0x10, no arguments), which
// registers the mode's events and states and asks for its first step (Init), read 2026-12-04; paletteRgba: the Customize
// palette's float[64][4], built at boot.
CODE(costume, commit, 0xB5AF10, 0xB562F0, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 28 53 56 57 A1")
CODE(costume, editorFrame, 0xBC71E0, 0xBC25C0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 68 A1")
CODE(costume, modeStart, 0xB85C00, 0xB80FD0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC A0 00")
DATA(costume, paletteRgba, 0xFC6C20, 0xFC0A20)

// The player's gem units (docs/design/EMBER_GEMS.md "The save"; GemUnits). fighterPlace: cdecl(const std::string* code),
// a fighter's place in the game's own order, which indexes the gem customize data's per-fighter records; the Versus
// select's unit reader (S 0x94F050, C 0x94A790) calls it, then reads save manager +0x48 -> +0x34 -> [place * 8] (the same
// offsets in both builds). Read in Hex-Rays on Steam, ported to Community by that reader's bytes, 2026-12-05.
CODE(gems, fighterPlace, 0x94ABB0, 0x9462F0, "55 8B EC 83 E4 F8 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 60 A1")
