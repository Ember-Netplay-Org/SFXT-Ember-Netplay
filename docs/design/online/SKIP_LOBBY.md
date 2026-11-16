# Skip the built-in lobby's UI: room → character select, lobby functionality kept

Status: design exploration, 2026-11-16 (owner's question, clarified: skip the built-in lobby's **UI** so the
room goes straight to the game's character select — **keep the lobby's functionality**, do not replace it).
Not scheduled; the "later" arc named in ROOM_CONNECT_UX.md and PIVOT_SF4_STYLE.md. No code yet.

## 1. The principle: skip the screen, keep the machinery

The game's Endless lobby is two things:

- **Functionality** (keep all of it): the shared XSession, the matchup (who plays whom, a 16-byte value the
  host writes, C 0xBAD270), per-player readiness (PlayerStateChange ch01 04/05), the start (`XSessionStart`,
  the countdown C 0xBAD380), and handing each matched player a `Battle::Setting` in matchup order (C 0xAA5240)
  that becomes the director's slot order. This is correct, proven netcode; we do not touch it.
- **UI** (skip it): the plate screen, the queue display, the Ready prompt the player presses, the countdown the
  player watches. The player should never see or operate any of it.

This is **the same thing the curtain already does**, carried one step further. Today (HOOKS + 2V2) the room
already drives the lobby's own functions without showing them: it writes the room's matchup into the lobby's
matchup, presses Ready through the session's vf26, and lets the lobby's countdown start the battle and transit
to select. The lobby screen is hidden under Ember's board. So we are not proposing to replace the lobby — we
are finishing the job of hiding it: the room drives the lobby's functionality to completion and the player sees
the room board, then character select, and never the lobby screen or its ready/countdown.

Everything in the earlier draft about *injecting our own matchup at select entry* or *bypassing the lobby
session* is dropped. That would replace the lobby's functionality (the forced-Versus path, which desynced,
SFXT_ONLINE.md "Why"). We keep the functionality.

## 2. What "skip the UI" concretely means

The room already supplies and forces the lobby's inputs. The remaining UI to suppress:

1. **The player-pressed Ready.** Already driven by the room for e2e (`SFXT_ROOM_AUTO_READY`) and by the board's
   Ready in the shell. "Skip the UI" means the lobby's own Ready plate is never the thing the player touches —
   the room board's Ready is, and it drives the session vf26 underneath (ROOM-BATTLE). This already holds; the
   improvement is making it the *only* path (no lobby-menu Ready fallback showing).
2. **The countdown / queue screen.** The lobby's plate UI and countdown timer are drawn by the game's Flash
   (`lobby_plate.m4s`, `lobby_menu.m4s`) on the lobby screen, which the curtain already covers. "Skip the UI"
   means the room fires the lobby's start the instant its matchup is set and its machines are present and ready,
   so no countdown is ever waited on or shown — the lobby transits `EB_Lobby → EB_CharaSelect` immediately. The
   transit is the lobby's own; we only make it fire now instead of after the on-screen countdown.
3. **The transit into the lobby.** HOOKS already enters the lobby by a direct row launch with no menu. Nothing
   to change; the player never sees the entry either.

Net: the player's path becomes room board → character select, with the lobby running its full session underneath
and never drawing. No new matchup source, no new Setting builder, no new session — the lobby's, as today.

## 3. The one real change, and its RE question

Everything above except one piece already exists (HOOKS, 2V2, ROOM-BATTLE, the curtain). The one new piece:

> **Fire the lobby's `EB_Lobby → CharaSelect` start without waiting on its on-screen Ready countdown**, as soon
> as the room's matchup is set and every matched machine is present and room-ready.

The lobby's countdown (0xBAD380) does two things on firing: the transit, and the setup the transit needs
(the host's `XSessionStart` / StartLoad, C 0x7B25F0). We must trigger **the whole start path**, not just the
transit — i.e. call what the countdown calls, the HOOKS way (direct session/root calls), rather than press the
plate. If we only forced the transit and skipped the `XSessionStart`, select/stage could read an unstarted
session and desync. So the change is "run the lobby's start now, from code," keeping the lobby's start
functionality intact — a direct call to the countdown's own start, not a reimplementation.

**RE needed (the experiment, §5):** confirm the countdown's start is a callable unit (the `XSessionStart` +
transit that 0xBAD380 performs) that the host can invoke early with the matchup set, and that it leaves the
`Battle::Setting` records (0xAA5240) byte-identical to a normal countdown start on every machine.

## 4. Multiple matches in a room — keeping the lobby, not dropping it

The owner's end goal ("multiple matches in a room") does **not** require replacing the lobby session. One
battle System runs per process, so "multiple matches" means disjoint machine sets playing at once across the
room — M1+M2 in match 1 while M3+M4 play match 2 — each machine in exactly one battle, each process one System.

The open question is whether the game's **one Endless lobby session per room** can start two matchups at once,
or whether the second disjoint pair needs its own lobby session. Two sub-options, both keeping lobby
functionality:

- **One session, sequential starts the room schedules fast**: the lobby table starts match 1, and when a second
  disjoint pair is ready the room starts them too through the same session's start, if the session allows two
  live matchups. RE: does the lobby/session machinery tolerate a second matchup+start while the first's battle
  runs (the matchup is one 16-byte value; a second match would need a second slot the game may not have).
- **A lobby session per concurrent match**: each disjoint pair gets its own Endless session (the game supports
  multiple sessions; Partner mode already runs a second XSession, ONLINE_FLOW §4). The room is the scheduler
  that stands up N sessions, each pairing its two machines, each running the lobby's start to select. This keeps
  every bit of lobby functionality and just runs it N times. More RE, but it is the clean path to true
  concurrent matches and still never replaces the lobby's logic.

Which of the two is settled by RE after §3 lands; §3 (skip the one lobby's UI) is the prerequisite for both.

## 5. First experiment (when scheduled, package SKIP-LOBBY-UI)

On a paired Endless lobby (the room already gets there, HOOKS), invoke the lobby's own start early — the
`XSessionStart` + `EB_Lobby → CharaSelect` transit the countdown (0xBAD380) runs — with the room's matchup set
and **without** the on-screen Ready countdown, on two PCs. Pass if: both machines reach select, the
`Battle::Setting` records (0xAA5240) are byte-identical to a normal countdown start, and the match plays to
result with no DESYNC. This proves we are driving the lobby's functionality, not bypassing it. Fail → the
countdown does more setup than the start+transit; replicate that too (still the lobby's calls, from code).

Only after this: the multiple-matches RE (§4), which decides one-session vs session-per-match.

## 6. Why not now

The beta's job is crashlogs from the working path (room → lobby → match). This change is inside the match-setup
path, so it needs its own lab and two-PC desync proof before it ships, even though it only moves *when* the
lobby's start fires. Scheduled after the beta's field data as **package SKIP-LOBBY-UI** (BUILD_PLAN, after the
SFXT-SHELL package). It does not block or change the current beta.
