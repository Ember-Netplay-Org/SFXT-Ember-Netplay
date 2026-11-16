# Room connection UX: Ember connects the room, the game plays the match

Status: design and gap list, 2026-11-15 (owner's ask: the clearest way to present the Ember
room connection, with everything after it on the game's own online functionality). Describes
the journey as built at 1.0.0-beta.11, names its gaps, and records why the match runs on the
game's online mode and not on a forced Versus (SF4 Ember's way).

## 1. The principle: one job each

Ember's UI does exactly what GFWL's matchmaking would have done, and nothing the game
already does:

- **Ember's screens**: finding people. Create a room, join by code, browse public rooms;
  who is in, their ping and game-data fingerprint; the input delay choice; Ready; the
  winner-stays line or the 2v2 table. This is connection and room state: things the game
  has no screen for, because GFWL's servers used to hold them.
- **The game's screens**: playing. The Endless lobby, team forming, character and stage
  select, the versus screen, the battle, the result and the rematch queue. The game builds
  all of it from session data both peers exchange, which is what keeps the two machines
  agreeing (see §4).

The seam between the two is the native invite: once a guest is seated in the Ember room and
the host's lobby is open, Ember's xlive.dll posts the room host's session as a GFWL invite
(`EmberNet_AcceptRoomInvite`, BUILD_PLAN I6; `XN_LIVE_INVITE_ACCEPTED` + `XInviteGetAcceptedInfo`,
XLIVE_API §9.1), and the game's own invite handler joins the lobby with no menu walked. The
host enters by the direct create and launch (BUILD_PLAN "HOOKS"). FLOW's menu walk is the
fallback only.

## 2. The journey as built (Beta 11), step by step

1. **Start.** The launcher (or the drop-in `SFTK.exe`, PORTABLE.md) starts the game; fast
   boot lands on the main menu.
2. **Entry.** The main menu's online item opens Ember's Online play screen when this machine
   has no seat (D15, `OnlineItemGoesNative`); F10 toggles the screens anywhere. First run
   shows the Welcome steps (name, speech).
3. **Online play.** Three verbs, SF4 Ember's shell in SFxT red (EMBER-UI): **Create** (code
   on the board, optionally public), **Join** (type or paste; the last room prefilled,
   SETTINGS), **Public rooms** (list with quick join).
4. **Seated.** The room board shows the table, the members, their ping and fingerprint, the
   delay row. The host's game opens its Endless lobby by direct calls; guests take the
   invite; Ember's screens stay up as a curtain while that happens, so the player never
   sees the game's menus flicker past.
5. **Ready.** The player presses Ready on the room board. The room pairs the lobby's
   matchup (1v1 line or the 2v2 teams, package 2V2), presses the game's lobby Ready
   underneath (session vf26), and the game takes over: its own character select (each
   player their own side, BETA6), stage, versus screen, battle on GGPO, result.
6. **Back.** The result returns to the room board (`roomlink::Report`); the line rotates;
   the next Ready starts the next match.

What the player does by hand: open the screens, Create or Join (one code), pick characters,
press Ready. Everything else is automatic.

## 3. The UX gaps, in order of hurt

1. **No way in from outside the game.** A code received in Discord means: start the
   launcher, wait for the game to boot, open Online play, open Join, paste. Fix, in two
   steps: (a) the launcher takes `--join <code>` and the sidecar opens Join with it
   prefilled once the room screens can open (one new env var, e.g. `SFXT_JOIN`, carried
   like `SFXT_ROOM`); (b) later, an `sfxt-ember:` URL handler registered by the installer
   so the code is one click (Wave 6 INV's natural home).
2. **The first start blocks rooms with little warning.** Until the game's save exists,
   Create/Join wait with a message (SETTINGS "no save yet"), but only once the player is
   already in the room screens. The launcher should say it before the game starts
   (BUILD_PLAN "FIRST-START", still listed as to-do for the launcher).
3. **A blocked bridge looks like a dead button.** When Defender has eaten `sfxt-bridge.exe`
   (Beta 11 notes), Create and Join fail with whatever the spawn error was. The room
   screen should recognise "the bridge did not start" and say the Defender/exclusion fix
   on screen, not only in the README.
4. **Ready lives in two places and only one is real.** The game's lobby also draws a Ready
   prompt; Ember presses it for the player. The curtain hides most of it, but on the lobby
   screen both are visible. The board's hint bar should say "Ready starts the match" and
   the game lobby's own prompt is dead weight — hide or caption it when the room drives
   the lobby.
5. **Spectating is real but invisible.** Non-fighters watch the match live (GGPO
   spectators), but the board only shows "watching" — Ember's watch picture is not wired
   (EMBER-UI "Not yet"). Wire it, or at least show "watching match 3: A vs B".
6. **No chat.** Members can only talk outside the game. EMBER-UI lists it as not built;
   the room lines (I12) can carry it when it is.
7. **Docs described the previous UI.** PLAYER_README's PLAY section described the Beta-1
   room (team picking in the room, "Paste code and join") — fixed 2026-11-15. The WIKI
   package (with SHOTS, so the guide regenerates and cannot go stale) remains the real fix.

Not UX gaps, but adjacent and open: HOOKS and 2V2 are static-analysis-only in places
(BUILD_PLAN "Not run"), the 2v2 far-player slowdown (known limit since Beta 1), U12 (what
2v2 does when one of four drops), and the one open determinism item
(ROLLBACK_STABILITY.md's projectile frame-ahead).

## 4. Why the game's online mode, and not a forced Versus (the SF4 Ember way)

**What SF4 Ember does.** SF4 Ember never touches SF4's native online. Its room picks the
teams, then both machines start the game's *offline* Versus mode locally and GGPO carries
the pad inputs: `fVsPreBattle::GoToVersus` presses the main menu's own jump to Versus and
replaces the next event with "VersusFromChr" (`ember/src/sf4e/sf4e__GameEvents.cxx:443`).
That works for SF4 because Ember owns the whole match setup: both machines build identical
battles from the same room snapshot, and SF4's offline Versus is a closed, deterministic
loop once the inputs agree.

**SFxT tried the same and it failed.** The forced-Versus design (`SFXT_ROOM.md`, packages
GGPO-V) needed a workaround for every native behaviour — copying the `Battle::Setting`,
blocking Rematch and Start, a room line beside the game's own lobby — and still desynced
across machines with identical inputs (a projectile 2 frames off, not reproducible on one
PC): the local Versus battle is not built from data the two machines exchange, so any
machine-local difference in setup state becomes a desync GGPO cannot repair
(`SFXT_ONLINE.md` "Why"). The owner's pivot is recorded in `PIVOT_SF4_STYLE.md`
(2026-11-08/09): the GGPO-V package was dropped, `fix/CLEAN` not merged.

**What the native online mode gives for free.** The game's own online flow builds the match
from the session both peers share: lobby, briefing, select, versus, result, rematch, the
Endless winner-stays queue, Form Team (real 2v2), spectators and host migration all exist
as `NetworkMode::OnlineBattle` screens and `NetSys` logic (SFXT_ONLINE.md's RTTI table).
Ember only has to answer the LIVE calls underneath (xlive.dll over the bridge) and swap the
battle's lockstep input exchange for GGPO (director override, BUILD_PLAN I9). Rollback is
always on; a battle whose session cannot open is cancelled, never played on the game's own
delay netcode (ROLLBACK-ONLY).

**So "like SF4 Ember" means the look, not the shell and not the mechanism** (owner,
2026-11-15). The V2 kit in SFxT red stays; the screens are SFxT's own, designed around the
built-in online mode (§5). The two games end up mirror images: SF4 Ember fakes a match
setup because its online is dead weight; SFxT Ember revives the online because its match
setup is only correct when the game exchanges it itself — and each needs an interface
shaped like its own mechanism.

**What is left of the Versus era.** The forced-room code paths (`ui::RoomScreen`, Match.cxx
forcing hooks, the bridge's `!pair` legacy protocol, ports 7000/7001) are still in the tree;
package R5 (BUILD_PLAN Wave 6) retires them. Until R5 lands, they are dead UI that a reader
of the code can mistake for the live path — this file and the SFXT_ROOM.md banner are the
signposts.

Next arc (owner, 2026-11-16): skip the built-in lobby's **UI** (not its functionality) so the room's paired
machines go straight to the game's character select — the lobby still runs its session, matchup, start and
Setting underneath, the player just never sees its screen or countdown. Toward the room as a scheduler for
multiple simultaneous matches. Design: `SKIP_LOBBY.md` (not scheduled; after the beta's field data).

## 5. The custom SFxT interface (owner, 2026-11-15; package SFXT-SHELL)

### 5.1 Why not SF4 Ember's shell

EMBER-UI reused SF4 Ember's whole `ApplicationShell` with rows hidden (`HiddenRows`),
preferences pruned (`Ported`) and SFxT's one room mapped onto SF4's multi-table view model
(`ember::SnapshotOf`, `src/sfxt/ui/EmberOnline.hxx`). That shipped fast, but the shell is
built around SF4 Ember's mechanism — an arcade floor of eight 1v1 tables whose matches
start instantly in-process, fighter select inside the room, Ember ID and tournament
bindings — and the seams show:

- Beta 11's fix list was this mismatch: Y on an empty arcade cabinet opening another
  table's options, a member row that is a dead end, Welcome steps that SFxT has no use for.
- SFxT's flow has states the shell has no concept of, so they are bolted on from outside:
  the sidecar pushes free-text status and problem lines (`Online::SetStatus`), the lobby
  wait names members in a note, and the curtain lives outside the shell entirely. A member
  of an SFxT room is always *somewhere in the game's own flow* (joining the lobby, in
  select, fighting, watching) and the board cannot say where.
- The shell needs a local, unpushed submodule commit (`sfxt-v2-ui`: hiddenRows, tableTeams,
  partners) just to be bendable. A custom interface needs only the kit from `sfxt-v2`.

### 5.2 What is kept and what is custom

Kept, from the submodule as-is (the **look**): the V2 kit — `v2::*`, `Theme.*`, panels,
buttons, tags, the hint bar, fonts, toasts, the on-screen keyboard, `MenuNavigation`,
`ControllerNavigation`, `v2::SetPalette` (red) — and SF4 Ember's settings *panels* where
they are kit-level and portable (display name, input delay, controller prompts, layouts,
speech; the pad-capture rows stay out). `ember-settings.json` and its helpers (SETTINGS)
are unchanged.

Custom (the **interface**): every screen, drawn from SFxT's own state (`room::State` +
`native::Inputs` + the sidecar's flow facts) with **no view-model translation**: no
`ApplicationShell`, no `sf4e::room::Snapshot`, no `SnapshotOf`/`PresenceOf`/`TableRules`/
`Ported`/`HiddenRows`, no arcade floor, no Ember ID, no tournament types.

### 5.3 The screens

1. **Online play** (entry; the main menu's online item and F10 land here). Rows: Create,
   Join, Public rooms, Settings. A facts pane: player name, version, relay/region, delay
   chip. One screen — SFxT has no Home beyond it.
2. **Create.** Exactly the rules the native mode takes, nothing it does not: Mode (1v1
   with a line / 2v2 teams), Rotation (winner stays / loser stays / both rotate), Rounds
   and Timer (written into the Endless session criteria, as SFXT_TEST_ROUNDS maps them, so
   the game itself enforces them), Visibility (private / public with a name). No table
   count, no fighter select, no tournament rows.
3. **Join.** One code box (V2 keyboard), the last room prefilled, a live connect line
   (finding the host → connected over relay → direct) and errors in plain words: the
   bridge did not start (with the Defender fix), unknown code, version mismatch
   ("the host runs room version N, this game M: update both").
4. **Public rooms.** Cards: name, players n/max, mode, ping. Quick join. The list is the
   bridge's own (`!public` / `sfxt-rooms`); no trusted-service or identity machinery.
5. **Room board** — the centerpiece, one table shaped like the native flow:
   - A member row per seat: name, ping, delay, fingerprint state, and a **stage chip**
     that tracks the game's own flow for that member — *joining lobby → in lobby → in
     select → fighting → watching → result* — fed by this machine's flow rows and the
     others' `lobby here`/`room` lines. This is the board's answer to "why hasn't the
     match started": the player sees who everyone is waiting for, by name and stage,
     instead of a free-text status line.
   - The line (1v1): the queue in order, "you play next / you are 3rd". 2v2: two team
     slots, with the partner pairing's progress (Form Team asked / answered / formed).
   - The current match strip: who fights whom, round score, "watching live" on
     spectating machines.
   - **Ready** as the one primary action. The hint bar says what Ready does ("Ready —
     the match starts when everyone in it is ready"); the game lobby's own Ready prompt
     is pressed underneath and never shown as the player's job.
   - **Copy code** right under Ready (2026-11-16: it was missing from the first board): the
     short code to the clipboard, or **Copy ticket** while the code service has not answered
     yet; the hint bar confirms the copy. Sharing the room is the host's first act, so it
     sits beside the primary action, not in a panel.
   - Host extras: table options (the Create rules again), list publicly, close room.
   - Blockers as designed banners, not improvised text: no save yet (finish the game's
     first start), build expired, a member on different game data (named file), the
     bridge gone.
6. **The handoff is a board state, not a separate curtain hack.** While HOOKS/FLOW takes
   machines into the game's lobby, the board stays up and the stage chips move; one
   banner line says "Entering the game's online lobby…". When the match starts *for this
   player*, Ember's UI closes and the game's own select/versus/battle screens are the
   interface from there. When the result returns, the board is back with the line rotated.
7. **Settings.** The kept kit panels under one SFxT settings screen.

### 5.4 Migration

Build the screens in the lab first (`SfxtUiLab` keeps its state list and `--shot`/`--walk`,
so the two interfaces are comparable shot for shot), swap `RoomOverlay::DrawNative` behind
`SFXT_SHELL=sfxt|sf4` during bring-up, then remove the glue (`EmberOnline`'s mapping layer)
and the `sfxt-v2-ui` shell commit, pinning the submodule back to the plain kit. **Nothing
below the presentation changes**: I12 room lines, I6 EmberNet, I8, the netcode side's four
obligations in EMBER-UI (the pump, TakeMatch, the curtain call, SetPick) and the room model
stay as they are. Details and files: BUILD_PLAN "SFXT-SHELL".
