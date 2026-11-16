# SFxT native online: guest-side trace with XLLN (RX1)

Status: **blocked** (2026-11-08). The experiment ran on this PC with up to two XLLN instances. It
never got past the main menu, because under XLLN online sign-in the main menu took no input from
any source. None of U1, U2, U3, U7, U8 or U9 is answered yet. This document records:

- what was measured;
- the tooling built for the rerun;
- every run, with the lines that decide it;
- the deviations from BUILD_PLAN §3 RX1.

`tests/xlive/data/guest-sequence.txt` was **not** written. There is no guest sequence past the
menu, and a boot-only prefix would mislead `SfxtXliveTraceReplay` (M1).

Addresses are Community Fix v1.1 `SFTK.exe` (sha fc1d9604…), image base 0x400000.

## 1. Setup, and where it differs from the plan

| Plan (RX1) | What was done | Why |
|---|---|---|
| Put "the Community 1.2 XLLN" (`D:\sfxt-re\extract\community-patch-1.2\app\XLive.dll`) in the game folder | **Not used.** That file (51,200 B, sha dbbe1b…) is **XLiveEmu**, an offline emulator with no session or network code (PDB string `D:\Projects\XLiveEmu\Debug\XLiveEmu.pdb`, `XSessionSearchEx()` only as a log string). Used instead: the XLLN that shipped with Community Fix v1.1, `xlive.dll.xlln-original` from the reference install (1,871,360 B, sha 62b27d0d…, `XLLN-Config-Version:1.6.2.1`). This is the build that wrote the host trace behind TRACE_SPEC. | XLiveEmu cannot host or search, so it cannot produce a guest trace. |
| Turn on XLLN debug logging | **Not available.** This release build of XLLN has no log file. It has no `InitDebugLog` or `XSessionCreate … is hosting` strings, and `-xllndebuglog` appears only in its help text, not in its option parser. The TRACE_SPEC host log came from a debug build that is not on this PC. Replacement: a Frida tracer on the game's xlive import table (§2). | No file log to read. |
| Copy (not junction) the game folder to `D:\sfxt-re\tmp\rx1\game\` | Per-instance folders `D:\sfxt-re\tmp\rx1\inst1..4\`. `archive`, `patch`, `resource` and `stream` are **junctions**. `SFTK.exe`, the small root files, `xlive.dll` and `XLiveLessNess\` are copies, so XLLN's config, profile and storage stay in the instance. | The test rules require junction copies. XLLN never writes into the asset folders. D: had 41 GB free and the game is 7.1 GB. |
| "the current sidecar" with `SFXT_PAD_LOG=1` | **No sidecar.** The shipping sidecar always replaces the main menu's online case (`Match.cxx` `AttachMatchHooks`: `topMenuCases + 2 = OnlineItemCase`, which opens the room overlay), so with it the native LIVE Battle flow cannot be reached. The tracer does the pad log, the press file and the integrity bypass itself (§2). | Building a variant sidecar was not possible: the shell this run had refuses `powershell` and `cmd`, so `scripts\build.ps1` cannot run. Changing `Match.cxx` is also outside RX1's file ownership. |
| 2, then 3, then 4 instances | 1 and 2 only. | Blocked at the main menu (§4). |

XLLN config per instance (`XLiveLessNess\xlln-config-<n>.ini`):

- user `RX1-P<n>`, LIVE and online enabled, auto login 1;
- broadcast `127.0.0.1:0`, so nothing leaves the PC; the default `glitchyscripts.com:1100` hub is off;
- `xlln_network_instance_port = 39000+n`;
- XHV off and no UPnP module.

Instance n starts with `-xlln_local_instance_id=n`.

## 2. Tooling (outside the repo, reusable for the rerun)

Location: `D:\sfxt-re\tmp\rx1\tools\`, with Python and Frida 17.26.2 in the venv `D:\sfxt-re\tmp\rx1\venv`.

- `setup_instances.py N`: builds `inst1..N` as described in §1.
- `run_traced.py n <logdir>` and `start_run.py N <logdir>`: spawn `SFTK.exe` suspended under Frida, load
  `xtrace.js`, then resume. The log goes to `<logdir>\inst<n>.log`.
- `xtrace.js` hooks:
  - **All 113 xlive ordinals the game imports.** Hooks go on the import table, with names from
    `xlive-ordinals.txt`. XLLN's export names do not line up with its ordinals: hooking by export
    name showed "XWSASetLastError" being called with random arguments, hundreds of times.
  - Each call is logged as `[ms] tid xlive: <Name> <args> -> <ret>`. These are decoded:
    - `XUserSetContext` and `XUserSetProperty`;
    - every XSession call, including SearchEx contexts and properties, and the results once its
      XOVERLAPPED completes;
    - QoS lookup and listen;
    - XNet address calls;
    - socket create, bind, connect, accept and listen;
    - notifications.
  - **The game's own hooks:**
    - pad update `0x7A5F80` (`pad i: dev d held m pressed m`);
    - flow row `0xBD2900` (`flow: <state> <kind> <message>`, as D17);
    - the regulation integrity check `0x8BDBA0`, forced to pass for BLC, CMG and WHC, as the
      sidecar's `IntegrityHook` does.

    All three addresses come from `src/sfxt/System.cxx`, Community row, fields `padUpdate`,
    `flowRow` and `integrityCheck`.
  - A press file, like `SFXT_PRESS`: `inst<n>\press.txt` holds hex masks, and each mask is pressed
    on pad 0 for 6 frames.
- `drive.py`:
  - `launch`, `list` and `place`;
  - `shot`, which uses `PrintWindow` with `PW_RENDERFULLCONTENT`, needs no focus and works on the
    D3D9 window (this answers the shot half of U15 for one PC);
  - `keys`, `press`;
  - `kill`, scoped to `D:\sfxt-re\tmp\rx1`;
  - `others`.
- `step.py`, `await.py`: press, wait, take a shot and print the new log lines; wait for a log regex.
- `probe_*.js` with `probe_attach.py`: attach to a running instance. `probe_signin.js` delivers the
  0x0A and 0x02000001 notifications; `padtry.py` brute-forces menu input (§4).

## 3. What was measured (evidence lines)

### 3.1 Boot, before the title (identical on both instances; run f, inst2)

```
[    3049] xlive: XLiveInitializeEx 0x1b6f450 0x35005800 ... -> 0x0
[    3049] xlive: XNotifyCreateListener 0xef 0x0 ... -> 0xb14
[    3053] xlive: XNotifyCreateListener 0xa7 0x0 ... -> 0xb40
[    3053] xlive: XUserCreateAchievementEnumerator ... -> 0x0     (XEnumerate x11, the last -> 0x12, XCloseHandle)
[    3425] xlive: XNetStartup ... -> 0x0
[    3426] xlive: XWSAStartup 0x202 ... -> 0x0
[    3426] xlive: XWSAStartup 0x2 ... -> 0x0
[    3426] xlive: XOnlineStartup ... -> 0x0
[    3426] xlive: XHVCreateEngine ... -> 0x88780078                 (XHV disabled in the XLLN config)
[    4639] flow: Game Launch Init
[    4673] xlive: XUserSetContext user 0 id 0x8001 value 0 -> 0x0
[    4674] xlive: XUserSetContext user 0 id 0x0 value 1 -> 0x0
[    4674] xlive: XUserSetContext user 0 id 0x1 value 1 -> 0x0
[    4722] flow: Boot Transit Next
[    4772] flow: Advertise Launch Init
[    4806] xlive: XUserSetContext user 0 id 0x0 value 0 -> 0x0
[   10143] flow: AutoSave Transit Next
[   13265 .. 29776] flow: LogoCapcom / LogoNvidia / LogoDOLBY / LogoCRI / LogoScaleform / Opening Transit Next
[   33469] flow: Title Transit Cancel
```

Two listeners are created, with areas 0xEF and 0xA7. XLIVE_API must deliver to both.

### 3.2 Title Start: the LIVE bring-up (the same for host and guest, before any menu; run f, inst1)

```
[   93760] pad 0: dev 0 held 0x4000 pressed 0x4000
[   93793] xlive: XUserCreateAchievementEnumerator ... (x2, with XEnumerate cb 25300)
[   93811] xlive: XSocketCreate af 2 type 2 proto 254 -> 0xd2c      VDP
[   93811] xlive: XSocketBind sock 0xd2c 00000000:1002 -> 0x0
[   93811] xlive: XSocketCreate af 2 type 2 proto 254 -> 0xeec      VDP
[   93812] xlive: XSocketBind sock 0xeec 00000000:1000 -> 0x0
[   93812] xlive: XSocketCreate af 2 type 1 proto 6 -> 0xf3c        TCP
[   93812] xlive: XSocketSetSockOpt sock 0xf3c level 0x6 opt 0x1 val 0x1 -> 0x0   TCP_NODELAY
[   93812] xlive: XSocketBind sock 0xf3c 00000000:1000 -> 0x0
[   93812] xlive: XSocketListen sock 0xf3c backlog 16 -> 0x0
[   93812] xlive: XSocketCreate af 2 type 2 proto 17 -> 0xe1c       UDP
[   93812] xlive: XSocketSetSockOpt sock 0xe1c level 0xffff opt 0x20 val 0x1 -> 0x0   SO_BROADCAST
[   93812] xlive: XSocketBind sock 0xe1c 00000000:1001 -> 0x0
[   93813] xlive: XNetGetTitleXnAddr  {ina 00784077 online 00784077 port 0 enet 774078101300 abOnline 7740780000...00101300} -> 0x86
[   93814] xlive: XStorageBuildServerPathByXuid 0x6b809b4c 0x90000 0x2 0x0 -> 0x0
[   93814] xlive: XStorageDownloadToMemory 0x0 ... 0x10000 ... -> 0x3e5
[   93827] xlive: XGetOverlappedExtendedError ... -> 0x8015c004
[   94263] xlive: XLiveContentCreateEnumerator 0x20 ...; XEnumerate cb 1024 ov ... -> 0x3e5; XGetOverlappedResult -> 0x0
[   94287 .. 94607] 10 x (XLiveContentCreateEnumerator 0x1, XLiveContentCreateAccessHandle 0x0 ...)   save/content checks
[   93911 .. ] (worker thread) XLiveCreateProtectedDataContext / XLiveProtectData (two-call 0x8007007a then 0) / XLiveCloseProtectedDataContext
[   96169] flow: Advertise Transit Next
[   98797] xlive: XUserSetContext user 0 id 0x0 value 1 -> 0x0      presence: main menu
[   98896] xlive: XUserReadProfileSettings title 0x0 user 0 n 1 -> 0x7a
[   98896] xlive: XUserReadProfileSettings title 0x0 user 0 n 1 -> 0x0
```

From then on the game polls `XSocketAccept` on the TCP listener every frame (-1 while no peer
connects). It also calls `XSocketRecvFrom` twice per frame (1,200 per 10 s) and
`XUserGetSigninState(0)` once per frame (-> 2).

What this settles for xlive (XC1/XT):

- The LIVE sockets open at **Title Start, not at the LIVE Battle item**:
  - VDP 1002 and VDP 1000;
  - TCP 1000 with NODELAY, listening with backlog 16;
  - UDP 1001 with SO_BROADCAST.

  This is the same order and the same ports as the TRACE_SPEC host. The guest does not differ.
- `XNetGetTitleXnAddr` returns 0x86 (ETHERNET, STATIC, ONLINE, as `XNET_GET_XNADDR_*` documents
  them).
- `XStorageDownloadToMemory` goes pending, then fails with `0x8015c004`, and the game carries on.
  Ember's 5345 can fail the same way.
- With a fresh LIVE profile, the first Start shows "Cannot find saved data. Would you like to create
  new save data?" (`shots/` of run d). The save is reached through `XLiveContent*`, not under
  `Documents\CAPCOM\SFTK\savedata` (no new folder appeared there). This feeds RX3 (U5).
- The title accepts Start only near its start. A press 34 s into the title was ignored, and the
  title went to `DemoBattle` about 37 s in (run f: press at 67496, `DemoBattle Transit Next` at
  72191). A press at the `Opening`/`Title` boundary was taken. Flows must press within a few seconds
  of `flow: Title Transit Cancel`.
- Without the sidecar's IntegrityHook the attract demo kills the game. Run a, both instances:
  `Integrity check failed: patch/CMN/battle/regulation/latest/WHC/WHC.bcm` (and `BLC/BLC.bac`) in an
  "Error when loading assets" box. With the hook (runs b to g) the log shows
  `assets: CMG has no integrity entry, allowed`. Any e2e run without the sidecar needs the bypass.
- Pad devices:
  - with no controller attached, all four entries read `dev -1`;
  - a real keyboard key shows as **device 7**;
  - a mouse event as device 6 (mask 0x100).

  The title takes a pad-entry press only when a device is set. The tracer borrows device 7 for its
  press frames.

### 3.3 The blocker: the main menu takes no input under XLLN online sign-in

| Run | Instances | Result | Deciding lines |
|---|---|---|---|
| a `20261108-rx1-2inst` | 2 | infra: no integrity bypass, the attract demo quit both | the `Integrity check failed: … WHC.bcm` dialog text, read from its Static control |
| b `…-2inst-b` | 2 | infra: keyboard SendInput did not reach the title, and no press file yet | no `pad` line after `keys Enter` |
| c `…-2inst-c` | 2 | infra: Start from `dev -1` was ignored at the title | `pad 0: dev -1 held 0x4000` then `flow: DemoBattle` |
| d `…-2inst-d` | 2 | reached "Cannot find saved data" on inst1; killed to fix the tracer's decoders | `XSocketBind … :1002/1000/1001`, `XNetGetTitleXnAddr` |
| e `…-2inst-e` | 2 | both: `flow: Game Launch FileError` right after the title ("Failed to load game", OK did nothing). This was likely the integrity check on the demo; the bypass did not log on that attempt. Then **foreign** keyboard input arrived (see §5) | `[41465] flow: Game Launch FileError` |
| f `…-2inst-f` | 2 | both reached MAIN MENU (RX1-P1, RX1-P2, LIVE signed in). **The menu did not move** on pad-entry presses (dev 0) | `flow: Advertise Transit Next`, then `pad 0: dev 0 held 0x2` ×n and the cursor still on Arcade (`shots/f1-10-live.png`) |
| g `…-2inst-g` | 2 | MAIN MENU drawn and **dead to all input**: injected dev 7, the real keyboard while focused (`pad 0: dev 7 held 0x2` from `keys Down`), and Start / OK / Down | `shots/g1-02` … `g1-07`; `XNotifyGetNext` delivered nothing (probe), `XUserGetSigninState -> 2` |
| overlay `…-1inst-overlay` | 1 | the same with `xlln_overlay_enabled = 1`. A brute force of Down on entry 0-3 × device 0/1/2/3/7 (`padtry.py`) moved nothing | `padtry` output: the Arcade bar stays lit for every combination |

The game loop kept running in the dead menu: `XLiveRender` and `XUserGetSigninState` were called 600
times per 10 s. No overlapped operation was being polled: a 4 s probe saw no `XGetOverlappedResult`
and no `XEnumerate`. Notifications 0x0A and 0x02000001 were injected into the live process
(`probe_signin.js`: `delivered a param 1 … delivered 2000001 param 0 to listener 0xba8`), and the
menu still took no input.

So the cause is not overlapped polling and not the missing sign-in notification. It is not pad
injection either, because the real keyboard failed too.

Open lead: XLIVE_API's notification table says `XN_SYS_UI` (0x09) sets a "guide open" byte at
C 0x11C7940 and pauses the game. The probe read 0x4C there, which looks like part of a pointer
rather than a BOOL, so either the address is not that flag or the flag is wider. RX2 should verify
this address. If an XLLN path sets it, it would explain a menu that draws but ignores input.

The host trace in TRACE_SPEC was recorded with a physical pad 0 and the XLLN overlay in use
(`OverlayGamepadReadPad takes gamepad input from pad 0`, l.191). The next try should use a real
controller, or a virtual XInput pad such as ViGEm, on pad 0.

## 4. The unknowns: status

| # | Status | Evidence / next step |
|---|---|---|
| U1 (guest call order, SearchEx proc and filters, join Create flags) | **open** | Only the shared prefix is known (§3.1-3.2). Rerun with a working menu; `xtrace.js` already decodes SearchEx and completes its results. |
| U2 (`XUserSetContext` per Endless/Scramble option) | **open** | Boot contexts only: `0x8001=0`, `0=1`, `1=1`, `0=0`, and after the menu `0=1`. |
| U3 (cursor paths, tab key, back mask, default rows) | **partly** | Main menu rows on this build: Arcade, Versus, **LIVE Battle** (row 2, as ONLINE_FLOW), Training, Challenge, Customize, Player Data, Options, Store, LIVE, Quit (`shots/f1-02.png`). Default cursor: Arcade. The title needs Start (0x4000) within a few seconds of `Title Transit Cancel`. The paths inside LIVE Battle are not reached. |
| U7 (Scramble 4-human 2v2, Form Team) | **settled elsewhere** (2026-11-10) | Static RE (BUILD_PLAN U7, package 2V2): Form Team is the lobby model's team request (ch05 msg 8/9); 2v2 is the Endless lobby's team battle, not Scramble. |
| U8 (Endless queue rule) | **settled elsewhere** (2026-11-10) | Static RE (BUILD_PLAN U8): C 0xBAD270 pairs the first two units in queue order; the loser goes to the back (0xA9A790). |
| U9 (rejoin within 45 s) | **open** | |
| U15 (shots on D3D9) | **answered for one PC** | `PrintWindow(…, PW_RENDERFULLCONTENT)` gives the full game frame with no focus (every shot in the run folders). |

## 5. Interference and incidents (for whoever reruns this)

- **Other sessions drove these windows.** Keyboard input this run did not send reached RX1's
  instance 1. The run e log shows `pad 0: dev 7 held 0x40` ×12 and `held 0x2` between 509 s and
  538 s, after this run's last action. The windows were also moved: they had been placed at
  (0,0) and (1000,0) and were found at (338,338) and (92,81).

  `game-drive.ps1` picks "the first SFTK window", so with several game sessions on one desktop its
  keys can land in another session's game. The rule "one game session per desktop at a time" was not
  enforced across sessions. Rerun RX1 with the desktop to itself.
- **A foreign SFTK.exe was killed.** Early on, an unscoped `drive.py kill` also killed an SFTK.exe
  that was not RX1's (pid 44520; its path was not captured). `kill` now only stops processes under
  `D:\sfxt-re\tmp\rx1`.
- Another session's `%APPDATA%\sfxt\press.txt` and `sfxt.log` were active at 13:24. RX1 used its own
  press file per instance and never touched `%APPDATA%\sfxt`.
- No game install was modified. Every RX1 instance was closed at the end (`drive.py others` listed
  none).

## 6. Rerun recipe

1. `python D:\sfxt-re\tmp\rx1\tools\setup_instances.py 4`. The configs already exist; check
   `xlln_overlay_enabled`.
2. Attach a real or virtual XInput controller as pad 0. Keep the desktop free of other game sessions.
3. `venv\Scripts\python tools\start_run.py N D:\sfxt-re\tmp\e2e-runs\<stamp>-rx1-<N>inst`.
4. Per instance: `python tools\await.py <logdir> <n> "flow: (Opening|Title) " 150 start start start start`.
   Then drive with `step.py` and confirm each step with `shot`.
5. Host: LIVE Battle → Endless/Scramble → Create. Guest: Search. The `xlive: XSessionSearchEx …`,
   `XSessionCreate flags …`, `XSessionJoinRemote …` and `XUserSetContext …` lines become U1 and U2.
   `grep "xlive:"` on the guest log, without the `quiet` lines, gives `guest-sequence.txt` in I10
   form.
