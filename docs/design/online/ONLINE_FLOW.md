# SFxT native online flow, end to end, and how to drive it in tests

Scope: the menus, events and session calls from the main menu's LIVE item to a battle,
its result, the next match and leaving, on Community Fix v1.1 (`SFTK.exe` fc1d9604, the
same code as retail 1.4 13d70093). The spec also covers which mode carries 2, 3 and 4
humans, sign-in and the gamertag, and how an e2e test can drive all of it.

Addresses: **C** = Community fc1d9604, **S** = Steam unpacked 662b50cd (named in IDA).
Most work was done on S, with the RTTI names applied, and ported to C in two ways:
vftables by RTTI (same class and subobject offset; a fresh scan of `fix11.exe`, 3292
COLs), and functions by a masked byte window (`port_addresses.py` method). Both methods
reproduce the known pairs 0x827130→0x821F40 and 0xACE010→0xAC9890. "≈" = the port is
approximate (a nearby match, not a unique window). The tools and dumps are in
`D:\sfxt-re\tmp\ida-online\flow\`: `dec_*.txt`, `dec2_*.txt` (Hex-Rays),
`vt_port.txt` (every vfunc S→C for the classes below), `xlive_callers.txt`,
`flow_orig.txt`/`flow_patch.txt` (the decoded flow graph), `port.py`, `xdis.py`,
`m4s.py`.

## 1. The flow graph is data: `boot\game\flow.emz`

`flow.emz` = `#EMZ` header (16 B) + raw deflate (`zlib.decompress(d[16:], -15)`) of a
CSV with the columns `from,kind,message,to,fadeOut,fadeIn,…`. The title update ships
its own copy in `patch\CMN\boot\game\flow.emz`; the only difference from `resource\` is
four `Launch,Reset,…,OnlineBattleMenu` rows (see §9). The online rows:

```
MainMenu,Transit,Network,NetworkMode
NetworkMode,Launch,Init,NetworkMenu            NetworkMode,Transit,Prev,MainMenuBackToTop
NetworkMenu,Transit,OnlineBattle,OnlineBattle  (also ReplayChannel, Ranking, TitleSetting, CommentSetting, BenchMark_NM)
OnlineBattle,Launch,Init,OnlineBattleMenu      OnlineBattle,Transit,Prev,NetworkMenu
OnlineBattleMenu,Transit,{RankedMatch|EndlessBattle|JumbleBattle|BriefingRoom|BenchMark_OB|Terminal}
RankedMatch,Launch,Init,RM_Lobby   RM_Lobby→RM_CharaSelect→RM_StageSelect→RM_Versus→RM_Battle→Terminal
EndlessBattle,Launch,Init,EB_Lobby EB_Lobby,Next,EB_CharaSelect→EB_StageSelect→EB_Versus→EB_Battle,Next,EB_Lobby
                                   EB_Lobby,Transit,Versus,EB_Versus      (spectators skip select)
JumbleBattle,Launch,Init,EB_Lobby  (Scramble reuses the EB_ states)
BriefingRoom,Launch,Init,BR_CharaSelect  BR_CharaSelect→BR_Versus→BR_Battle,CharaSelect,BR_CharaSelect
BriefingRoom,Launch,Intrusion,BR_Intrusion  BR_Intrusion,Launch,Init,RM_Lobby  BriefingRoom,Launch,Versus,BR_Versus
Game,Launch,Invitation,Invitation   Advertise(ComeBack),Transit,Invitation,Invitation
Invitation,Transit,{OnlineBattle→NM_OnlineBattle | EndlessBattle→NM_EndlessBattle | JumbleBattle→NM_JumbleBattle | MyChannel | ProviderChannel | MainMenuBackToTop}
NM_EndlessBattle,Launch,Init,OB_EndlessBattle   OB_EndlessBattle,Launch,Init,EndlessBattle   (same shape for NM_RankedMatch/NM_JumbleBattle/NM_OnlineBattle)
```

The classes register state names in `NetworkMode::RootEvent::vf1_o16` (S 0xAD5140 / C
0xAD09C0): `NetworkMenu, OnlineBattle, ReplayChannel, Ranking, TitleSetting,
CommentSetting, OB_RankedMatch, OB_EndlessBattle, OB_JumbleBattle, RC_MyChannel,
RC_ProviderChannel, Terminal`. `vf5_o16` (C 0xAD0550) reads the entry name
(`NM_OnlineBattle/NM_EndlessBattle/NM_JumbleBattle/NM_MyChannel`). An event changes
state with `(*this+88)(this, std::string name)` ("Transit": `Prev`, `Next`, a state
name) and posts with `(*this+84)(this, name, 0)`. This is the same mechanism the
sidecar's `flowRow` hook (C 0xBD2900) already sees.

## 2. Menus, step by step

Pad bits (menu pad entry, Match.cxx): up 0x1, down 0x2, confirm 0x40, back 0x80, Start
0x4000. Left/right were not measured; 0x4/0x8 is a **guess**. Menus repeat input only
after the screen slides in, so wait about 300 frames after a scene is built (as
`EnterVersusNow` does).

### 2.1 Main menu → LIVE Battle (case 2)

- `MainMenu::MenuWndImplTop` vft C 0xE1C494 (S 0xE214CC). vf47 = the confirm handler, C
  0xB33880 (S 0xB382C0). It uses `jmp [edi*4+0xB33C0C]`. The cases are: 0 Arcade,
  1 Versus, **2 LIVE Battle** (C 0xB339AB), …, 8 Store, 9 Guide (`XShowGuideUI` 5215),
  10 Quit.
- Case 2 schedules the task C **0xB32EF0** (S 0xB37930) through `this+0x1B0`. The task
  runs:
  1. `signin->vf13(0)`: is the user LIVE-enabled. False shows the dialog
     `ID_DLG_NET_0203` and stays on the menu.
  2. Then the task S 0xB37890: `signin->vf10(0)` (signed in to LIVE). True → S 0xB37460
     (C 0xB32A20) → Transit `Network`. False → `signin->vf5(1)` (re-poll), then S
     0xB37660.
- **Sidecar today:** `AttachMatchHooks` overwrites table entry 2 (0xB33C0C+8) with
  `OnlineItemCase`, which opens the Ember room. The native flow needs the original
  0xB339AB back, behind a switch such as `SFXT_NATIVE_ONLINE`.
- **Cursor:** Arcade is item 0, Versus item 1, LIVE Battle item 2. Drive it with Down,
  Down, Confirm (Match.cxx already assumes "two below Arcade").

### 2.2 LIVE BATTLE submenu (`NetworkMenuEvent`, vft C 0xE0C82C)

The items come from `network_menu.m4s`: Online Battle, Replay Channel, Leaderboards, …,
Title, Comment. The select handler is IListener vf1_o132, C **0xAD2010** (S 0xAD6790).
For item 0 (Online Battle):
- `signin->vf16(0)` = `XUserCheckPrivilege(user, 254 MULTIPLAYER_SESSIONS)`. False shows
  the dialog `ID_DLG_NET_0201`.
- The **computer rank** global C **0x11C1614** (S 0x11C7814) must be nonzero. If it is 0,
  the game shows `ID_DLG_WARNBENCH2`: "Please test your machine before playing
  multiplayer game. Do you want to launch benchmark now?". This is QLOC's PC benchmark
  (Options → Benchmark); its rank A..E filters lobbies. The setter is C 0x794FD0
  (`mov [0x11C1614], eax`). The writers are S 0x7F2650 (C 0x7ED450, presumably the
  save-data load, **guess**) and S 0xA00480/0xA02310 (benchmark end). A fresh test
  profile will hit this dialog. Run the benchmark once per profile, or have the sidecar
  store a rank (1 = best, **guess**) before the menu.
- Then Transit `OnlineBattle`. Cursor: Confirm on item 0.

### 2.3 ONLINE BATTLE menu (`OnlineBattle::MenuEvent` + `OnlineBattleMenu::MenuManager`)

`OnlineBattleMenu::MainMenuWndImpl::vf24` (S 0xB40BF0) builds 5 items (texts from
`online_battle_menu.m4s`):

| idx | id | text | opens |
|---|---|---|---|
| 0 | ID_OBM_0100 | Ranked Match | RankMatchWndImpl: rounds, time, area, opponent skill, computer rank |
| 1 | ID_OBM_0101 | Endless Battle | EndlessJumbleWndImpl, mode 0. Two tabs: **Search** (0252: rounds, time, area, rank) and **Create** (0253: **Size**, rounds, time, area, **Private Slots**, rank) |
| 2 | ID_OBM_0102 | Scramble Battle | EndlessJumbleWndImpl, mode 1 (0254 search / 0255 create) |
| 3 | ID_OBM_0103 | Briefing Room | the partner pair practices (needs a partner) |
| 4 | ID_OBM_0104 | Partner Settings | PartnerWndImpl: Invite a Partner, Search for a Partner, skill, area, **Mode** (Ranked/Endless/Scramble) |

`MenuEvent` vftables, C (S): +0 0xE1147C (0xE164A4), +0x10 0xE11540, +0x84
**IListener 0xE11574** (0xE1659C), +0x88 0xE115BC. The IListener slots the MenuManager
calls (C addresses, `thiscall`, `this` = MenuEvent+0x84):

| vf | C | S | does (from code) |
|---|---|---|---|
| 1 | 0xA859D0 | 0xA8A160 | main item chosen (0..5): open the sub-window (flags +0xA8 bits 2/4/8/0x20) |
| 3 | 0xA85780 | 0xA89F10 | **Search Endless**: criteria [0]=0, [1]=1 → S 0xA89860 (C 0xA850D0) |
| 4 | 0xA864D0 | 0xA8AC60 | **Create Endless**: criteria [1]=1 → S 0xA8A8E0 (C 0xA86150) |
| 5 | 0xA85530 | 0xA89CC0 | **Search Scramble**: criteria [1]=2 → 0xA850D0 |
| 6 | 0xA861D0 | 0xA8A960 | **Create Scramble**: criteria [1]=2 → 0xA86150 |
| 7 | 0xA84A20 | 0xA891B0 | **Ranked search**: criteria [0]=1 … → S 0xA88F90 (C 0xA84800), quick match through the +0x900 accessor |
| 8 | 0xA849B0 | 0xA89140 | Partner: start a partner search/match (S 0xA88E50) |
| 10 | 0xA83E00 | 0xA88590 | **join search result `i`** (`dword_11C76E0 = i`) → S 0xA881F0 (C 0xA83A60) → S 0xA86C90 → `(SessionSystem+0x81C)->vf3(result)` |
| 9, 15 | 0xA83870, 0xA85370 | | leave-lobby confirmations (`ID_DLG_NOB_0000/0009`) |
| 12, 13, 14 | | | gamer card / friend UI (`dword_11CF918+36` = XShowGamerCardUI) |

Each listener gets a `u16[8]` of the window's settings. It saves them into the save data
(Endless +0x6C, Scramble +0xB0, Ranked +0xF4) and maps them into a **criteria struct**
(0x4C bytes, 19 dwords):

- [0] ranked (1)
- [1] mode (0 Ranked, 1 Endless, 2 Scramble/Jumble, 3 replay channel)
- [2] and [3] rounds/time choice (1..3, or "any" = 3/4)
- [4] area is "same"
- [5..10] computer-rank filter bits
- [12] = 1
- [13] ranked: BP from the save (+0x180)

The setup step appends [19] = max members and [20] = private slots: search uses [19]=8,
create takes both from the window. The exact `u16` field order is a **guess** beyond
[0], [1], [2], [6]. Log one real call before hard-coding it.

What happens next:
- **Create** (S 0xA86F70, C 0xA827E0) shows the popup `ID_DLG_NET_0300` and sets the
  per-frame state S 0xA86A90. The host path ends in `Session_XLive` "SESSION CREATE"
  (§3).
- **Search** (S 0xA86DE0, C 0xA82650) shows `ID_DLG_NET_0301` and calls
  `SessionSystem+0x16D0` (SessionFinder_XLive)->vf3 → XSessionSearchEx. The task S
  0xA8A720 (C 0xA85F90) then:
  - **-1**: no lobby found; closes.
  - **2**: results found; joins one (`--retries`, 3 tries, through 0xA83A60).
  - **1**: re-searches (S 0xA897E0). This looks like a fallback to hosting or retrying;
    **guess**.
- **Leaving the menu by state, not by UI:** `MenuEvent` polls S 0xA88900 (C
  **0xA84170**, strings verified). The game session accessor (`SessionSystem+0x81C`)
  ->vf7 (+0x1C) = "in a session". When that is true, the poll reads the session's
  criteria (`->vf5()+4` = mode) and Transits `RankedMatch` (0), `EndlessBattle` (1) or
  `JumbleBattle` (2). The partner accessor (+0x900) being ready Transits `BriefingRoom`.
  **So any code that creates or joins a game session makes the menu go to the right
  lobby by itself.**

### 2.4 Lobby (`EB_Lobby` / `RM_Lobby`): `OnlineBattle::LobbyEvent`

- vft C 0xE0F904; IListener +0x84 C 0xE0F9F8; SessionListener 0xE0FA44.
- `Lobby::MainMenuWndImpl::vf24` (S 0xAC18E0) items (`lobby_menu.m4s`):
  1. **Ready** (0100) ↔ Not Ready (0102)
  2. **Form Team** (0103) ↔ Leave Team (0104)
  3. Friend Invite (0117)
  4. Remove Player (0111, host only)

  Ranked uses `RankMatchMainMenuWndImpl` (Ready only). Player plates show
  Ready / Pair / Battle / Watch / Host / Select (`lobby_plate.m4s`, drawn by Flash).
- LobbyEvent IListener slots (C):
  - vf0 0xAA91D0 → `session->vf26` **Ready**
  - vf7 0xAA91A0 → `session->vf27` Not ready
  - vf3 0xAA8C70 = gamer card of the player at an index
  - vf5 0xAAACA0 = leave → `ReturnToOnlineBattleMenu` (`ID_DLG_NOB_0100/0101`)
  - vf8 0xAAB440 = leave to the Briefing Room (`GetFightRequestType`)
  - vf9/vf10/vf11 = kick and leave confirmations
- The session methods (vtable `Session_XLive` C 0xE42294; each sends a TCP message on
  ch01):

| vf | C | S | message (id byte) |
|---|---|---|---|
| 26 | 0x7BFC60 | 0x7C04C0 | PlayerStateChangeRequest (4) {kind 0, value 1}: Ready |
| 27 | 0x7BFAC0 | 0x7C0320 | PlayerStateChangeRequest (4) {0, 0}: Not ready |
| 29 | 0x7BF910 | 0x7C0170 | PlayerStateChangeRequest (4) {kind 8, 1}: Form Team or Watch (**guess**) |
| 30 | 0x7BF770 | 0x7BFFD0 | PlayerStateChangeRequest (4) {8, 0}: the reverse |
| 32 | 0x7BF680 | 0x7BFEE0 | ReturnToLobby (8), host only |
| 34 | 0x7B2800 | 0x7B3070 | "START PROC" (XSessionStart; host S 0x7B25F0 / guest S 0x7B23C0) |
| 35 | 0x7B55E0 | 0x7B5E50 | "STATS UPLOAD" (XSessionWriteStats) |
| 36 | 0x7B17E0 | 0x7B2050 | "END PROC" (XSessionEnd) |

  This agrees with TRACE_SPEC §3: ch01 id 04/05 = PlayerStateChange request/notify.
  `Game_XLive::vf4` (C 0x7BB8A0 by RTTI; S 0x7BC110) sends PartnerGameLeaveRequest (21) or
  PartnerGameLeaveImmediate (22).

### 2.5 Select, versus, battle, result

| state | class (vft C) | notes |
|---|---|---|
| EB_/RM_CharaSelect | `OnlineBattle::CharaSelectEvent` (0xE0F52C; IListener +0x84 0xE0F63C; network +0xA0 0xE0F684) | TCP ch06 cursor/pick/roster messages (TRACE §3) |
| EB_/RM_StageSelect | `OnlineBattle::StageSelectEvent` (0xE0FB64) | ch06 0c/0d |
| EB_/RM_Versus | `OnlineBattle::VersusEvent` (0xE0FCB4) | host StartLoad C 0x7C0AD0 / guest 0x7B3B60 (Match.cxx), ch01 06, then 07; then `XSessionStart` (§3) |
| EB_Battle | `EndlessBattle::BattleEvent` (0xE10134; SessionListener +0x84 0xE10228) | VDP :1000 input stream; ch03 per-round state |
| RM_Battle | `RankedMatch::BattleEvent` | ranked result UI, then Terminal |
| BR_* | `BriefingRoom::{RootEvent 0xE0D6BC, CharaSelectEvent 0xE0D344, BattleEvent}` | BriefingRoom chara apply C 0xAC9890 |

- After `EB_Battle`, Next goes back to `EB_Lobby`; the game has no rematch menu online.
  The lobby picks the next pair: the winner stays and the next in line challenges
  (**guess** on the queue rule; TRACE shows 6 `XSessionStart` on one handle).
- Members who are not fighting take `EB_Lobby,Transit,Versus,EB_Versus`. They skip
  select and spectate through `Input::Detail::OnlineSpectateState`.
- `EndlessBattle::RootEvent` (vft C 0xE103EC) handles these messages:
  - `End`
  - `RequestLeave`: shows `ID_DLG_NOB_0403` ("…disbanded from your partner") if
    partnered.
  - `CheckConnection`
  - plus string-compared queries (`IsSpectator`, `VersusEvent::Create`,
    `EnableCheckPartnerLeft`, …).

  Its SessionListener (vft C 0xE104E4, 24 slots) shows the disconnect, host-migration
  and kick dialogs (`ID_DLG_NOB_0207/0217/0219/0220/0221`, then Transit `Init`).

### 2.6 Leave

- **From the lobby:** Pause → `RankMatchExitWndImpl`: Return to Arcade / Briefing Room /
  Online Battle menu / Main menu (`ID_NWB_LMN_0701..0704`). This drives LobbyEvent vf5
  or vf8.
- **The XLive calls:** `XSessionLeaveLocal` (S 0x7B7910/0x7B7990, C 0x7B70A0/0x7B7120),
  `XSessionLeaveRemote` on the host (S 0x7B77A0, C 0x7B6F30), `XSessionDelete` (S
  0x7B7D70, C 0x7B7500; it calls `XNetQosListen(…,0)` first to stop listening).
- **What our xlive must report:** a peer drop as a TCP disconnect, then the game runs its
  own leave path (TRACE §2.8).

## 3. Session layer and the LIVE calls each step makes

`SessionSystem_XLive` singleton: getter C **0xAF6960** (S 0xAFB030), object S 0x132EB60
(C: read it from the getter). Its subobjects:

| offset | what |
|---|---|
| +0x10 | SessionHolder_XLive (vft C 0xE41EB4) |
| +0x81C | game-session accessor; `->vf0()` = the current `Session_XLive` |
| +0x900 | partner-session accessor; vf10 (+0x28) = "has partner" |
| +0x990 | local player entity |
| +0x16D0 | SessionFinder_XLive (vft C 0xE417F8; results at `->vf7()`, +0x1C) |

The +0x81C and +0x900 names are partly **guesses**, inferred from their use.

The XLive wrappers (all are overlapped; 997 = pending):

| call | S | C | args seen |
|---|---|---|---|
| XSessionCreate 5300, guest/join form | 0x7B8A60 | 0x7B81F0 | flags = arg[0]; user = `signin->vf12(0)`; **public 2, private 0**; `XSESSION_INFO` (0x3C) copied in from the found session |
| XSessionCreate 5300, host form | 0x7B8B20 | 0x7B82B0 | flags, public = a[1], private = a[2] |
| XSessionJoinLocal 5327 / JoinRemote 5326 | 0x7B7A10 / 0x7B7840 | 0x7B71A0 / 0x7B6FD0 | user indices with private flags / XUIDs with private flags |
| XSessionModify 5322 | 0x7B7CD0 | 0x7B7460 | flags, public, private |
| XSessionStart 5318 / End 5332 | 0x7B7EA0 / 0x7B7E20 | 0x7B7630 / 0x7B75B0 | |
| XSessionSearchEx 5319 (`ROOM SEARCH`) | 0x7BE6D0 | 0x7BDE70 | see below |
| XSessionSearchByID 5320 | 0x7BE570 | 0x7BDD10 | |
| XNetQosLookup 70 | 0x7BE170 | 0x7BD910 | ≤10 hosts, 8 probes, 0x8000 bps |
| XSessionArbitrationRegister 5333 | 0x7B7B50 | 0x7B72E0 | ranked only |
| XSessionMigrateHost 5323 | 0x7B7C10 | 0x7B73A0 | |
| XSessionWriteStats 5317 | 0x7AD630 | 0x7ACDC0 | |

**Host create** = "SESSION CREATE", S 0x7B17A0 (C **0x7B0F30**). It takes the criteria
struct and makes these calls:
- `XUserSetContext` (5277) for contexts 2, 3, 4, 5, 8, 6, 12..16 (title contexts from
  criteria [1], [2], [3], [4], [11], [5..10]; the value tables at S 0xF84438..0xF84514
  are identities, with "any" mapped to -1).
- Context 9 = 0.
- Context 10 = bit 2 of [14].
- `XUserSetProperty` (5276):

  | property | value |
  |---|---|
  | 0x1000001C | computer rank (non-ranked only) |
  | 0x10000003 | 4 packed bytes from [15..18] |
  | 0x10000002 | S 0x7A8F50 (region, **guess**) |
  | 0x10000001 | `atol(version string)` |
  | 0x10000019 | [13] |

- Then **public = [19] − ([20]+1) + 1** and **private = [20]+1**. The host takes one
  private slot itself, which matches TRACE "private (1/1)".

**Search** (S 0x7BE6D0) sets these contexts:
- 0x800A GAME_TYPE = 1 if ranked or mode ≠ 0
- 0x800B GAME_MODE = 4 if ranked, else mode (1 Endless, 2 Scramble)

and the properties 0x10000002 (region) and 0x10000001 (version). It asks for up to
min(2·n, 25) results. TRACE's host had 0x800A=1, 0x800B=1 and 6 slots: **that trace was
an Endless Battle lobby.**

## 4. Which mode gives 2, 3 and 4 humans

From the help texts (`online_battle_menu.m4s` 0400–0404) and the code:

| mode | humans | sides | spectators | notes |
|---|---|---|---|---|
| **Endless Battle** | 2..N in a lobby. Size option: search asks [19]=8; TRACE had 6 slots | 1v1 tag (each human plays both characters). With **Form Team** in the lobby, 2v2 tag, one human per character (**guess**: PlayerStateChange kind 8) | yes: members not in the match watch (`Watch` plate, `EB_Lobby→EB_Versus`, OnlineSpectateState) | winner stays; best first target: 2, 3 (1 watching), 4 (2 watching or 2v2) |
| **Scramble Battle** (Jumble) | 4 fight at once, "in teams of two" | 2v2, all 4 characters on screen (Request rules [6] = 4-player flag, FINDINGS) | lobby members beyond 4 watch (**guess**) | uses the `EB_*` states; criteria mode 2 |
| Ranked Match | 2, or 4 with partners | 1v1, or pair vs pair | no | arbitration, TrueSkill stats: **avoid in tests** |
| Briefing Room | 2 partners | the pair vs a dummy or CPU | no | Fight Request lets intruders in → `BR_Intrusion→RM_Lobby` (ranked 2v2) |
| Partner (Settings) | 2 | — | — | its own XSession (`SessionStrategyPartner`, "PARTNER", Partner_XLive vft C 0xE41D2C); Mode = Ranked/Endless/Scramble; then enter the game session as a pair |

How members become fighters or spectators:
- A member is a fighter or a spectator per match, decided by the host in the lobby: the
  winner stays and the next ready member is the challenger (**guess**).
- `EndlessBattle::RootEvent` answers `IsSpectator` from that decision.
- In the battle, both fighters stream VDP inputs to every member, spectators included.
  TRACE §4 saw full-mesh 49/s while the host watched.
- For 2v2 the online chara entries carry partner flag `+0x1C` = slot odd (BriefingRoom
  apply 0xAC9890). Remote players get pad -1.

**Recommendation:**
- 2 and 3 players: Endless lobby (3 = two fight, one watches, then winner stays).
- 4 players: an Endless lobby of 4 (two fight, two watch), then Scramble (true 4-human
  2v2). Endless with Form Team is a candidate if kind 8 really is "team".
- Partner/Ranked come later (they need a second XSession and arbitration).

## 5. Sign-in and the gamertag

- **The sign-in manager** is `CsSys::SignInImplWin32`, vft C 0xE4AACC. Its slots equal
  `SignInImplXenon`'s, so it is the GFWL implementation. The global is C **0x11C9720**
  (S 0x11CF928), set in C 0x5C9F00.
- **Per-user blocks** of 0x40 B start at this+0x10 (the code indexes `this[16*user + k]`,
  which is this+0x10+0x40·user+4·(k−4)). Each block holds:
  - +0x00 signed in, +0x04 online
  - +0x08 xuid
  - +0x10 `XUSER_SIGNIN_INFO`: xuid, `dwInfoFlags` (+0x18), state, …, **`szUserName`
    at +0x28**
  - +0x38 privilege (0 full, 1 friends only, 2 none)

  Player 0's user index is at this+0x5C (vf12).
- **The methods** (C):

  | vf | C | does |
  |---|---|---|
  | 3 | 0x5CDEE0 | `XShowSigninUI` (5260) |
  | 5 | 0x5CE010 | polls `XUserGetSigninState` (5262) and `XUserGetSigninInfo` (5267) |
  | 8 | | signed in |
  | 10 | 0x5CE1F0 | online |
  | 13 | 0x5CE2F0 | `dwInfoFlags & 1` (LIVE enabled) |
  | 15 | | privilege |
  | 16 | 0x5CE420 | `XUserCheckPrivilege` 254 |
  | 19 | 0x5CE4F0 | **gamertag** = `szUserName` |

  The refresh S 0x5CE870 (C 0x5CE620) also asks privileges 252 and 251.
- **The name on the wire:** the local player entity S 0x7B9B10 (C 0x7B92A0,
  "PARTNER_UPDATE") calls `XUserGetName` (5263, 16 chars), `XUserGetXUID` (5261) and
  `XNetGetTitleXnAddr` (73). That name goes into JoinRequest (TRACE: the 281-byte
  request with "sokiee").
- **The prompts on the online path:**
  1. Main menu LIVE item: `ID_DLG_NET_0203` unless LIVE-enabled and online.
  2. Online Battle: `ID_DLG_NET_0201` unless multiplayer privilege; then the benchmark
     prompt `ID_DLG_WARNBENCH2` (§2.2).
  2b. Entering ONLINE BATTLE: `ID_DLG_NET_0303` ("Disconnected from Games for Windows - LIVE.", then
     `NetworkMode Transit Prev`) when `OnlineStateNotifier_XLive`'s zero-timeout check (started by the menu's enter,
     C 0xA86F5B) is armed; it is armed only when `XNetQosServiceLookup` returns 0, so Ember's xlive fails that call
     (FLOW, BUILD_PLAN §3).
  3. `XN_SYS_SIGNINCHANGED` (0x0A) → re-poll. A change mid-mode gives "A sign-in change
     has occurred… Returning to Title Screen".
  4. Losing LIVE: "Disconnected from Games for Windows - LIVE. Returning to the Main
     menu".
- **Ember's xlive must therefore report, per instance:**
  - `XUserGetSigninState(0)` = 2
  - `XUserGetSigninInfo` with a **unique XUID per member**, `dwInfoFlags` | 1, and
    `szUserName` = the Ember name (≤15 chars)
  - `XUserGetName` = the same name
  - `XUserCheckPrivilege` (254/252) = TRUE
  - one SIGNINCHANGED notification at start

## 6. Invitation: the native "join session X" without menus

- **Delivery:** `CsSystemImplXenon::vf22` (C 0x5CC920 ≈) calls S 0x5D0CA0 (C
  **0x5D07C0**) = `XInviteGetAcceptedInfo` (5315). It keeps the `XINVITE_INFO` if its
  user matches the signed-in one, and copies the host's `XSESSION_INFO` (0x3C).
- **Transit:** `ProdGameRoot` "App_InviteAccepted" (S 0xB3AED0; C: the function holding
  0xB36547) checks the user, then Transits **`Invitation`** from wherever the game is. A
  wrong user goes to `AdvertiseComeBack`.
- **Choosing the lobby:** the `Invitation` event (vft C 0xE0B9F4) picks the target in S
  0xAE9750 (C **0xAE4FD0**) from the session criteria: ranked → `OnlineBattle`, mode 1 →
  `EndlessBattle`, 2 → `JumbleBattle`. The flow then runs
  `NM_EndlessBattle → OB_EndlessBattle → EndlessBattle → EB_Lobby` and joins.

So Ember can make "join room code X" the game's own invite: when the room says join,
Ember's xlive raises `XN_LIVE_INVITE_ACCEPTED` and answers `XInviteGetAcceptedInfo` with
the host's session. This needs verifying at runtime: the notification id, and whether
`XSessionSearchByID` or only the `XSESSION_INFO` is used.

## 7. Driving it in tests

**A. Pad script** (works today with `SFXT_PRESS`; slow but faithful). Per instance:
1. Main menu: Down, Down, Confirm. This needs the native case 2, not the sidecar's room
   hook.
2. LIVE BATTLE submenu: Confirm (Online Battle).
3. ONLINE BATTLE menu: Down, Confirm (Endless; Down×2 for Scramble).
4. In the Endless window:
   - host: switch to the Create tab (Right? **guess**), Confirm through the settings, then
     Create;
   - guest: Search, Confirm, then Confirm on the first result.
5. Lobby: Confirm (Ready).
6. Select screens: the existing `GetLastChara` + confirm drive (`g_driving`) should apply
   unchanged, because online select also uses CharaSelectSetting cursors (**unverified**).

Wait about 300 frames per new scene. Back = 0x80 leaves. A screenshot per step (the
`game-drive.ps1 shot`) is needed until the cursor positions are confirmed.

**B. Direct hooks** (recommended for CI). All C addresses, called on the game thread from
a hook that already runs per frame (PadUpdate C 0x7A5F80):
1. **Capture `MenuEvent`** when the Online Battle menu exists: hook its vf1_o16 (C
   0xA85E10) or its ctor, and keep `this`. Or skip the menus: Transit straight to
   `OnlineBattle`, or to `NM_EndlessBattle` (whose `Launch,Init` runs `OB_EndlessBattle`).
   The Invitation path proves that entry works from the main menu.
2. **Host:** call `IListener::vf4` (C 0xA864D0, `thiscall`, ecx = MenuEvent+0x84, arg =
   `u16 settings[8]`) for Endless, or vf6 (0xA861D0) for Scramble. Better, after logging
   one real call: call C 0xA86150 with the criteria (size [19], private slots [20]). The
   poll C 0xA84170 then moves to `EndlessBattle` once the session exists.
3. **Guest:** use the invitation (§6), or vf3 (0xA85780) / vf5 (0xA85530) to search and
   then vf10 (0xA83E00) with index 0 to join.
4. **Ready:** `Session_XLive::vf26` (C 0x7BFC60) on `(*(AF6960()+0x81C)->vf0)()`, or
   LobbyEvent IListener vf0 (C 0xAA91D0).
5. **Picks and stage:** as today (cursor start + confirm), or SetChara on the online
   Request through the BriefingRoom/online apply (C 0xAC9890).
6. **Leave:** LobbyEvent vf5 (0xAAACA0), or Back in the lobby pause menu.

Test oracles in the sidecar log:
- the state names from the `flowRow` hook (`EB_Lobby`, `EB_CharaSelect`, `EB_Versus`,
  `EB_Battle`, back to `EB_Lobby`)
- xlive's `XSessionStart`/`XSessionEnd` count
- PlayerStateChange messages
- `IsSpectator` per instance
- the existing match-end and desync lines

## 8. LIVE call timeline per step (with TRACE_SPEC §2)

| step | calls |
|---|---|
| boot | `XLiveInitializeEx` (S 0x56C7D0; sets the "LIVE available" flag S byte 0x11C781D), `XOnlineStartup`/`XNetStartup` (S 0xBE35D0), notify listener, `XUserReadProfileSettings`, protected data |
| LIVE item | `XUserGetSigninState`, `XUserGetSigninInfo`, `XUserCheckPrivilege` (S 0x5CE870 refresh) |
| entering online | CommSystem_XLive: VDP :1002/:1000, TCP :1000 listen, UDP :1001 broadcast; `XNetGetTitleXnAddr`; `XHVCreateEngine` (S 0x7A7840) |
| create | `XUserSetContext`×13, `XUserSetProperty`×5, `XSessionCreate` (host form), `XSessionJoinLocal`, `XSessionModify`, `XNetQosListen` (Session_XLive vf18 S 0x7AFE00, data size 64000) |
| search / join | `XUserSetContext` 0x800A/0x800B, `XSessionSearchEx`, `XNetQosLookup` (10 hosts), then `XSessionCreate` (join form, public 2), `XSessionJoinLocal`, TCP connect, JoinRequest |
| host gets guest | QoS request, `XSocketAccept`, JoinRequest, `XSessionJoinRemote`, JoinReply and member list |
| ready / select | TCP only (PlayerStateChange, ch05 phases, ch06 select) |
| versus | StartLoad, `07` handshake, `XSessionStart`; VDP input |
| result | `XSessionEnd`, `XSessionWriteStats` (STATS UPLOAD), `XUserSetContext` 9, `XSessionModify` |
| next match | back to the lobby; same session handle |
| leave | `XSessionLeaveRemote` (host) / `LeaveLocal`, `XSessionDelete`, `XNetQosListen` off, socket close, `XOnlineCleanup` on quit |

## 9. What Community Fix v1.1 changes for online

Per `SFTK.no-xlln.patch.json` and the files:
- **Multi-instance:** file 0x16BA59, **VA 0x56C659** `jne`→`jmp`, after
  `CreateMutex`/`GetLastError()==ERROR_ALREADY_EXISTS (0xB7)`.
- **Spectator round-2 input frame fix:** file 0x42249D, **VA 0x82309D** `74`→`eb`.
- **XLLN** as `xlive.dll`.

Nothing else in the exe: fc1d = 13d7 + those 2 bytes. The `patch\` folder is **Capcom's
title update** (TU1: `ID_TU1_DLG_*`, Simple Gem Customize), not the Community fix. Its
`flow.emz` adds `OnlineBattle/OB_RankedMatch/OB_EndlessBattle/OB_JumbleBattle,Launch,
Reset,OnlineBattleMenu` (a "Reset" re-entry into the menu), plus lobby-plate and
ranked-record Flash patches.

## Open questions

1. The exact `u16 settings[8]` layout of the listener calls and the meaning of every
   criteria dword. Log a real create/search before hard-coding the direct hooks.
2. PlayerStateChange kind 8 (Session vf29/vf30): is it Form Team (pair) or Watch? Which
   LobbyEvent slot calls them?
3. The Endless queue rule (who fights next, how many watch) and the lobby **Size** range.
   Does Scramble need exactly 4, and can it start with fewer?
4. The tab switch key in EndlessJumbleWnd (Search/Create), and the default tab and
   cursor rows. The left/right pad bits.
5. Whether online select uses `CharaSelectSetting::GetLastChara` (C 0x7F1240) so that the
   current cursor-driving works online.
6. Invitation: the notification id the game listens for (`CsSystemImplXenon` notify
   loop, S 0x5CCB80 `XNotifyGetNext`), and whether a join through it needs
   `XSessionSearchByID` (S 0x7BE570) answered too.
7. The computer-rank encoding (1..5 = A..E?) and whether the save stores it (S 0x7F2650),
   so that tests can pre-seed it instead of running the benchmark.
8. Ranked needs `XSessionArbitrationRegister` and stats; keep it out of the first
   milestone unless xlive fakes arbitration.
9. The 2v2 input layout: the Detail::Director memento is 2 × 0x800 × 0x20, so how
   4 humans' pads fit into it (one 0x20 record per side with two pads?), needed for
   GGPO with 4 players.
10. Find the exact C start of App_InviteAccepted (holds 0xB36547) and of MenuEvent S
    0xA88BE0 (≈ C 0xA84450) once `fix11.i64` is analysed.
