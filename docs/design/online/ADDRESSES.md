# Community address verification (RX2)

Status: verified (2026-11-08) by static RE only, nothing run in the game. Build under test: **Community Fix
v1.1 `SFTK.exe` fc1d9604** (`fix11.i64`, auto-analysed, Hex-Rays 9.1), against **Steam unpacked 662b50cd**
(`steam.i64`, RTTI names). The checker is `D:\sfxt-re\tools\verify_online_addresses.py`, outside the repo (BUILD_PLAN
RX2). It ran on private copies of both databases: `rx2-fix11.i64` and `rx2-steam.i64`.

## Corrections (they feed SC1/SC2's `OnlineBuild` table and the specs)

None of the addresses in BUILD_PLAN §1, §2 (I9, I10) or §3 needs a change. The whole SC1 `OnlineBuild` Community
column is OK, and so are the Steam values of its patch sites (bytes) and of its vftable (RTTI). All of the
BATTLE_INPUT *(delta guess)* vftables are right. Of XLIVE_API §12, every row is OK and S:0xB49790 is now ported.
ONLINE_FLOW's "≈" MenuEvent ctor 0xA84450 is exact. The table below lists the corrections and the new ports.

| What | Spec said | Verified C | Evidence |
|---|---|---|---|
| Sign-in refresh (S 0x5CE870) | ONLINE_FLOW §5: C 0x5CE620 | **0x5CE630** (as XLIVE_API §12) | unique masked window; Hex-Rays 1.00. 0x5CE620 is a different function (0.01) |
| `CsSystemImplXenon::vf22` (S 0x5CC940) | ONLINE_FLOW §6: C 0x5CC920 ≈ | **0x5CC790** (as XLIVE_API §12) | window, and the same vftable slot; 0x5CC920 lies inside 0x5CC790 |
| Search result → lobby entry (S 0xB49790) | XLIVE_API §12: not ported | **0xB44BE0** | unique window; Hex-Rays 1.00 |
| `ProdGameRoot` App_InviteAccepted (S 0xB3AED0) | ONLINE_FLOW Q10: "holds 0xB36547" | **0xB36320** | window; the C function holding 0xB36547 is 0xB36320; Hex-Rays 0.99 |
| Case-2 task step 2 (S 0xB37890) | not ported | **0xB32E50** | the window has twins at 0xB32770 and 0xB32E50 (Hex-Rays 0.97 each); only 0xB32E50 is referenced by the case-2 task 0xB32EF0 (as S 0xB37890 is by S 0xB37930) |
| Join step 2 (S 0xA86C90) | not ported | **0xA82500** | no unique window. It is the first call in the ported join 0xA83A60, as S 0xA86C90 is in S 0xA881F0; Hex-Rays 0.94 |
| Re-search (S 0xA897E0) | not ported | **0xA85050** | the same way, from the search task 0xA85F90; Hex-Rays 1.00 |
| Partner search (S 0xA88E50) / create state (S 0xA86A90) | not ported | **0xA846C0** / **0xA82300** | windows; Hex-Rays 1.00 |
| `OnlineBattleMenu::MainMenuWndImpl::vf24` / `Lobby::MainMenuWndImpl::vf24` | S 0xB40BF0 / S 0xAC18E0 only | **0xB3C040** / **0xABD160** | the window and/or the vftable slot; Hex-Rays 0.96 / 0.98 |
| Benchmark-end writers (S 0xA00480 / 0xA02310) | S only | **0x9FBD20** / **0x9FDBB0** | windows; Hex-Rays 1.00 / 0.98 |

Two readings change what callers should expect:
- **`saveXuidPush` 0x7F92F9 is the imm8 of `push 1`**, not the opcode. The bytes are `6A 01` at 0x7F92F8 (Steam
  0x7FE4F8). SC1 rewrites the one byte at 0x7F92F9 from `01` to `02`.
- **The multi-instance site.** 0x56C654 is `cmp eax, 0B7h` (ERROR_ALREADY_EXISTS after `CreateMutexW`) and
  0x56C659 is `eb` (`jmp short loc_56C6A1`). The Steam bytes are `75` (jnz). Because of that patch, no Steam byte
  window matches Community's `sub_56C480` (S `sub_56C930`, the `$Windows/SingleInstance` boot function). The rows
  are matched by Hex-Rays instead (0.95; the patched function loses the FindWindow branch) at the same offsets
  +0x1D4 and +0x1D9.

```
0056c64e call    ds:GetLastError
0056c654 cmp     eax, 0B7h
0056c659 jmp     short loc_56C6A1        ; Steam 0056cb09: jnz short loc_56CB51
```

## HOOKS: the direct lobby entry (2026-11-10, static only, nothing run)

Build: **Community Fix v1.1 `SFTK.exe` fc1d9604 (C)** only; the Steam column of `OnlineBuild` is 0 for every HOOKS field.
Database: the private copy `D:\sfxt-re\tmp\ida-online\hooks-fix11.i64` (scripts `q.py`, `hk1.py`, `hk2.py` and their
dumps `o*.txt`, `hk1.txt`, `hk2.txt` beside it); the RE map is `D:\sfxt-re\docs\LOBBY_HOOKS.md`. Ver: **D** Hex-Rays,
**A** disassembly, **R** vftable slot by RTTI class (`flow\fix11_rtti.json`), **X** xref chain, **F** flow data. A
**guess** is marked so; the code checks each object by its vftable before it calls through it.

| `OnlineBuild` field | C | What | Ver | Excerpt / how |
|---|---|---|---|---|
| `flowManager` | 0x11C5FDC | global pointer to the flow manager; the running root event at +0xC | D, X | getter 0xBC5560 copies +0xC/+0x10; 0xAF6310 `this[3] = this[1]`; the DialogManager (0x40C6B0) and save (0x4089B0) getters go through it |
| `rootVftable` | 0xE19DE4 | ProdGameRoot, the check of the +0xC pointer | R | `.?AVProdGameRoot@SFTK@XG@@+0`, 45 slots |
| `rootAbort` | 0xBA7B70 | abort the root's child: thiscall root, no arguments, `retn` | D, A | `(*(this[1] + 24))(this + 1, &v3); if (v3) (*(*v3 + 36))(v3, 1);` |
| `rootLaunch` | 0xBA7C50 | Launch: thiscall(root, shared_ptr\<Event\>* out, std::string* msg, int), `retn 0Ch` | D, A | App_InviteAccepted 0xB364E2..0xB36512: `push 1; push &str; push &out; mov ecx, esi; call BA7C50`; `v7 = (*(*this + 112))(this); sub_AF5FB0(v7, a3);` |
| `sharedRelease` | 0x412D90 | releases the launch's out: usercall eax = &out, `retn` | D, A, X | `v1 = *(result + 4); if (v1 && !_InterlockedExchangeAdd(v1 + 1, -1)) ...`; called right after BA7C50 in 0xB36320 |
| `flowEmptyRow` | 0x132E360 | what the row lookup C 0xBD2900 returns for a miss | D | 0xAF5E60 reads only row+0 (the target), +0x38 and +0x54 (fades); a miss yields this static empty row, after the launch has aborted its child: `FlowRowExists` checks the swap row first |
| `gameXliveVftable` | 0xE4195C | Game_XLive, embedded at SessionSystem (static 0x1328938) +0x81C (`ecx = sys+0x81C`, no dereference) | R, D | slots 0 0x5395D0 (`return this[6]`), 2 0x7BC340, 3 0x7BC300, 6 0x7BAAA0 |
| `gameXliveCreate` | 0x7BC340 | vf2 create: thiscall(criteria84*), `retn 4` (`mov eax, ecx; push 0; push [arg]; call 0x7BC1B0`) | D, A, R | 0x7BC1B0: returns unless not busy and (no team or team leader), starts "GAME_UPDATE", then `session->vf52(criteria)` = 0x7B17B0, which creates only in session state 0 and not busy |
| `partnerXliveVftable` | 0xE41D2C | Partner_XLive at SessionSystem+0x900; vf10 0x7B8810 = a team of more than one | R, D | `return v3[0] > 1;` (0xA866A8: `lea ecx, [eax+900h]; call [edx+28h]`) |
| `sessionVftable` | 0xE42294 | Session_XLive; state at +0x18 (vf0 `return this[6]`): 0 reset (0x7C0950), 2 joined, 3 StartLoad | R, D | as RX2 `of.sess.vft`; no write of state 1 found |
| `sessionReady` | 0x7BFC60 | vf26 Ready: thiscall, no arguments, `retn`; sends one PlayerStateChangeRequest {0, 1} per call when the local player exists | D, R | `result = v2(this); if (result) { ... v9[1] = 1; ... }`; the host's 0x7AFDF0 re-sends one Notify 5 per request (no dedup) |
| `playerVftable` | 0xE41C9C | Player_XLive, what Session vf12 (0x539ED0, `vf10(this, {-1,-1})`) returns; vf7 0x537940 = ready bit | R, D | `return (this[3] >> 1) & 1;` |
| `charaCodes` | 0xF84CD0 | 55 `const char*` fighter codes (RYU, KEN, ... UKN), the criteria's [18] index | D | 0xA864D0: `sub_412EB0(&off_F84CD0, &dword_F84DAC, a2 + 8)` (equal length and bytes) |

Offsets used with them (same database): LobbyEvent step +0xA8 (2 running) and LobbyNetwork receive +0x8C0 (1 once
running), both set by C 0xAAA500 (D); dialog manager step +0x14 (3 = close asked, C 0x9E06E0 takes it to 4 then 0; D),
which App_InviteAccepted writes before its abort and launch; the save's Endless create settings +0x7C (FLOW).

**The create criteria** (Game_XLive vf2's 84 bytes) are built by `lobby::EndlessCriteria` exactly as C 0xA864D0 builds
them from the window's settings (D and A, every dword; the jump tables at 0xA865A5, 0xA865CB, 0xA8664F, 0xA8666A):
`w[n]` = the u16 at settings+2n, range = the u16 at +0x30. [0] 0, [1] 1, [2] w2 1/2/3 -> 0/1/2 else 3, [3] w1 1/2/3 ->
0/1/2 else 4, [4] w3 != 1, [5] 0, [6] 1, [7] range <=3 1, ==4 0, else 2, [8] 0-2 1, 3-4 0, else 2, [9] 0-1 1, 2-4 0,
else 2, [10] 0 1, 1-4 0, else 2, [11] 0, [12] 1, [13] 0, [14] w6 != 0, [15] w5, [16] byte +0xF, [17] byte +0xE, [18]
the +0x10 string's index in `charaCodes` (-1 empty or none), [19] w0 - (w6 == 0), [20] w4 + (Partner vf10). 0xA86150 adds
only the NET_0300 dialog, a 180-frame timer and its MenuEvent task; no global is set (the mode is read back from the
session's copy). What each dword means to LIVE is the session create's (C 0x7B0F30: XUserSetContext ids 2..16,
properties 0x10000003/0x10000019): `SFXT_TRACE_CREATE=1` logs the menu's own bytes for comparison (TEST_PLAN §9).

**The battle's rules from the criteria** (E2E-QUICK 2026-11-11, D in a copy `quick-fix11.i64` of fix11.i64, static only): the online battle request builders C 0xA7A2D0 and 0xA9A2D0 take Session vf5 (C 0x539610, `return this + 36`: the criteria copy at session+0x24, from 0x7B0F30's `qmemcpy(a1 + 9, a2, 0x4C)`) and set the rules' rounds from [3] (`switch (*(v7 + 12))`: 0 -> 1, 2 -> 5, 3 -> 7, else 3) and the timer from [2] (`*(v7 + 8)`: 0 -> 1800, 1 -> 3600, else 5940 frames). So ctx 3 is the timer (30/60/99 s) and ctx 4 the rounds; the default save's `ctx3 2 ctx4 1` is 99 s and 3 rounds. A guest's copy comes from the found session's contexts 3 and 4 through the inverse tables (C 0x7B9880, 0x7B9860, the 0xF7E488/0xF7E4A8 pairs; called from 0x7AF8FA/0x7AF91E). `SFXT_TEST_ROUNDS`/`SFXT_TEST_TIMER` (I11) override [3] and [2] in the host's direct create.

**Corrected from LOBBY_HOOKS.md:** C 0x7ABAC0 is not the invitation's search: it starts a stats read (0x7AB620 /
0x7AB7E0, at most 720 frames). The invitation searches the invited session in C 0xAE5B50 (SessionFinder vf1 0x7BE160 ->
0x7BDD10 -> ordinal 5320 with `hostInfo.sessionID`; the ordinal's name XSessionSearchByID is the import table's). The
invite path's checks (D): 0x5D07C0 needs 5315 to return 0 and `dwTitleID == dword_11C9718->vf2()[0]` (0x43430FA5 is a
**guess** from XLIVE_API, not read from the game); 0x5CC790 takes the notification's param as the user index; 0xB36320
needs that index == `signin->vf12(0)` and neither session already the invited one; the root's per-frame 0xB36BE0 takes
flag 0x20 in any scene but Boot*, Advertise*, SignOut, SaveError and FileError. Creating from the main menu (before
NetworkMode ever ran): the code checks only busy, the team rule and state 0 (D); that it succeeds at run time is a
**guess** until the test PC runs it.

## 2V2: the room pairs the Endless lobby, team formation, the four-slot sides (2026-11-10, static only, nothing run)

Build: **Community Fix v1.1 `SFTK.exe` fc1d9604 (C)** only; the Steam column of `OnlineBuild` is 0 for every 2V2 field.
Database: the private copy `D:\sfxt-re\tmp\ida-online\twov2-fix11.i64` (copied from `fix11.i64`; scripts `q.py`,
`rets.py` and the batches `c*.txt` with their dumps `o*.txt` in `D:\sfxt-re\tmp\ida-online\twov2\`); the stage select's
Hex-Rays is from `lobby\fix_ob.txt` (LOBBY_HOOKS' range dump of the same build). Ver as in "HOOKS" (**D** Hex-Rays,
**A** disassembly, **R** vftable by RTTI name in the database, **X** xref chain); a **guess** is marked so.

| `OnlineBuild` field | C | What | Ver | Excerpt / how |
|---|---|---|---|---|
| `queueFill` | 0xBAD270 | the lobby host's queue fill: ecx = the lobby model's queue (model+0x7F0, `{begin, end}` of 24-byte records), the matchup u32[4] pushed; `retn`, every caller `add esp, 4` | D, A, X | `if (v7[4]) v7 += 6; else { v8 = *v7; v9 = v7[1]; v7 += 6; if (v9 != -1) { ++v5; v10 = v9; v7 += 6; } ++v12; *v13 = v8; v13[1] = v10; }` for the first two units; returns 1 when the matchup changed. Callers: EndlessBattle RootEvent's SessionListener (vftable 0xE104E4) slots 5 0xA9B2E0 (msg 0, a member joined), 6 0xA9C510, 13 0xA9AA10 (msg 7, a requeue), 15 0xA9A960 (msg 9, a team formed), 16 0xA9A880, and 0xA7A6F0 (another root, +0x104); each `mov ecx, [root+360h]; add ecx, 7F0h; push root+0E8h; call; add esp, 4`, then on the host `ADC880(edi = *(root+0x360), &root+0xE8)` = ch05 msg 12 to all (flags 7) |
| (start check) | 0xBAD380 | usercall eax = the matchup: each side has a player, every listed player exists (`session->vf11`) and is Ready (`player->vf7`) | D | called only by the lobby's idle task 0xAAA3F0 on the host, before `ADC880` and the ch06 start |
| `lobbyModel` | 0x42A400 | the lobby model from the event: thiscall LobbyEvent (`add ecx, 8F0h`, a weak_ptr), the out shared_ptr pushed; `retn 4`; the caller releases the out (0x412D90) | A, D | `lea eax, [ebp-1Ch]; push eax; add ecx, 8F0h; call 0x49B1B0` (lock); Form Team calls it with `ecx = listener - 0x84` (0xAA9016) |
| `requeue` | 0xADCB70 | that player to the back of the queue: usercall edi = the model, &id pushed; `retn 4`; sends ch05 msg 7 (0xB59A60) to all (flags 7), handled by 0xADC3D0 (`sub_415560(this+508)`, listener slot 13) | D, A, X | the Ready countdown 0xAA89D7 (`push ebx; mov edi, eax; call`) and the battle's loser 0xA9A85C (`mov edi, [eax+360h]; push esi; call`) |
| `formTeam` | 0xAA8F30 | the lobby menu's Form Team: LobbyEvent IListener (vftable 0xE0F9F8) slot 10, thiscall listener (LobbyEvent+0x84), the partner's id; `retn 4`; returns 1 when sent | D, A, R | refuses unless the asker is in the matchup (+0x8E0) with its side alone, the target is not in it, and the target's record has no partner, is not busy and is in the lobby (`v10[1] != -1 \|\| v10[4] \|\| v10[3] != 1`); then `ADD510(model, &own, &target)` (ch05 msg 8 to the host, flags 0), NOB_0207 (1028) with its handle at +0x2C (LobbyEvent+0xB0), the target at +0x34 (LobbyEvent+0xB8), task 0xAA7FD0 (its cancel) |
| `messageBoxPress` | 0x9DDA90 | a message box button: stdcall(window, button); `retn 8` | D, A | the box's pad poll (MessageBoxWindow vf5 0x9DFBC0, state +0x48 == 3) calls it with 0, 1, 2, 3 for the pad bits 1, 2, 0x40, 0x80: Confirm is 2 (`if (sub_B8EE80(64, -16)) sub_9DDA90(this, 2)`; `push 0; push edi; call` at 0x9DFC0F). The box's pad is +0x5C (0x9E03A0's fourth argument): for -1 (NRC_0105, Battle Log's "save to My Collection?") the poll reads every input device's own state (0xB8EE80 -> 0x7A5AA0) and no pad entry, so an SFXT_PRESS test press reaches it only through this call (`PressAnyPadBox`; dump of the 80751455 F8 run: box state 3, pad -1, input level 0xFFFFFFF0, no lock) |
| `messageBoxVftable` | 0xE1E3F4 | MessageBoxWindow | R | `??_7MessageBoxWindow@SFTK@XG@@6B@`, slot 5 = 0x9DFBC0 |
| `messageBoxDecide` (2V2-FIX) | 0x9DF830 | the box's close once a button decided it: stdcall(window); `retn 4` (A: two `retn 4`) | D, A, X | the button handler (vftable slot 14, 0x9DF930) on the UI's choice (event type 5, the element id at +0xC): `id 7 -> [window+54h] = 0`, any other `-> 1` (0x9DFA5D..0x9DFA80), then `push edx; call 0x9DF830` (0x9DFAA1); slot 16 0x9DFAD0 (the other close) sets +0x54 = 1 and calls it too. In state 3 it starts the close (`+0x48 = 4`); slot 10 0x9DF800 (state 5) copies `+0x50 = +0x54`, the result the waiters read |

**2V2-FIX: NOB_0209's default button is No** (D, fix2v2-fix11.i64, 2026-11-10; the runs of the same day). The box
setup 0x9DFD90 stores 0x9E03A0's third argument (the request's +0x38) at window +0x60, its fourth (+0x3C) at +0x5C and
the type at +0x58; for a type with bit 1 (the Yes/No pair `ID_DLG_ANS_0000`, `ID_DLG_ANS_0001`) 0x9DDB00 focuses the
first for +0x60 == 0 and the second for 1. 0xAACA40 opens NOB_0209 as `9E03A0(2057, name, 1, -1, 1, ...)`: focus on
No, so the pad's Confirm (0x9DDA90 button 2) takes No, +0x54 = 1, and 0xAA9EC0 sends msg 9 with -1 (a refusal); the
asker's slot 15 0xAA9CB0 (`*a2 == -1 -> 0xAA81D0(1)`) opens NOB_0208. Every testpc-4-2v2 run (4 of 4) shows exactly
that: each NOB_0207 on a point, one NOB_0209 and one Confirm on its partner, one NOB_0208 back (73 of each per run).
Most other Yes/No boxes are opened with 1 too (NOB_0204, NRC_0204, NOB_0100 ...; SRG_0102 is type 0x101/0x801 with 0).
The partner now answers as the Yes element does: +0x54 = 0, then 0x9DF830 (`calls::AnswerYes`); 0xAA9EC0 then sends
msg 9 with its own id once the box is gone (window +0x64 its handle, +0x50 != -1). Still a **guess** until the run:
that ANS_0000 is Yes (the element with id 7: the handler's only answer 0).

The request on the asked machine (D): the LobbyEvent SessionListener (vftable 0xE0FA44) slot 14 0xAACA40 `(asker*,
target*)` shows it (the ch05 msg 8 handler 0xADDC20 re-sends the request from the host, flags 6; which notifier calls
slot 14 was not traced, **guess**: the request's arrival): when the local player is the target and LobbyEvent+0xB8 is -1 it sets +0xB8 = the asker, opens `ID_DLG_NOB_0209`
(type 2057 = 0x809, Yes/No with the asker's name), keeps its handle at +0xB0 and runs task 0xAA9EC0, which waits for the
box's result (window +0x50, -1 none): 0 (Yes) answers `ADD480(model, &own, &asker)` (ch05 msg 9 to the host), anything
else `&-1` (a refusal); then +0xB8 = -1. The host's msg 9 handler 0xADDAC0 re-sends it to the others (`ADCA50(..., 0)`,
flags 6) and every machine sets both records' partner (+4), clears the pending (+8), gives both a team number (+0x14,
0xADBE60: the lowest of 0..2 unused) and moves one record beside the other (0x4155D0), then the listener's slot 15
(0xA9A960) runs the queue fill. The asker's answer handler 0xAA81D0 sets +0xB8 = -1 and closes NOB_0207 (accepted) or opens
`ID_DLG_NOB_0208` (258, OK; refused) with its handle at +0xB0. ~~Yes is the box's default button~~: wrong, its default
is No (2V2-FIX below); the partner no longer presses it.

The records (model+0x7F0, 24 bytes; D in 0xBAD270, 0xAA8500, 0xAA8F30, 0xADDAC0, 0xADD970): +0 player id (the id
Session vf11 finds, Player_XLive +4 = its vf0 0x5873C0 `return this + 4`), +4 partner (-1), +8 pending team request
(-1), +0xC phase (0 entering, 1 in the lobby, 2 leaving: 0xADD2E0), +0x10 busy (the fill passes it by), +0x14 team
number (-1). LobbyEvent: +0x84 IListener, +0xB0 the team box's handle, +0xB8 the player of the running request, +0x8E0 the
matchup (the host's, by msg 12), +0x8F0 the model's weak_ptr.

**The four-slot sides** (D, `lobby\fix_ob.txt`): the host's stage select 0xAA5240 walks the matchup side by side
(`v27 = this + 556`, two slots each) and gives each listed player the next Battle::Setting player record (96 bytes,
`*(v37 + v15 + 60) = ...; v15 += 96`); a side with one player skips a record only when its team flag (`v22[1]`, the
SendTeamInfo data at +0x8C4) or the Setting's +0x18 is set (pair play). So 1v1 has records 0 (side 1) and 1 (side 2),
the online battle's two slots the runs saw (bslots 1 and 2), and four humans have 0..3 = side 1 point, partner, side 2
point, partner. ~~side = slot / 2~~ (2V2-FIX, LOBBY_HOOKS §11.1: InitSetting 0xA9A2D0 gives each side one record per id in the matchup, 1 or 2 independently, so a team against a solo has three slots and the solo may be slot 0): `room::Side0Slots` takes side 0's slot count from the battle's matchup (the lobby's +0x8E0, `lobby::BattleMatchup`) and `room::SideOfSlot(slot, side0Slots)` is `slot < side0Slots ? 0 : 1`; three slots with no matchup fail the room's match (`the game's sides are unknown`). That the director's slot i is Setting record i is from BATTLE_INPUT
§1 (the slot count is the Request's player vector) and the 1v1 runs; for four, a **guess** until testpc-4-2v2.

**The queue rule** (U8, D): the fill pairs the first two units; the battle's loser goes to the back (0xA9A790: the side
`!= winner` through `ADCB70`); the Ready countdown (0xAA8810, host) runs only while one matched side is not Ready, a
player outside the matchup waits and no matched record has a request pending, and at 1500 frames requeues the not-Ready
side. The 2V2 override replaces the fill's result on the room's host; nothing else reads the queue order.

## SELECT-SYNC: the select's wait and the crossed TCP dials (2026-11-10, static + run logs, nothing run)

Build: **Community Fix v1.1 `SFTK.exe` fc1d9604 (C)** only. Database: the private copy
`D:\sfxt-re\tmp\ida-online\selsync\selsync-fix11.i64` (from `fix11.i64`; script `dec.py`, dumps `a1..a8.txt`, the +0xD0
writer scans `d0.txt`, `d0b.txt`). Ver as in "HOOKS". No `OnlineBuild` field: the fix is in xlive (LOBBY_HOOKS §12) and
patches no game code; these rows are what it rests on.

| C | What | Ver | Excerpt / how |
|---|---|---|---|
| 0x7C3A30 | CommSystem_XLive vf17, adopt an accepted socket: the peer with that IN_ADDR (`sub_5304E0`) gets vf10(socket) **whatever its state**, else a free peer vf12; returns the peer | D, X (vftable 0xE41410) | `(*(...)(*v6 + 40))(*v6, a2); return *v6;` |
| 0x7C6120 | RemotePeer vf10 (vftable 0xE41224 + 0x28): refuses an accepted socket in state 2 | D, X | `if (!vf2() \|\| vf5() \|\| v3 == 2) return 0;` |
| 0x7C5EE0 | LocalPeer tick: accept, `vf17`, close only on a null peer | D | `if (!(*(dword_11CB7B0 + 68))(&dword_11CB7B0, a3)) xlive_4(a3);` |
| 0x7C6030 | RemotePeer connecting tick: on `XNetGetConnectStatus == 2` and the initiator bit (+0x1FE8 bit 2) dials (vf3) | D | `if (xlive_66(*v1) == 2) { ...; if (!v5) (*(*a1 + 12))(a1); }` |
| 0x7C4FF0 | RemotePeer vf3: create, bind 1000, connect peer:1000, state 2 at once | D | `(v2, 1000, 0); ... (v2, 1000, v4); this[2040] = 2;` |
| 0x7C5D20 | RemotePeer vf13 (connect record): XNetXnAddrToInAddr, XNetConnect, state 1, initiator from rec+0x40 | D | `if (v10[16]) this[2042] \|= 4u;` |
| 0xAB1BC0 | CharaSelectEvent: NOB_0405 after the local picks, then task 0xAB1860 / 0xAB0F90 | D | `sub_4040B0((int)v23, "ID_DLG_NOB_0405", 0xFu);` |
| 0xAB0F90 | CharaSelectEvent task: waits for event +0xD0, then `ADD2E0(3)`, task 0xAB0BA0 | D | `if (this[52]) { ...; sub_ADD2E0(3); ...; sub_429EB0(a2, sub_AB0BA0, 0); }` |
| 0xAB0BA0 | CharaSelectEvent task: holds while a model record's phase (+0xC) is 2 | D | `v6 = *(v3 + 12); if (v6 < 3 && v6 > 1) break;` over `(+2036 - +2032) / 24` |
| 0xAA5A10 | StageSelectEvent: NOB_0405, then task 0xAA5690 | D | `sub_4040B0((int)v26, "ID_DLG_NOB_0405", 0xFu);` |
| 0xAA5690 | StageSelectEvent task: holds while a record's phase is 2..4; then 0xAA5240 (host StartLoad) | D | `if (v6 < 5 && (unsigned int)v6 > 1) return result;` |
| 0xAAF670 / 0xAAFCF0 | NOB_0400/0401/0402 by which slot's state (`event+0x88 -> +0x50 + 4*slot`, 9 decided) lags | D | `v15 = "ID_DLG_NOB_0400"; v16 = "ID_DLG_NOB_0401"; v17 = "ID_DLG_NOB_0402";` |
| 0xADD2E0 | the local player's phase: usercall edi = model, the phase pushed; sets its record +0xC and sends it (0xADCC80) | D | `if (*v5 == *v7) ...; v7[3] = a2; return sub_ADCC80(v5, a2);` |

## COLOURS: the console colour customs (2026-11-21, static, nothing run)

Builds: **Community 13d70093 (the Complete PC Fix v1.1 and v1.2 as unpacked) and fc1d9604 (C)**, the same bytes at
every site below (both exes read directly; the XLLN quick patch's two bytes are elsewhere). Database: the private copy
`F:\sfxt-re\tmp\colours\colours-fix11.i64` (dumps `out\sftk\f_00620b0b.c`, `f_00622c00.c`, `sites.txt`, `pal.txt`);
research `sfxt-colours-2026-11-21`. `OnlineBuild` fields `colourPalette` .. `colourTitleRef`; Steam 0 (its palette
0x62100D and table 0xF44A58 are pattern matches only, and offers 0x0ECF0085-88 have no Steam DLC). Ver as in "HOOKS".

| C | What | Ver | Excerpt / how |
|---|---|---|---|
| 0x620B0B | the Customize palette's builder (cdecl count*, rgba float[64][4], kind int32[64], extra4 float[64][4], extra3 float[64][3]); 64 entries through 0x620A11, of which 10-13, 22-25, 34-37 and 54-57 are all zero; first bytes `55 8B EC 8B 45 08` | D, B | `sub_620A11(0.0, 0.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0);` x16 |
| 0x620A11 | adds one entry: rgba at arg2 + 16i; mode 1 kind 0 + extra4, mode 2 kind 1 + extra3, mode 0 leaves kind -1 | D | `else if ( a5 == 2 ) { *(...)sub_5011D0(dword_FBEA24, ...) = 1;` |
| 0x801281 | the builder's one caller, in 0x801240 (one caller 0x40294F, boot; memset of kind to 0xFF first, then the builder once) | D, B (`E8 85 F8 E1 FF`) | `sub_620B0B(&dword_FC0310, dword_FC0A20, dword_FC0E20, dword_FC0620, &qword_FC0318)` |
| 0xF3EA58 | the DLC colour table: 40 rows {item, colour id, offer low, title 0x43430FA5}, ten packs of four (items 0x70-0x76, 0x7B-0x7D) | B | row 0 `{0x70, 4, 0x0ECF0001, 0x43430FA5}`; row 40 is another table's (`0x12C`) |
| 0x622D5F | imm8 of the fill's loop bound in 0x622C00 (callers 0x7E2E9D, 0x7E4338: the DLC manager's construction) | D, B (`83 BD A0 FE FF FF 28`) | `for ( j = 0; j < 0x28; ++j )` |
| 0x622D7B / 0x622DA8 / 0x622DB4 / 0x622DC9 | imm32s of the rows' colour id (+4), offer (+8), title (+0xC) and item (+0); the only references to the table in the exe | D, B (`66 8B 80` / `8B 88` / `8B 80` / `8B 80` then the address) | `v18 = word_F3EA5C[8 * j]; v9 = dword_F3EA60[4 * j]; ...` |

Ember (ConsoleColours.cxx) copies the 40 rows into its own 56-row table, adds items 0x77 (ids 12-15, offer 0x0ECF0085),
0x78 (24-27, 0x86), 0x79 (36-39, 0x87) and 0x7E (56-59, 0x88), points the four imm32s at it and raises the bound to 56;
it hooks 0x620B0B and fills the 16 blank entries (palette index = colour id - 2) after the game's builder has run. Both
are in at DllMain, before the exe's entry point runs 0x801240 or builds the DLC manager.

## U4: the computer rank (encoding, storage, pre-seed)

All of the following was read in Hex-Rays on Steam (with names) and confirmed on Community.

- **Encoding.** The benchmark result (C **0x7CCDF0**, S 0x7D1A00) maps the measured fps to the rank: ≥ 59 → **1
  "A"**, > 45 → 2 "B", > 30 → 3 "C", > 20 → 4 "D", else 5 "E". **0 means "not benchmarked"**, which brings up the
  `ID_DLG_WARNBENCH2` prompt. The result also calls `$SYSTEM/SystemCRank` and saves.
  ```c
  if ( v2 < 59.0 ) { ... Src = "E"; v3 = 5; ... } else { Src = "A"; v3 = 1; }
  dword_11C1614 = v3;                                   // C 0x7CCDF0
  ```
- **The writer C 0x7ED450 (S 0x7F2650) is `ScreenSettings` apply, not a plain save load.** It takes an
  `OptionPart::ScreenSettings` (vft C 0xE0BC10 / S 0xE10C40) and keeps the rank only if the record's settings hash
  matches the current one:
  ```c
  v3 = a1[9];                                           // record +0x24: settings hash
  if ( v3 && v3 != dword_11C1610 ) a1[8] = 0;           // record +0x20: rank, dropped on a hash change
  dword_11C1614 = a1[8];
  return sub_570820("$SYSTEM/SystemCRank", v5);         // C 0x7ED450
  ```
  - `dword_11C1610` (S 0x11C7810) is the **screen-settings hash**: `sub_56B190` (S 0x56B620), an ELF-style hash of
    the display/graphics settings. `EvaApp::vf9` also sets it (at boot, **guess**).
  - The benchmark-end writers 0x9FBD20/0x9FDBB0 set the rank to **0** and recompute the hash. Judging from their fields (resolution list, refresh), they are display-settings
    applies, so a settings change asks for a new benchmark (**guess** from the code shape).
- **In memory:** `OptionData` (vft C 0xE3D8C8) holds the ScreenSettings at **+0xB4**, so the rank is at
  **OptionData+0xD4** and the hash at **+0xD8**. `OptionData::vf5` (C 0x7ED5A0) is the defaults, with rank 0.
- **In the save stream:** ScreenSettings is the **first record** that `OptionData::vf1` serializes (C 0x7EC4D0).
  `ScreenSettings::vf1` writes `u32, u32, u8, u8, u8, u8, u8, u32 rank, u32 hash`, so inside the OptionData blob the
  rank is the LE u32 at **+0x0D** and the hash at **+0x11**. `ScreenSettings::vf2` (C 0x7ED780) reads it back and
  calls 0x7ED450. Where the OptionData blob sits in the save file (container, header, checksum) is RX3's part.
- **Saving:** `SaveDataControllerImplWin32::vf6` (C 0x7FD7E0, S 0x8029E0) copies **0x11C1614 and 0x11C1610 into the
  ScreenSettings record** at every save. Community's Hex-Rays folds the copy away (similarity 0.75), but its xrefs
  to 0x11C1614 include 0x7FD7E0. The setter C 0x794FD0 is `mov [0x11C1614], eax`.
- **Pre-seed recipe for SC1/RX3.** Write `1` to C 0x11C1614 once the save is loaded, before the Online Battle item.
  The menu check (`NetworkMenuEvent` select 0xAD2010 reads 0x11C1614) then passes. The next save persists the
  value together with the current hash. Writing the save stream directly also works, but only if the stored hash
  equals the machine's current settings hash; otherwise 0x7ED450 zeroes the rank at load.

## How each row was checked

- **bytes:** the Steam window at S, with relocated dwords and rel32 displacements masked
  (`port_addresses.py`'s matcher), must match exactly once in Community `.text`. It grows from 48 to 384 bytes.
- **vftable slot:** when S sits in an RTTI vftable, the same slot of the same class (mangled name + subobject offset,
  read from each PE's own COLs: 3299 Steam, 3292 Community) gives a second answer.
- **rtti:** for a vftable row, Steam's class at S must be Community's class at C. For a C-only row, the class name
  must contain the expected one.
- **hexrays:** both databases decompile the function. The ctree becomes a token stream of statement/expression ops,
  small constants, string literals and member offsets; names, addresses, variables and casts are dropped. The two
  streams must have a SequenceMatcher ratio ≥ 0.85, or ≥ 0.75 inside a function the Fix patched. Twins must be
  settled by a referencing caller. Some rows also need a regex or a global xref in the Community function.
- **global:** the referencing instruction windows in Steam must give one Community dword. The ported Steam users
  must also be among the Community users of C.
- **Status:** OK = every check that applies agrees with the claimed C. CORRECTED = the checks agree on another C.
  PORTED = no C was claimed. MISMATCH = the checks disagree. UNVERIFIED = no check could run.

D offsets read again in Community Hex-Rays (I9): the round reset 0x823040 writes key `a1+36` (0x24), frame/next/
confirmed `+88/+92/+96`, mode/phase `+136/+140` (= 1, 1), and the masks `+76/+80/+84` (0x4C/0x50/0x54). It rewipes the
rings only when `!*(a1+20)` (D+0x14, spectator). The Input::Director ctor 0x824B80 does `malloc(0x20154)` and
stores D at `a1[21]` (+0x54). Init 0x824820 sets `a1[4] = a1[5] = (param[9] == 1)` and the slot count
`(v2[34]-v2[33])/96`. The message handler 0x823600 calls 0x823040 on `"RoundStart"`, `"RoundJump"` and
`"MatchRestart"`.

## Checker run (recorded)

```
python D:\sfxt-re\tools\verify_online_addresses.py run --md D:\sfxt-re\tmp\rx2\table.md
summary: CORRECTED 2, OK 183, PORTED 11            (196 rows, 2026-11-08, ~45 s with both idat dumps)
```

`run` dumps the Steam database, byte-ports every Steam row, dumps the Community database (claimed addresses plus
every port), and prints one line per row. `check` prints the same from existing dumps. A missing database leaves only
the byte and RTTI checks. The two CORRECTED rows are ONLINE_FLOW's variants of XLIVE_API rows, listed separately on
purpose (`of.signin.ref`, `of.notify.vf22`). The XLIVE_API rows themselves are OK.
| Status | Key | Item | S | Claimed C | Verified C | Checks | Hex-Rays (C) |
|---|---|---|---|---|---|---|---|
| OK | `mi.cmp` | multi-instance mutex check (cmp) | 0x56CB04 | 0x56C654 | 0x56C654 | bytes -> none; containing func S 0x56c930 -> none, offset +0x1d4; hexrays holder 0x56c480 0.95, offset equal | `sub_570780("$Windows/ClassName");` |
| OK | `mi.jmp` | multi-instance jump (Steam jne, fc1d jmp built in) | 0x56CB09 | 0x56C659 | 0x56C659 | S bytes 75 (want 75), C bytes eb (want eb); containing func S 0x56c930 -> C none (C func 0x56c480, hexrays 0.95, offset +0x1d9) | `sub_570780("$Windows/ClassName");` |
| OK | `save.push` | save-path XUID `push 1` (imm8) | 0x7FE4F9 | 0x7F92F9 | 0x7F92F9 | S bytes 6a01 (want 6a01), C bytes 6a01 (want 6a01) from address-1; containing func S 0x7fe460 -> C 0x7f9260 (C func 0x7f9260, bytes) | `sub_418CD0(L"STREET FIGHTER X TEKKEN SAVE DATA", 33);` |
| OK | `in.dir.vft` | Battle::Input::Director vftable | 0xE3EFEC | 0xE39FBC | 0xE39FBC | rtti .?AVDirector@Input@Battle@SFTK@XG@@+0x0 -> 0xe39fbc; C class .?AVDirector@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `in.reset` | Input::Detail::Director round reset (stdcall D, key) | 0x828230 | 0x823040 | 0x823040 | bytes -> 0x823040; hexrays 0x823040 0.99; regex \b(?:84/0x54/21)\b at 0x823040 found | `*(_DWORD *)(a1 + 84) = 0;` |
| OK | `in.msg` | Input::Detail::Director message (stdcall D, msg) | 0x8287F0 | 0x823600 | 0x823600 | bytes -> 0x823600; hexrays 0x823600 1.00; regex "RoundStart" at 0x823600 found | `if ( !sub_403EB0(0, a2[5], "RoundStart", 10) )` |
| OK | `in.stream` | Input stream writer | 0x827900 | 0x822710 | 0x822710 | bytes -> 0x822710; hexrays 0x822710 1.00 | `result = *(_DWORD *)(this + 131356);` |
| OK | `rank` | computer rank global | 0x11C7814 | 0x11C1614 | 0x11C1614 | ref windows -> 0x11c1614 x5; xref funcs: 34 Steam, 34 Community, 33 ported pairs agree | `if ( dword_F7E1A0 <= dword_11C1614 )` |
| OK | `spect.fix` | spectator round-2 confirmed-frame fix (jz -> jmp) | 0x82828D | 0x82309D | 0x82309D | S bytes 7405 (want 7405), C bytes eb05 (want eb05); containing func S 0x828230 -> C 0x823040 (C func 0x823040, bytes) | `*(_DWORD *)(a1 + 36) = a2;` |
| OK | `sys.update` | Battle::Detail::System::Update | 0x831140 | 0x82BF50 | 0x82BF50 | bytes -> 0x82bf50; vftable slot -> 0x82bf50; hexrays 0x82bf50 1.00 | `v1 = (_DWORD *)this;` |
| OK | `readpads` | Input::Detail::Director readPads | 0x828520 | 0x823330 | 0x823330 | bytes -> 0x823330; hexrays 0x823330 1.00 | `*(_QWORD *)(this + 44) = 0;` |
| OK | `flowrow` | flow row lookup (sidecar flowRow hook) | 0xBD7500 | 0xBD2900 | 0xBD2900 | bytes -> 0xbd2900; hexrays 0xbd2900 1.00 | `sub_403DC0(a4, 0, 0xFFFFFFFF);` |
| OK | `top.vf47` | MainMenu::MenuWndImplTop vf47 confirm | 0xB382C0 | 0xB33880 | 0xB33880 | bytes -> none; vftable slot -> 0xb33880; hexrays 0xb33880 0.83 | `sub_403C30(v20, "ID_DLG_QUIT");` |
| OK | `top.jt2` | top menu jump table entry 2 (LIVE Battle) | - | 0xB33C14 | 0xB33C14 | dword at C = 0xb339ab (want 0xb339ab) |  |
| OK | `top.case2` | top menu case 2 (LIVE Battle) target | 0xB383F9 | 0xB339AB | 0xB339AB | bytes -> 0xb339ab; containing func S 0xb382c0 -> none, offset +0x139; hexrays holder 0xb33880 0.83, offset +0x12b DIFFERS | `sub_403C30(v20, "ID_DLG_QUIT");` |
| OK | `bi.ddir.vft` | Input::Detail::Director vftable (IMementoable) | 0xE3F034 | 0xE3A004 | 0xE3A004 | rtti .?AVDirector@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a004; C class .?AVDirector@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.sm.vft` | Detail::StateMachine vftable | 0xE3F050 | 0xE3A020 | 0xE3A020 | rtti .?AVStateMachine@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a020; C class .?AVStateMachine@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.mem.vft` | Detail::Director::Memento vftable | 0xE3F060 | 0xE3A030 | 0xE3A030 | rtti .?AVMemento@Director@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a030; C class .?AVMemento@Director@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.offpre.vft` | OfflinePreUpdateState vftable | 0xE3F088 | 0xE3A058 | 0xE3A058 | rtti .?AVOfflinePreUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a058; C class .?AVOfflinePreUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.offpost.vft` | OfflinePostUpdateState vftable | 0xE3F0A0 | 0xE3A070 | 0xE3A070 | rtti .?AVOfflinePostUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a070; C class .?AVOfflinePostUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.offmain.vft` | OfflineMainState vftable | 0xE3F0B8 | 0xE3A088 | 0xE3A088 | rtti .?AVOfflineMainState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a088; C class .?AVOfflineMainState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.onpre.vft` | OnlinePreUpdateState vftable | 0xE3F0D0 | 0xE3A0A0 | 0xE3A0A0 | rtti .?AVOnlinePreUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a0a0; C class .?AVOnlinePreUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.onpost.vft` | OnlinePostUpdateState vftable | 0xE3F0E8 | 0xE3A0B8 | 0xE3A0B8 | rtti .?AVOnlinePostUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a0b8; C class .?AVOnlinePostUpdateState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.born.vft` | OnlineBornState vftable | 0xE3F100 | 0xE3A0D0 | 0xE3A0D0 | rtti .?AVOnlineBornState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a0d0; C class .?AVOnlineBornState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.wait.vft` | OnlineWaitState vftable | 0xE3F118 | 0xE3A0E8 | 0xE3A0E8 | rtti .?AVOnlineWaitState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a0e8; C class .?AVOnlineWaitState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.main.vft` | OnlineMainState vftable | 0xE3F130 | 0xE3A100 | 0xE3A100 | rtti .?AVOnlineMainState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a100; C class .?AVOnlineMainState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.idle.vft` | OnlineIdleState vftable | 0xE3F148 | 0xE3A118 | 0xE3A118 | rtti .?AVOnlineIdleState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a118; C class .?AVOnlineIdleState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.spect.vft` | OnlineSpectateState vftable | 0xE3F160 | 0xE3A130 | 0xE3A130 | rtti .?AVOnlineSpectateState@Detail@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a130; C class .?AVOnlineSpectateState@Detail@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.stream.vft` | Input::Stream vftable | 0xE3F19C | 0xE3A16C | 0xE3A16C | rtti .?AVStream@Input@Battle@SFTK@XG@@+0x0 -> 0xe3a16c; C class .?AVStream@Input@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.system.vft` | Battle::Detail::System vftable | - | 0xE39CEC | 0xE39CEC | C class .?AVSystem@Detail@Battle@SFTK@XG@@+0x0 |  |
| OK | `bi.dir.ctor` | Input::Director ctor (allocates D; D at +0x54) | 0x829D70 | 0x824B80 | 0x824B80 | bytes -> 0x824b80; hexrays 0x824b80 0.99 | `sub_4EA910();` |
| OK | `bi.ddir.ctor` | Detail::Director ctor | 0x827FF0 | 0x822E00 | 0x822E00 | bytes -> 0x822e00; hexrays 0x822e00 1.00 | `*(_DWORD *)a1 = &XG::SFTK::Battle::Input::Detail::Director::'vftable';` |
| OK | `bi.init` | Detail::Director vf3 Init | 0x829A10 | 0x824820 | 0x824820 | bytes -> 0x824820; hexrays 0x824820 1.00 | `sub_4EE8A0(&v17);` |
| OK | `bi.update` | Detail::Director vf8 Update | 0x829790 | 0x8245A0 | 0x8245A0 | bytes -> 0x8245a0; hexrays 0x8245a0 1.00 | `result = sub_4EE8A0(&v6);` |
| OK | `bi.step` | vf9 StepBegin | 0x82A7A0 | 0x8255B0 | 0x8255B0 | bytes -> 0x8255b0; vftable slot -> 0x8255b0; hexrays 0x8255b0 1.00 | `if ( v1 )` |
| OK | `bi.step.w` | StepBegin local write | 0x82A290 | 0x8250A0 | 0x8250A0 | bytes -> 0x8250a0; hexrays 0x8250a0 1.00 | `result = sub_823D30(&v11, this);` |
| OK | `bi.step.o` | StepBegin output pads | 0x827D50 | 0x822B60 | 0x822B60 | bytes -> 0x822b60; hexrays 0x822b60 1.00 | `v2 = *(_DWORD *)(a1 + 40) <= 0;` |
| OK | `bi.end` | vf10 StepEnd | 0x829060 | 0x823E70 | 0x823E70 | bytes -> 0x823e70; vftable slot -> 0x823e70; hexrays 0x823e70 1.00 | `v1 = (_DWORD *)this[21];` |
| OK | `bi.end.i` | StepEnd ++frame | 0x828C10 | 0x823A20 | 0x823A20 | bytes -> 0x823a20; hexrays 0x823a20 1.00 | `result = sub_4EE8A0(&v9);` |
| OK | `bi.vf6` | vf6 record memento | 0x829070 | 0x823E80 | 0x823E80 | bytes -> 0x823e80; vftable slot -> 0x823e80; hexrays 0x823e80 1.00 | `v2 = (_DWORD *)this[21];` |
| OK | `bi.vf6.i` | vf6 record memento (inner) | 0x828D70 | 0x823B80 | 0x823B80 | bytes -> 0x823b80; hexrays 0x823b80 0.69 | `if ( a2[34] != 2 )` |
| OK | `bi.vf7` | vf7 restore memento | 0x827D10 | 0x822B20 | 0x822B20 | bytes -> 0x822b20; vftable slot -> 0x822b20; hexrays 0x822b20 0.96 | `v2 = (int *)this[21];` |
| OK | `bi.msg.thunk` | vf0_o72 message thunk | 0x829040 | 0x823E50 | 0x823E50 | bytes -> 0x823e50; vftable slot -> 0x823e50; hexrays 0x823e50 1.00 | `result = (_DWORD *)this[3];` |
| OK | `bi.onpre.upd` | OnlinePreUpdateState::Update | 0x827430 | 0x822240 | 0x822240 | bytes -> none; vftable slot -> 0x822240; hexrays 0x822240 1.00 | `sub_824D50();` |
| OK | `bi.offpre.upd` | OfflinePreUpdateState::Update | 0x8274D0 | 0x8222E0 | 0x8222E0 | bytes -> 0x8222e0; vftable slot -> 0x8222e0; hexrays 0x8222e0 1.00 | `sub_825250();` |
| OK | `bi.precheck` | pre-update input check (replay, catch-up) | 0x82A440 | 0x825250 | 0x825250 | bytes -> 0x825250; hexrays 0x825250 0.89 | `sub_403C30(v23, "Replay");` |
| OK | `bi.recv` | receive VDP input/ready records | 0x829F40 | 0x824D50 | 0x824D50 | bytes -> 0x824d50; hexrays 0x824d50 1.00 | `if ( this[21] )` |
| OK | `bi.send` | send input record | 0x829240 | 0x824050 | 0x824050 | bytes -> 0x824050; hexrays 0x824050 1.00 | `result = sub_4EEB50(a3);` |
| OK | `bi.ready` | send ready | 0x8295B0 | 0x8243C0 | 0x8243C0 | bytes -> 0x8243c0; hexrays 0x8243c0 1.00 | `result = sub_4EEB50(this);` |
| OK | `bi.mode1` | mode-1 lockstep phase machine | 0x829E50 | 0x824C60 | 0x824C60 | bytes -> 0x824c60; hexrays 0x824c60 1.00 | `while ( 1 )` |
| OK | `bi.mode2` | mode-2 write ahead | 0x829E20 | 0x824C30 | 0x824C30 | bytes -> 0x824c30; hexrays 0x824c30 1.00 | `if ( a1[23] < a1[24] + a1[7] && !a1[8] )` |
| OK | `bi.wlocal` | write local input (+ predict) | 0x827E10 | 0x822C20 | 0x822C20 | bytes -> 0x822c20; hexrays 0x822c20 1.00 | `if ( (int)a1[10] > 0 )` |
| OK | `bi.ringw` | ring write with rollback detection | 0x827A80 | 0x822890 | 0x822890 | bytes -> 0x822890; hexrays 0x822890 1.00 | `if ( !a6 // a4 != a2[9] )` |
| OK | `bi.upsert` | ring upsert | 0x4EDE30 | 0x4EE930 | 0x4EE930 | bytes -> 0x4ee930; hexrays 0x4ee930 1.00 | `v5 = *(_DWORD *)(result + 0x8000);` |
| OK | `bi.allhave` | all slots in mask have (key, frame) | 0x8276E0 | 0x8224F0 | 0x8224F0 | bytes -> 0x8224f0; hexrays 0x8224f0 1.00 | `v5 = *(_DWORD *)(a1 + 40);` |
| OK | `bi.delay` | delay adaptation | 0x827630 | 0x822440 | 0x822440 | bytes -> 0x822440; hexrays 0x822440 1.00 | `v1 = *(float *)(this + 131332);` |
| OK | `bi.ping` | ping sampling | 0x829150 | 0x823F60 | 0x823F60 | bytes -> 0x823f60; hexrays 0x823f60 1.00 | `if ( !(a1[26] % 60) )` |
| OK | `bi.sread` | stream reader (spectator) | 0x827B70 | 0x822980 | 0x822980 | bytes -> 0x822980; hexrays 0x822980 1.00 | `if ( result && *(_DWORD *)(result + 12) )` |
| OK | `bi.born` | Born Update | 0x8272A0 | 0x8220B0 | 0x8220B0 | bytes -> 0x8220b0; vftable slot -> 0x8220b0; hexrays 0x8220b0 1.00 | `v1 = (volatile signed __int32 *)a1[3];` |
| OK | `bi.wait` | Wait Update | 0x827180 | 0x821F90 | 0x821F90 | bytes -> 0x821f90; vftable slot -> 0x821f90; hexrays 0x821f90 1.00 | `result = (v1 & a1[a1[9] + 37]) == v1;` |
| OK | `bi.main` | Main Update (120 rule) | 0x827130 | 0x821F40 | 0x821F40 | bytes -> 0x821f40; vftable slot -> 0x821f40; hexrays 0x821f40 1.00 | `result = sub_8224F0(a2[19], a2[9], a2[22], 0);` |
| OK | `bi.idle` | Idle Update | 0x826EF0 | 0x821D00 | 0x821D00 | bytes -> 0x821d00; vftable slot -> 0x821d00; hexrays 0x821d00 1.00 | `*(_DWORD *)(a1 + 131336) = 0;` |
| OK | `bi.spect` | Spectate Update | 0x8270F0 | 0x821F00 | 0x821F00 | bytes -> 0x821f00; vftable slot -> 0x821f00; hexrays 0x821f00 1.00 | `sub_822980(a1);` |
| OK | `bi.wait.e` | Wait Enter (sends ready) | 0x827410 | 0x822220 | 0x822220 | bytes -> 0x822220; vftable slot -> 0x822220; hexrays 0x822220 1.00 | `return sub_8243C0(-1);` |
| OK | `bi.main.e` | Main Enter (resets counter) | 0x826DD0 | 0x821BE0 | 0x821BE0 | bytes -> 0x821be0; vftable slot -> 0x821be0; hexrays 0x821be0 1.00 | `this[2] = -1;` |
| OK | `bi.rounds` | rounds played (ring key) | 0xBB3F70 | 0xBAF340 | 0xBAF340 | bytes -> 0xbaf340; hexrays 0xbaf340 1.00 | `sub_480EA0();` |
| OK | `bi.dirs.vf8` | directors' vf8 loop | 0xB61AB0 | 0xB5CE90 | 0xB5CE90 | bytes -> 0xb5ce90; hexrays 0xb5ce90 1.00 | `v1 = *(_DWORD **)(a1 + 36);` |
| OK | `bi.flow` | flow scene update | 0x8327A0 | 0x82D5B0 | 0x82D5B0 | bytes -> 0x82d5b0; hexrays 0x82d5b0 0.79 | `if ( v2 )` |
| OK | `bi.br.ev` | BriefingRoom BattleEvent vf8_o16 | 0xAD2190 | 0xACDA10 | 0xACDA10 | bytes -> 0xacda10; vftable slot -> 0xacda10; hexrays 0xacda10 1.00 | `if ( !*(_DWORD *)(this + 144) )` |
| OK | `bi.eb.ev` | EndlessBattle BattleEvent vf8_o16 | 0xAA44E0 | 0xA9FD50 | 0xA9FD50 | bytes -> 0xa9fd50; vftable slot -> 0xa9fd50; hexrays 0xa9fd50 1.00 | `(*(void (__thiscall **)(_DWORD))(**(_DWORD **)(this + 152) + 12))(*(_DWORD *)(this + 152));` |
| OK | `bi.vs.ev` | Versus BattleEvent vf8_o16 | 0x9ABD10 | 0x9A7460 | 0x9A7460 | bytes -> 0x9a7460; vftable slot -> 0x9a7460; hexrays 0x9a7460 1.00 | `result = (_DWORD *)(*(int (__thiscall **)(int))(*(_DWORD *)(this - 16) + 40))(this - 16);` |
| OK | `x.boot` | network boot XNetStartup/XWSAStartup/XOnlineStartup | 0xBE35D0 | 0xBDE9C0 | 0xBDE9C0 | bytes -> 0xbde9c0; hexrays 0xbde9c0 1.00 | `result = xlive_51(&v6);` |
| OK | `x.init` | XLiveInitializeEx + listener #1 | 0x56C7D0 | 0x56C340 | 0x56C340 | bytes -> 0x56c340; hexrays 0x56c340 0.96 | `result = sub_57C680();` |
| OK | `x.notify` | XNotifyGetNext loop | 0x5CCB80 | 0x5CC9D0 | 0x5CC9D0 | bytes -> 0x5cc9d0; hexrays 0x5cc9d0 1.00 | `if ( result )` |
| OK | `x.notify.h` | notify handler vf22 | 0x5CC940 | 0x5CC790 | 0x5CC790 | bytes -> 0x5cc790; vftable slot -> 0x5cc790; hexrays 0x5cc790 0.99 | `if ( a2 > 0x11 )` |
| OK | `x.signin.poll` | sign-in poll (vf5) | 0x5CE250 | 0x5CE010 | 0x5CE010 | bytes -> 0x5ce010; vftable slot -> 0x5ce010; hexrays 0x5ce010 1.00 | `result = (*(int (__fastcall **)(_DWORD *))(*this + 72))(this);` |
| OK | `x.signin.ref` | sign-in refresh | 0x5CE870 | 0x5CE630 | 0x5CE630 | bytes -> 0x5ce630; hexrays 0x5ce630 1.00 | `v4 = *(int (__thiscall **)(int))(*(_DWORD *)dword_11C9710 + 68);` |
| OK | `x.signin.priv` | privilege (vf16) | 0x5CE660 | 0x5CE420 | 0x5CE420 | bytes -> 0x5ce420; vftable slot -> 0x5ce420; hexrays 0x5ce420 1.00 | `if ( a2 == 5 )` |
| CORRECTED | `of.signin.ref` | sign-in refresh | 0x5CE870 | 0x5CE620 | **0x5CE630** | bytes -> 0x5ce630; hexrays 0x5ce620 0.01; hexrays 0x5ce630 1.00 | `v4 = *(int (__thiscall **)(int))(*(_DWORD *)dword_11C9710 + 68);` |
| CORRECTED | `of.notify.vf22` | CsSystemImplXenon::vf22 (invite delivery) | 0x5CC940 | 0x5CC920 | **0x5CC790** | bytes -> 0x5cc790; vftable slot -> 0x5cc790; C 0x5cc920 is inside 0x5cc790, not a function start; hexrays 0x5cc920 0.99; hexrays 0x5cc790 0.99 | `if ( a2 > 0x11 )` |
| OK | `x.presence` | presence contexts | 0x804F60 | 0x7FFD60 | 0x7FFD60 | bytes -> 0x7ffd60; hexrays 0x7ffd60 1.00 | `if ( (dword_132B784 & 1) == 0 )` |
| OK | `x.savepath` | save-path XUID function | 0x7FE460 | 0x7F9260 | 0x7F9260 | bytes -> 0x7f9260; hexrays 0x7f9260 0.97 | `sub_418CD0(L"STREET FIGHTER X TEKKEN SAVE DATA", 33);` |
| OK | `x.invite` | invite info (XInviteGetAcceptedInfo) | 0x5D0CA0 | 0x5D07C0 | 0x5D07C0 | bytes -> 0x5d07c0; hexrays 0x5d07c0 1.00 | `v2 = xlive_5315(a2, v9);` |
| OK | `x.region` | region (profile 0x10040005) | 0x7A8F50 | 0x7A86E0 | 0x7A86E0 | bytes -> 0x7a86e0; hexrays 0x7a86e0 1.00 | `result = (*(int (__thiscall **)(int, _DWORD))(*(_DWORD *)dword_11C9720 + 32))(dword_11C9720, 0);` |
| OK | `x.version` | version string | 0x7AC420 | 0x7ABBB0 | 0x7ABBB0 | bytes -> 0x7abbb0; hexrays 0x7abbb0 0.99 | `strncpy(Destination, "12:20:00_patch_01.07", 0x15u);` |
| OK | `x.flags.game` | session flags Game vf10 | 0x7B67A0 | 0x7B5F30 | 0x7B5F30 | bytes -> 0x7b5f30; vftable slot -> 0x7b5f30; hexrays 0x7b5f30 1.00 | `if ( a2 )` |
| OK | `x.flags.partner` | session flags Partner vf10 | 0x7B6770 | 0x7B5F00 | 0x7B5F00 | bytes -> 0x7b5f00; vftable slot -> 0x7b5f00; hexrays 0x7b5f00 1.00 | `return (a1 != 0) / 0x2A;` |
| OK | `x.hostctx` | host contexts + create ("SESSION CREATE") | 0x7B17A0 | 0x7B0F30 | 0x7B0F30 | bytes -> 0x7b0f30; hexrays 0x7b0f30 1.00 | `(*(void (__thiscall **)(int, _DWORD *, const char *))(*(_DWORD *)v65 + 28))(v65, v62, "SESSION CREATE");` |
| OK | `x.create.join` | XSessionCreate (join form) | 0x7B8A60 | 0x7B81F0 | 0x7B81F0 | bytes -> 0x7b81f0; hexrays 0x7b81f0 1.00 | `if ( (int (*(__thiscall *)(char *))())*this == sub_7B76B0 )` |
| OK | `x.create.host` | XSessionCreate (host form) | 0x7B8B20 | 0x7B82B0 | 0x7B82B0 | bytes -> 0x7b82b0; hexrays 0x7b82b0 1.00 | `if ( (int (*(__thiscall *)(char *))())*this == sub_7B76B0 )` |
| OK | `x.joinlocal` | XSessionJoinLocal | 0x7B7A10 | 0x7B71A0 | 0x7B71A0 | bytes -> 0x7b71a0; hexrays 0x7b71a0 1.00 | `if ( this[7] == -1 )` |
| OK | `x.joinremote` | XSessionJoinRemote | 0x7B7840 | 0x7B6FD0 | 0x7B6FD0 | bytes -> 0x7b6fd0; hexrays 0x7b6fd0 1.00 | `if ( this[7] == -1 )` |
| OK | `x.leavelocal1` | XSessionLeaveLocal #1 | 0x7B7910 | 0x7B70A0 | 0x7B70A0 | bytes -> 0x7b70a0; hexrays 0x7b70a0 1.00 | `if ( a2[6] != -1 )` |
| OK | `x.leavelocal2` | XSessionLeaveLocal #2 | 0x7B7990 | 0x7B7120 | 0x7B7120 | bytes -> 0x7b7120; hexrays 0x7b7120 1.00 | `if ( this[7] != -1 )` |
| OK | `x.leaveremote` | XSessionLeaveRemote | 0x7B77A0 | 0x7B6F30 | 0x7B6F30 | bytes -> none; hexrays 0x7b6f30 1.00 | `if ( this[7] == -1 )` |
| OK | `x.modify` | XSessionModify | 0x7B7CD0 | 0x7B7460 | 0x7B7460 | bytes -> 0x7b7460; hexrays 0x7b7460 1.00 | `if ( *(_DWORD *)(this + 28) == -1 )` |
| OK | `x.start` | XSessionStart | 0x7B7EA0 | 0x7B7630 | 0x7B7630 | bytes -> 0x7b7630; hexrays 0x7b7630 1.00 | `if ( *(_DWORD *)(this + 28) == -1 )` |
| OK | `x.end` | XSessionEnd | 0x7B7E20 | 0x7B75B0 | 0x7B75B0 | bytes -> 0x7b75b0; hexrays 0x7b75b0 1.00 | `if ( *(_DWORD *)(this + 28) == -1 )` |
| OK | `x.delete` | XSessionDelete | 0x7B7D70 | 0x7B7500 | 0x7B7500 | bytes -> 0x7b7500; hexrays 0x7b7500 1.00 | `if ( *(_DWORD *)(this + 28) == -1 )` |
| OK | `x.migrate` | XSessionMigrateHost | 0x7B7C10 | 0x7B73A0 | 0x7B73A0 | bytes -> 0x7b73a0; hexrays 0x7b73a0 1.00 | `if ( *(_DWORD *)(this + 28) == -1 )` |
| OK | `x.arbitration` | XSessionArbitrationRegister | 0x7B7B50 | 0x7B72E0 | 0x7B72E0 | bytes -> 0x7b72e0; hexrays 0x7b72e0 0.99 | `if ( v3 == -1 )` |
| OK | `x.ovpoll` | overlapped poll state | 0x7B7F20 | 0x7B76B0 | 0x7B76B0 | bytes -> 0x7b76b0; hexrays 0x7b76b0 1.00 | `if ( !*((_DWORD *)this + 27) // (result = (int (*)())*((_DWORD *)this + 28), result != (int (*)())997) )` |
| OK | `x.createdone` | create done | 0x7B1310 | 0x7B0AA0 | 0x7B0AA0 | bytes -> 0x7b0aa0; hexrays 0x7b0aa0 1.00 | `v3 = sub_776020();` |
| OK | `x.joinsteps` | join steps | 0x7B3320 | 0x7B2AB0 | 0x7B2AB0 | bytes -> 0x7b2ab0; hexrays 0x7b2ab0 1.00 | `strcpy(v13, "0.0.0.0");` |
| OK | `x.startsteps` | start steps | 0x7B23C0 | 0x7B1B50 | 0x7B1B50 | bytes -> 0x7b1b50; hexrays 0x7b1b50 1.00 | `v3 = sub_776020();` |
| OK | `x.migsteps` | migrate steps | 0x7B4BB0 | 0x7B4340 | 0x7B4340 | bytes -> 0x7b4340; hexrays 0x7b4340 1.00 | `v3 = sub_776020();` |
| OK | `x.teardown` | teardown | 0x7B5250 | 0x7B49E0 | 0x7B49E0 | bytes -> 0x7b49e0; hexrays 0x7b49e0 0.96 | `strcpy(v51, "0.0.0.0");` |
| OK | `x.qos.open` | QoS listen (open) | 0x7AFE00 | 0x7AF590 | 0x7AF590 | bytes -> 0x7af590; vftable slot -> 0x7af590; hexrays 0x7af590 1.00 | `result = (*(int (__thiscall **)(_DWORD *))(*a1 + 36))(a1);` |
| OK | `x.qos.data` | QoS listen (data) | 0x7B10C0 | 0x7B0850 | 0x7B0850 | bytes -> 0x7b0850; hexrays 0x7b0850 1.00 | `sub_7AFF40();` |
| OK | `x.searchex` | XSessionSearchEx ("ROOM SEARCH") | 0x7BE6D0 | 0x7BDE70 | 0x7BDE70 | bytes -> 0x7bde70; hexrays 0x7bde70 1.00 | `(*(void (__thiscall **)(int, int, const char *))(*(_DWORD *)v19 + 28))(v19, a1 + 116, "ROOM SEARCH");` |
| OK | `x.searchid` | XSessionSearchByID | 0x7BE570 | 0x7BDD10 | 0x7BDD10 | bytes -> 0x7bdd10; hexrays 0x7bdd10 0.99 | `(*(void (__thiscall **)(int, int, const char *))(*(_DWORD *)v11 + 28))(v11, a2 + 116, "ROOM SEARCH");` |
| OK | `x.searchdone` | search done | 0x7BE3A0 | 0x7BDB40 | 0x7BDB40 | bytes -> 0x7bdb40; hexrays 0x7bdb40 1.00 | `v3 = sub_776020();` |
| OK | `x.qoslookup` | XNetQosLookup | 0x7BE170 | 0x7BD910 | 0x7BD910 | bytes -> 0x7bd910; hexrays 0x7bd910 0.99 | `v3 = (this[3] - this[2]) >> 2;` |
| OK | `x.qosread` | QoS read | 0x7BDF50 | 0x7BD6F0 | 0x7BD6F0 | bytes -> 0x7bd6f0; hexrays 0x7bd6f0 1.00 | `result = sub_776020();` |
| OK | `x.osn.start` | OnlineStateNotifier start | 0x7A8B30 | 0x7A82C0 | 0x7A82C0 | bytes -> 0x7a82c0; vftable slot -> 0x7a82c0; hexrays 0x7a82c0 1.00 | `if ( *((_DWORD *)this + 6) )` |
| OK | `x.osn.tick` | OnlineStateNotifier tick | 0x7A8A80 | 0x7A8210 | 0x7A8210 | bytes -> 0x7a8210; vftable slot -> 0x7a8210; hexrays 0x7a8210 1.00 | `sub_AF6630();` |
| OK | `x.xnaddr` | local XNADDR | 0x7C5AB0 | 0x7C5270 | 0x7C5270 | bytes -> 0x7c5270; vftable slot -> 0x7c5270; hexrays 0x7c5270 1.00 | `strcpy(v4, "0.0.0.0");` |
| OK | `x.rconnect` | remote connect | 0x7C6560 | 0x7C5D20 | 0x7C5D20 | bytes -> 0x7c5d20; vftable slot -> 0x7c5d20; hexrays 0x7c5d20 1.00 | `if ( !a2 )` |
| OK | `x.raccept` | remote accept | 0x7C6A40 | 0x7C6200 | 0x7C6200 | bytes -> 0x7c6200; vftable slot -> 0x7c6200; hexrays 0x7c6200 1.00 | `strcpy(v18, "0.0.0.0");` |
| OK | `x.cwait` | connect wait | 0x7C6870 | 0x7C6030 | 0x7C6030 | bytes -> 0x7c6030; vftable slot -> 0x7c6030; hexrays 0x7c6030 1.00 | `v1 = (_DWORD *)(*(int (__thiscall **)(_DWORD *))(*a1 + 28))(a1);` |
| OK | `x.pol.vdp` | socket policy VDP create | 0xAFD640 | 0xAF8F70 | 0xAF8F70 | bytes -> 0xaf8f70; vftable slot -> 0xaf8f70; hexrays 0xaf8f70 1.00 | `result = xlive_3(2, 2, 254);` |
| OK | `x.pol.tcp` | socket policy TCP create | 0xAFD7F0 | 0xAF9120 | 0xAF9120 | bytes -> 0xaf9120; vftable slot -> 0xaf9120; hexrays 0xaf9120 1.00 | `result = xlive_3(2, 1, 6);` |
| OK | `x.pol.udp` | socket policy UDP create | 0xAFD880 | 0xAF91B0 | 0xAF91B0 | bytes -> 0xaf91b0; vftable slot -> 0xaf91b0; hexrays 0xaf91b0 1.00 | `result = xlive_3(2, 2, 17);` |
| OK | `x.sel.r` | socket select read | 0x7C74F0 | 0x7C6CB0 | 0x7C6CB0 | bytes -> 0x7c6cb0; vftable slot -> 0x7c6cb0; hexrays 0x7c6cb0 1.00 | `result = (*(int (__thiscall **)(_DWORD *))(*this + 56))(this);` |
| OK | `x.sel.w` | socket select write | 0x7C75C0 | 0x7C6D80 | 0x7C6D80 | bytes -> 0x7c6d80; vftable slot -> 0x7c6d80; hexrays 0x7c6d80 1.00 | `result = (*(int (__thiscall **)(_DWORD *))(*this + 56))(this);` |
| OK | `x.xhv` | XHV create | 0x7A7840 | 0x7A6FD0 | 0x7A6FD0 | bytes -> 0x7a6fd0; hexrays 0x7a6fd0 1.00 | `if ( *(_DWORD *)(a1 + 4) )` |
| OK | `x.storage` | storage download result | 0x7ACA70 | 0x7AC200 | 0x7AC200 | bytes -> 0x7ac200; hexrays 0x7ac200 1.00 | `result = sub_53E520(v6);` |
| OK | `x.rankest` | rank estimate | 0x7B0D40 | 0x7B04D0 | 0x7B04D0 | bytes -> 0x7b04d0; hexrays 0x7b04d0 1.00 | `v3 = sub_776020();` |
| OK | `x.writestats` | XSessionWriteStats | 0x7AD630 | 0x7ACDC0 | 0x7ACDC0 | bytes -> 0x7acdc0; hexrays 0x7acdc0 1.00 | `v4 = (_DWORD *)result;` |
| PORTED | `x.lobbyentry` | search result -> lobby entry | 0xB49790 | - | **0xB44BE0** | bytes -> 0xb44be0; hexrays 0xb44be0 1.00 | `memcpy_0(a1 + 35, a2, 0x3Cu);` |
| OK | `of.nm.vf1` | NetworkMode::RootEvent::vf1_o16 (state names) | 0xAD5140 | 0xAD09C0 | 0xAD09C0 | bytes -> 0xad09c0; vftable slot -> 0xad09c0; hexrays 0xad09c0 0.94; regex "OB_EndlessBattle" at 0xad09c0 found | `sub_4040B0((int)v3, "OB_EndlessBattle", 0x10u);` |
| OK | `of.nm.vf5` | NetworkMode::RootEvent::vf5_o16 (entry name) | - | 0xAD0550 | 0xAD0550 | regex "NM_EndlessBattle" at 0xad0550 found | `result = sub_403EB0(0, *(_DWORD *)(v11 + 16), "NM_EndlessBattle", 16);` |
| OK | `of.top.vft` | MainMenu::MenuWndImplTop vftable | 0xE214CC | 0xE1C494 | 0xE1C494 | rtti .?AVMenuWndImplTop@MainMenu@SFTK@XG@@+0x0 -> 0xe1c494; C class .?AVMenuWndImplTop@MainMenu@SFTK@XG@@+0x0 |  |
| OK | `of.top.task` | case-2 task | 0xB37930 | 0xB32EF0 | 0xB32EF0 | bytes -> none; hexrays 0xb32ef0 0.96 | `sub_4040B0((int)v21, "ID_DLG_NET_0203", 0xFu);` |
| OK | `of.top.transit` | signed in -> Transit Network | 0xB37460 | 0xB32A20 | 0xB32A20 | bytes -> 0xb32a20; hexrays 0xb32a20 0.95 | `sub_4040B0((int)v22, "ID_DLG_WARNBENCH", 0x10u);` |
| PORTED | `of.top.task2` | case-2 task step 2 (signin vf10) | 0xB37890 | - | **0xB32E50** | bytes -> 0xb32770,0xb32e50; hexrays 0xb32770 0.97; hexrays 0xb32e50 0.97; called by 0xb32ef0: 0xb32e50 | `if ( (*(int (__thiscall **)(int, _DWORD))(*(_DWORD *)dword_11C9720 + 40))(dword_11C9720, 0) )` |
| OK | `of.nme.vft` | NetworkMenuEvent vftable | - | 0xE0C82C | 0xE0C82C | C class .?AVNetworkMenuEvent@NetworkMode@SFTK@XG@@+0x0 |  |
| OK | `of.nme.sel` | NetworkMenuEvent IListener vf1_o132 select | 0xAD6790 | 0xAD2010 | 0xAD2010 | bytes -> 0xad2010; vftable slot -> 0xad2010; hexrays 0xad2010 1.00 | `sub_4040B0((int)v23, "OnlineBattle", 0xCu);` |
| OK | `of.rank.set` | computer-rank setter (mov [rank], eax) | - | 0x794FD0 | 0x794FD0 | regex dword_11C1614 =  at 0x794fd0 found | `dword_11C1614 = result;` |
| OK | `of.rank.w` | computer-rank writer (save-data load?) | 0x7F2650 | 0x7ED450 | 0x7ED450 | bytes -> 0x7ed450; hexrays 0x7ed450 1.00; regex dword_11C1614 at 0x7ed450 found | `dword_11C1614 = a1[8];` |
| OK | `rank.hash` | screen-settings hash global (rank is dropped when it differs) | 0x11C7810 | 0x11C1610 | 0x11C1610 | ref windows -> 0x11c1610 x5; xref funcs: 7 Steam, 7 Community, 7 ported pairs agree | `return dword_11C1610;` |
| OK | `rank.ss.vft` | OptionPart::ScreenSettings vftable | 0xE10C40 | 0xE0BC10 | 0xE0BC10 | rtti .?AUScreenSettings@OptionPart@SFTK@XG@@+0x0 -> 0xe0bc10; C class .?AUScreenSettings@OptionPart@SFTK@XG@@+0x0 |  |
| OK | `rank.ss.ser` | ScreenSettings::vf1 serialize (rank = 8th field) | 0x7F19E0 | 0x7EC7E0 | 0x7EC7E0 | bytes -> 0x7ec7e0; vftable slot -> 0x7ec7e0; hexrays 0x7ec7e0 1.00 | `v3 = *(_DWORD *)(this + 4);` |
| OK | `rank.ss.de` | ScreenSettings::vf2 deserialize, then apply | 0x7F2980 | 0x7ED780 | 0x7ED780 | bytes -> 0x7ed780; vftable slot -> 0x7ed780; hexrays 0x7ed780 1.00 | `v3 = (int *)a2[2];` |
| OK | `rank.od.vft` | OptionData vftable | 0xE428F8 | 0xE3D8C8 | 0xE3D8C8 | rtti .?AVOptionData@SFTK@XG@@+0x0 -> 0xe3d8c8; C class .?AVOptionData@SFTK@XG@@+0x0 |  |
| OK | `rank.od.def` | OptionData::vf5 defaults (rank 0) | 0x7F27A0 | 0x7ED5A0 | 0x7ED5A0 | bytes -> 0x7ed5a0; vftable slot -> 0x7ed5a0; hexrays 0x7ed5a0 0.87 | `sub_7ED450(this + 45);` |
| OK | `rank.save` | SaveDataControllerImplWin32::vf6 save (stores rank + hash) | 0x8029E0 | 0x7FD7E0 | 0x7FD7E0 | bytes -> 0x7fd7e0; vftable slot -> 0x7fd7e0; hexrays 0x7fd7e0 0.75; references 0x11c1614: yes | `sub_7F9260();` |
| PORTED | `rank.bench` | benchmark result: fps -> rank 1..5 (A..E) | 0x7D1A00 | - | **0x7CCDF0** | bytes -> 0x7ccdf0; hexrays 0x7ccdf0 0.96 | `Src = "E";` |
| PORTED | `rank.hashfn` | screen-settings hash | 0x56B620 | - | **0x56B190** | bytes -> 0x56b190; hexrays 0x56b190 1.00 | `v1 = *(_BYTE *)(a1 + 16);` |
| PORTED | `of.rank.b1` | benchmark end writer #1 | 0xA00480 | - | **0x9FBD20** | bytes -> 0x9fbd20; hexrays 0x9fbd20 1.00 | `v3 = *(_DWORD *)(this + 556);` |
| PORTED | `of.rank.b2` | benchmark end writer #2 | 0xA02310 | - | **0x9FDBB0** | bytes -> 0x9fdbb0; hexrays 0x9fdbb0 0.98 | `sub_4040B0((int)v29, "ID_DLG_GFXERROR", 0xFu);` |
| PORTED | `of.obm.vf24` | OnlineBattleMenu::MainMenuWndImpl::vf24 | 0xB40BF0 | - | **0xB3C040** | bytes -> 0xb3c040; vftable slot -> 0xb3c040; hexrays 0xb3c040 0.96 | `v14 = "ID_OBM_0000";` |
| OK | `of.me.vft` | OnlineBattle::MenuEvent vftable +0 | 0xE164A4 | 0xE1147C | 0xE1147C | rtti .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x0 -> 0xe1147c; C class .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x0 |  |
| OK | `of.me.il` | OnlineBattle::MenuEvent IListener +0x84 | 0xE1659C | 0xE11574 | 0xE11574 | rtti .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x84 -> 0xe11574; C class .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x84 |  |
| OK | `of.me.10` | OnlineBattle::MenuEvent +0x10 | - | 0xE11540 | 0xE11540 | C class .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x10 |  |
| OK | `of.me.88` | OnlineBattle::MenuEvent +0x88 | - | 0xE115BC | 0xE115BC | C class .?AVMenuEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x88 |  |
| OK | `of.me.ctor` | OnlineBattle::MenuEvent ctor | 0xA88BE0 | 0xA84450 | 0xA84450 | bytes -> 0xa84450; hexrays 0xa84450 0.97 | `sub_4040B0((int)v32, "ID_DLG_NOB_0008", 0xFu);` |
| OK | `of.il1` | IListener vf1 main item chosen | 0xA8A160 | 0xA859D0 | 0xA859D0 | bytes -> 0xa859d0; vftable slot -> 0xa859d0; hexrays 0xa859d0 1.00 | `sub_403C30(v22, "ID_DLG_WARNBENCH2");` |
| OK | `of.il3` | IListener vf3 Search Endless | 0xA89F10 | 0xA85780 | 0xA85780 | bytes -> 0xa85780; vftable slot -> 0xa85780; hexrays 0xa85780 1.00 | `v3 = sub_4089B0();` |
| OK | `of.il4` | IListener vf4 Create Endless | 0xA8AC60 | 0xA864D0 | 0xA864D0 | bytes -> 0xa864d0; vftable slot -> 0xa864d0; hexrays 0xa864d0 1.00 | `v2 = sub_4089B0();` |
| OK | `of.il5` | IListener vf5 Search Scramble | 0xA89CC0 | 0xA85530 | 0xA85530 | bytes -> 0xa85530; vftable slot -> 0xa85530; hexrays 0xa85530 1.00 | `v3 = sub_4089B0();` |
| OK | `of.il6` | IListener vf6 Create Scramble | 0xA8A960 | 0xA861D0 | 0xA861D0 | bytes -> 0xa861d0; vftable slot -> 0xa861d0; hexrays 0xa861d0 1.00 | `v2 = sub_4089B0();` |
| OK | `of.il7` | IListener vf7 Ranked search | 0xA891B0 | 0xA84A20 | 0xA84A20 | bytes -> 0xa84a20; vftable slot -> 0xa84a20; hexrays 0xa84a20 1.00 | `v3 = sub_AF6960();` |
| OK | `of.il8` | IListener vf8 Partner | 0xA89140 | 0xA849B0 | 0xA849B0 | bytes -> 0xa849b0; vftable slot -> 0xa849b0; hexrays 0xa849b0 1.00 | `v2 = sub_AF6960();` |
| OK | `of.il10` | IListener vf10 join search result i | 0xA88590 | 0xA83E00 | 0xA83E00 | bytes -> 0xa83e00; vftable slot -> 0xa83e00; hexrays 0xa83e00 0.77 | `v3 = sub_AF6960();` |
| OK | `of.search` | search with criteria | 0xA89860 | 0xA850D0 | 0xA850D0 | bytes -> 0xa850d0; hexrays 0xa850d0 1.00 | `sub_A82650(a1, (_DWORD *)(a2 + 188));` |
| OK | `of.create` | create with criteria | 0xA8A8E0 | 0xA86150 | 0xA86150 | bytes -> 0xa86150; hexrays 0xa86150 1.00 | `sub_A827E0(a4, a2, (_DWORD *)(a3 + 188), a1);` |
| OK | `of.ranked` | ranked quick match | 0xA88F90 | 0xA84800 | 0xA84800 | bytes -> 0xa84800; hexrays 0xa84800 0.99 | `v2 = *(_DWORD *)(a1 + 380);` |
| PORTED | `of.partner` | partner search/match | 0xA88E50 | - | **0xA846C0** | bytes -> 0xa846c0; hexrays 0xa846c0 1.00 | `v1 = *(_DWORD *)(a1 + 380);` |
| OK | `of.join` | join result | 0xA881F0 | 0xA83A60 | 0xA83A60 | bytes -> 0xa83a60; hexrays 0xa83a60 0.98 | `sub_A82500();` |
| OK | `of.join2` | join result step 2 | 0xA86C90 | 0xA82500 | 0xA82500 | bytes -> none; hexrays 0xa82500 0.94; called by 0xa83a60: 0xa82500 | `sub_4040B0((int)v19, "ID_DLG_NOB_0004", 0xFu);` |
| OK | `of.createpop` | Create (popup ID_DLG_NET_0300) | 0xA86F70 | 0xA827E0 | 0xA827E0 | bytes -> 0xa827e0; hexrays 0xa827e0 0.96 | `sub_4040B0((int)v21, "ID_DLG_NET_0300", 0xFu);` |
| PORTED | `of.createstate` | create per-frame state | 0xA86A90 | - | **0xA82300** | bytes -> 0xa82300; hexrays 0xa82300 1.00 | `if ( v2 > 0 )` |
| OK | `of.searchpop` | Search (popup ID_DLG_NET_0301) | 0xA86DE0 | 0xA82650 | 0xA82650 | bytes -> 0xa82650; hexrays 0xa82650 0.96 | `sub_4040B0((int)v22, "ID_DLG_NET_0301", 0xFu);` |
| OK | `of.searchtask` | search task (-1/1/2) | 0xA8A720 | 0xA85F90 | 0xA85F90 | bytes -> 0xa85f90; hexrays 0xa85f90 0.93 | `if ( result )` |
| OK | `of.research` | re-search | 0xA897E0 | 0xA85050 | 0xA85050 | bytes -> none; hexrays 0xa85050 1.00; called by 0xa85f90: 0xa85050 | `sub_A82650(a1 + 74, a1 + 47);` |
| OK | `of.poll` | MenuEvent poll (Transit by session) | 0xA88900 | 0xA84170 | 0xA84170 | bytes -> 0xa84170; hexrays 0xa84170 0.94 | `sub_4040B0((int)v21, "JumbleBattle", 0xCu);` |
| OK | `of.lobby.vft` | OnlineBattle::LobbyEvent vftable | - | 0xE0F904 | 0xE0F904 | C class .?AVLobbyEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x0 |  |
| OK | `of.lobby.il` | LobbyEvent IListener +0x84 | - | 0xE0F9F8 | 0xE0F9F8 | C class .?AVLobbyEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x84 |  |
| OK | `of.lobby.sl` | LobbyEvent SessionListener | - | 0xE0FA44 | 0xE0FA44 | C class .?AVSessionListener@LobbyEvent@OnlineBattle@NetworkMode@SFTK@XG@@+0x0 |  |
| PORTED | `of.lobby.vf24` | Lobby::MainMenuWndImpl::vf24 | 0xAC18E0 | - | **0xABD160** | bytes -> none; vftable slot -> 0xabd160; hexrays 0xabd160 0.98 | `sub_4040B0((int)v15, "ID_NWB_LMN_0100", 0xFu);` |
| OK | `of.sess.vft` | Session_XLive vftable | - | 0xE42294 | 0xE42294 | C class .?AVSession_XLive@NetSys@SFTK@XG@@+0x0 |  |
| OK | `of.sess.26` | Session_XLive vf26 Ready | 0x7C04C0 | 0x7BFC60 | 0x7BFC60 | bytes -> 0x7bfc60; vftable slot -> 0x7bfc60; hexrays 0x7bfc60 1.00 | `v2 = *(int (__thiscall **)(_DWORD *))(*this + 48);` |
| OK | `of.sess.27` | Session_XLive vf27 Not ready | 0x7C0320 | 0x7BFAC0 | 0x7BFAC0 | bytes -> 0x7bfac0; vftable slot -> 0x7bfac0; hexrays 0x7bfac0 1.00 | `v2 = *(int (__thiscall **)(_DWORD *))(*this + 48);` |
| OK | `of.sess.29` | Session_XLive vf29 kind 8 on | 0x7C0170 | 0x7BF910 | 0x7BF910 | bytes -> 0x7bf910; vftable slot -> 0x7bf910; hexrays 0x7bf910 1.00 | `v2 = *(int (__thiscall **)(_DWORD *))(*this + 48);` |
| OK | `of.sess.30` | Session_XLive vf30 kind 8 off | 0x7BFFD0 | 0x7BF770 | 0x7BF770 | bytes -> 0x7bf770; vftable slot -> 0x7bf770; hexrays 0x7bf770 1.00 | `v2 = *(int (__thiscall **)(_DWORD *))(*this + 48);` |
| OK | `of.sess.32` | Session_XLive vf32 ReturnToLobby | 0x7BFEE0 | 0x7BF680 | 0x7BF680 | bytes -> 0x7bf680; vftable slot -> 0x7bf680; hexrays 0x7bf680 1.00 | `result = (*(int (__thiscall **)(_DWORD *))(*this + 36))(this);` |
| OK | `of.sess.34` | Session_XLive vf34 START PROC | 0x7B3070 | 0x7B2800 | 0x7B2800 | bytes -> 0x7b2800; vftable slot -> 0x7b2800; hexrays 0x7b2800 1.00 | `(*(void (__thiscall **)(int, _DWORD *, const char *))(*(_DWORD *)v5 + 28))(v5, this + 681, "START PROC");` |
| OK | `of.sess.35` | Session_XLive vf35 STATS UPLOAD | 0x7B5E50 | 0x7B55E0 | 0x7B55E0 | bytes -> 0x7b55e0; vftable slot -> 0x7b55e0; hexrays 0x7b55e0 1.00 | `(*(void (__thiscall **)(int, _DWORD **, const char *))(*(_DWORD *)v6 + 28))(v6, this + 684, "STATS UPLOAD");` |
| OK | `of.sess.36` | Session_XLive vf36 END PROC | 0x7B2050 | 0x7B17E0 | 0x7B17E0 | bytes -> 0x7b17e0; vftable slot -> 0x7b17e0; hexrays 0x7b17e0 1.00 | `"END PROC");` |
| OK | `of.ss.get` | SessionSystem_XLive getter | 0xAFB030 | 0xAF6960 | 0xAF6960 | bytes -> 0xaf6960; hexrays 0xaf6960 0.96 | `if ( (dword_132FFF0 & 1) == 0 )` |
| OK | `of.signin.g` | sign-in manager global | 0x11CF928 | 0x11C9720 | 0x11C9720 | ref windows -> 0x11c9720 x5; xref funcs: 106 Steam, 110 Community, 98 ported pairs agree | `v3 = *(_DWORD *)dword_11C9720;` |
| OK | `of.player` | local player entity (name on the wire) | 0x7B9B10 | 0x7B92A0 | 0x7B92A0 | bytes -> 0x7b92a0; hexrays 0x7b92a0 1.00 | `(*(void (__thiscall **)(int, int, const char *))(*(_DWORD *)v11 + 28))(v11, a1 + 112, "PARTNER_UPDATE");` |
| OK | `of.padupd` | PadUpdate | 0x7A67F0 | 0x7A5F80 | 0x7A5F80 | bytes -> 0x7a5f80; hexrays 0x7a5f80 1.00 | `if ( a1[59] )` |
| PORTED | `of.invite.app` | ProdGameRoot App_InviteAccepted | 0xB3AED0 | - | **0xB36320** | bytes -> 0xb36320; C func holding 0xb36547 = 0xb36320; hexrays 0xb36320 0.99 | `sub_403C30(v22, "Invitation");` |
| OK | `of.invite.pick` | Invitation target pick | 0xAE9750 | 0xAE4FD0 | 0xAE4FD0 | bytes -> 0xae4fd0; hexrays 0xae4fd0 0.99 | `sub_4040B0((int)v10, "MainMenuBackToTop", 0x11u);` |

