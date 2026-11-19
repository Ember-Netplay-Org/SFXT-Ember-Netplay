# SFxT room: pick in the room, play the match

**Superseded (2026-11-08, owner; banner added 2026-11-15).** This is the forced-local-Versus
design: the room picked the teams and Ember started a local Versus match with them on every PC.
It was built, desynced across machines with identical inputs, and needed a workaround for every
native behaviour; `SFXT_ONLINE.md` replaced it with the game's native online flow, and
`online/PIVOT_SF4_STYLE.md` records the decision. Kept as history: the fingerprint idea,
winner-stays line and bridge star live on in the native design (BUILD_PLAN I12). The remaining
forced-Versus code is removed by package R5 (BUILD_PLAN Wave 6).

Status: design, 2026-10-23. Nothing below is implemented or tested in the game.
RE references: `D:\sfxt-re\docs\FINDINGS.md`, section "Match setup".

## Goal

Least friction: nobody matches in-game settings by hand. Players join a room,
sit in a seat (P1..P4), pick their team and customisation while they wait,
press Ready, and the match starts on every PC with exactly those picks.
Only 1v1 plays at first; the data carries four seats so 2v2 and 4-player
modes do not need a format change.

## Reuse from Ember

| Part | Source | Use |
|---|---|---|
| V2 kit: palette, panels, buttons, tags, hint bar, fonts, controller navigation | `fraccie/v2-arcade`: `src/ui/V2.*`, `Theme.*`, `fonts/`, `ControllerNavigation`, `MenuNavigation`, `Win32Input` | as is |
| Seat cards | `RoomCards.*` | adapt to 4 seats |
| UI lab skeleton (Win32 window + own D3D9 device + screenshot) | `src/ui/lab/UiLab.cxx` | copy, fake SFxT room |
| Pick-in-room, apply-at-start model | SF4: `DrawNetworkCharaConfig` -> Ready carries picks -> `GoToVersus` skips select -> `SetSides` writes picks | same flow, SFxT structs |
| Room model, Iroh rooms, session server | `src/session` | later (phase 2); its seats are 2 per table and the server/client pull in SF4 structs |

Branch: replay the two `sfxt/main` commits onto `fraccie/v2-arcade` so the
sidecar can link the V2 kit instead of copying it.

## Phase 1 room (host-authoritative, over the existing bridge)

The host's sidecar owns the room. Peers talk over the same Iroh connection the
GGPO traffic already uses: `sfxt-bridge` adds one reliable QUIC stream of
newline-delimited JSON next to the unreliable GGPO datagrams. One ticket
joins the room and the match; no second connection.

Messages (all carry a protocol version):

| Message | From | Content |
|---|---|---|
| `hello` | joiner | name, fingerprint, sidecar version |
| `room` | host | full snapshot: seats[4] {member, pick, ready}, rules, stage, phase |
| `sit` / `stand` | any | seat index |
| `pick` | any | own seat's pick (clears own ready) |
| `ready` | any | ready on/off |
| `start` | host | final snapshot + RNG seed + match id; sent when every occupied seat is ready |
| `result` | host | after the match: winner, back to the room |

Phase 2 swaps this for Ember's `RoomModel`/`IrohRoom` (public rooms,
spectators, queue) once SFxT has a pick struct; the snapshot is shaped like
`room::Snapshot` so the move is mechanical.

## Winner stays (room protocol 2, as built)

The table above was the plan; what runs is text lines (`Room.cxx` lists them).
A room holds four members: the host and up to three guests. The bridge is a
star: each guest connects to the host only (ALPN `sfxt/ggpo/1`), the host's
bridge numbers its guests 1..3 and passes room lines by id (`@<id> <line>`).

- **The line.** Members wait in order of arrival. The first two play: the
  front one on P1, the next on P2, each with the team picked in the room. Their
  match starts when both are ready. The others wait, and may change their team.
- **Winner stays.** At the result screen the winner goes back to the front of
  the line (and P1), the loser to the back. The winner is the team with more
  rounds won (the time state's team result counters, +0x50). An unknown result
  keeps P1 in front. The host keeps carrying the finished pair's GGPO until both
  have reached the result screen (15 s at most), so the slower one gets there;
  the next match waits for that.
- **GGPO.** `!pair a b` tells the host's bridge which two members' datagrams to
  carry: the host's own game and a guest, or two guests, relayed through the
  host. Every member's game always talks to its bridge on loopback, so a match
  between two guests needs nothing more than the pairing.
- **Leaving.** A member who leaves mid-match ends it (abandoned) and the other
  player stays in front. The host leaving closes the room for everyone.
- **Public list.** The room stays listed while a seat is open (`players/4`).

## Compatibility fingerprint

A peer may only sit in a playing seat when its fingerprint equals the host's:

- game code build: the sidecar's build table entry (Steam / SteamStub removed /
  Community). Builds of the same 2013-04-05 code are compatible with each
  other; the entry records that. Since beta 13 the voice lines run in the sim
  on a build whose online row has the voice columns (Community only so far), so
  the fingerprint ends `;sim=voices` or `;sim=stock` and Steam / Community
  cross-play is refused until Steam has the columns.
- voice language (`;voice=jpn` / `;voice=other`, as the game reads
  `language.cfg` and its registry key): it changes the voice lines and their
  lengths, which are part of the sim.
- SHA-256 of gameplay data: `patch\CMN\boot\game\const.lua`, `const00.lua`,
  `arcade_const.lua` (canonical: Fix v1.1 costume-fix) and the other gameplay
  files once identified.
- DLLs loaded in the process that are not on a known list (for example a
  `scripts\*.asi` plugin): listed, and a mismatch is shown.
- sidecar protocol version.

The room refuses the seat instead of letting the match start and desync. The
native room (the default) compares the whole fingerprint as one hash
(`RoomVersion()`, `"<protocol>-<fnv32>"`), so it can only say that it differs:
"other version" in the room list, "different game data" on the board. The
specific reasons ("Different Ember version", "Different game build (Steam /
Community)", "Different voice language (Japanese or not)", "different game data:
const.lua") come from `Mismatch()` and appear only in the legacy room
(`SFXT_NATIVE_ONLINE=0`).

## Pick

Per seat, written by its owner:

```
team[2]   { chara code (game table string), costume, colour, gems[5] (u16, -1 empty) }
```

Customisation block (40 bytes at character entry +0x28) stays default in
phase 1. The character list comes from the game's own table (0x1346F70) at
startup, so the room only offers characters, costumes and colours that the
canonical data enables; the UI lab uses a dumped copy of that list.

## Starting the match in the game

From the RE (static, untested), in `VersusMode`:

1. Players are in the room; the sidecar enters Versus mode (phase 1: the
   player opens Versus once; finding the call to enter it from any menu is
   a follow-up).
2. After `CharaSelectEvent::Created` (0x9A9330) builds the `Battle::Request`,
   fill it from the `start` message the way the attract demo does
   (`Advertise::DemoBattle` 0xB394C0): rules (rounds, timer), both players
   human with one pad each (root+0xCC), four character entries, stage.
3. Make character select and stage select finish at once (the tail of
   0x9CC490), and replace their Finished handlers (0x9A8D00, 0x9A8A70) so they
   do not overwrite the Request with empty select-screen slots.
4. `VersusEvent::Started` (0x9A9D00) builds the battle parameters; the VS
   screen shows the room's picks. GGPO starts after the intro as today.
5. After the match the sidecar returns everyone to the room.

Open: whether the VS screen accepts an empty ModeEvent+0xD8 (character
resources the select screen loads); the demo battle suggests it does.

## UI

V2 look, controller first. In-game overlay replaces the F9 debug window:

- Room screen: four seat cards (P1..P4; 3 and 4 shown locked until 2v2
  ships), each with player name, connection, team portraits, ready tag,
  fingerprint warning. Host controls: rules (rounds, timer), stage, start.
- Team picker: character grid for point and partner, costume and colour
  steppers, gem set from the player's saved gem units.
- Ticket: Host copies, Join pastes; status line from the bridge.

UI lab (`SfxtUiLab.exe`): the room screen with fake members, every seat state,
mismatch warnings and the team picker; F-keys switch states and save a
screenshot, like Ember's UiLab. No game needed.

## Milestones

1. UI lab: room screen and team picker on fake data, V2 kit.
2. In game, single PC: forced picks skip character and stage select and start
   local Versus with them (proves the Request hooks; port addresses to
   Community and check).
3. Room over the bridge: seats, picks, ready, fingerprint, start.
4. Two-PC rollback match started from the room (Community on both PCs).
5. 2v2 / four seats; Ember rooms (phase 2).
