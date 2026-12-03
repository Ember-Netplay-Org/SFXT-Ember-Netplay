# SFxT Ember Online: native online flow, Ember transport, rollback

**Superseded for the Ember port (2026-12-03):** matches are offline Versus battles started from room data, with GGPO on the pads ([EMBER_PORT_STATUS.md](EMBER_PORT_STATUS.md)); this design stays as the record of the native online flow.

Status: built and shipping (status updated 2026-11-15; written as the plan of 2026-11-08).
Milestones 1-4 below are in the Beta releases (1.0.0-beta.1 through beta.11): rollback matches
with 2, 3 and 4 players, 2v2, spectators, and SF4 Ember's Online Play shell in SFxT red
(BUILD_PLAN "EMBER-UI"). Milestone 5 (retire the forced Versus code) is still open: package R5,
BUILD_PLAN Wave 6. The player journey and why this path was chosen over the forced Versus:
`online/ROOM_CONNECT_UX.md`.

Replaces the forced-Versus room (`SFXT_ROOM.md`, kept as history) as the
way SFxT plays online. First focus: online rollback play with 2, 3 and 4 players.

## Goal

Pure Ember rollback netplay on the game's own online mode. No XLiveLessNess.

- The game keeps its native online flow: lobby, briefing room, character and stage
  select, versus, result, rematch, Endless (winner stays), spectators, host migration.
- Ember's `xlive.dll` answers the Games for Windows LIVE calls that flow makes:
  sessions, addresses, game sockets, user context. Its traffic rides Ember rooms and
  the Iroh bridge (no port forwarding, no GFWL, no hub server of anyone else's).
- GGPO replaces only the online battle's lockstep input exchange. Everything else the
  game sends (select, settings, results) stays its own protocol, over our sockets.
- The room UI is Ember's V2 kit in the SFxT red palette.

Why: the forced local Versus needed a workaround for every native behaviour (copying
the Battle::Setting, blocking Rematch and Start, a room line beside the game's own
lobby) and still desynced across machines (a projectile 2 frames off with identical
inputs, not reproducible on one PC). The native online path builds the match from data
both peers exchange and already handles 2 to 4 players.

## What the game already has (Steam build RTTI, IDA)

| Layer | Classes | Ours to provide |
|---|---|---|
| Screens | `NetworkMode::OnlineBattle::{Lobby, BriefingRoom, CharaSelect, StageSelect, Versus, EndlessBattle}`, `OnlineBattleMenu::*` | nothing (reuse) |
| Session logic | `NetSys::{BattleSession, Room, Player_XLive, Partner_XLive, Game_XLive}`, join/leave, `MigrateRequest/Reply`, `KeepAlive`, `FileSpreadSystem` | nothing (reuse) |
| Transport | `Comsys::{CommSystem_XLive, Peer_XLive, Channel, Socket}`, socket policies UDP / VDP / TCP | the LIVE calls under it |
| Battle input | `Battle::Input::Director`, `Detail::Online{Born,Wait,Main,Idle,Spectate,PreUpdate,PostUpdate}State`; lockstep gate (Steam `0x827900`), 0x800-frame rings per player | replaced by GGPO |

LIVE calls a real online session made (XLLN trace): `XSessionCreate/JoinLocal/JoinRemote/
Start/Modify`, `XEnumerate` (session search), `XNetGetTitleXnAddr`, `XNetInAddrToXnAddr`,
QoS, `XSocketCreate/Bind/Select/Accept/Close`, `XWSASendTo/XWSARecvFrom` (thousands a
minute), `XUserSetContextEx/PropertyEx`, profile and protected data, XHV voice.
The exact sequence and arguments: `SFXT_ONLINE_TRACE.md` (to come from the trace study).

## Architecture

```
SFTK.exe ── xlive.dll (Ember) ── sessions, XNADDRs, sockets ──┐
   │                                                          │ pipe
   └─ SfxtSidecar.dll ── GGPO (battle inputs) ── UDP loopback ┤
                                                              ▼
                                          sfxt-bridge (Iroh QUIC star, room)
```

- **xlive.dll (Ember)**: implements every ordinal itself, the offline ones (profile, storage,
  content) too since COMPAT (no compat stub, no XLiveLessNess). Sessions map to
  Ember rooms; an XNADDR names a room member; a game socket send to a member goes to
  the bridge, tagged with the member and the game port, and comes out of that member's
  socket. Loopback-only mode (two instances on one PC) for tests.
- **Bridge**: the existing star (up to 3 guests, ids, addressed lines, `!pair`) grows
  a datagram channel per member pair for game sockets (all members talk to all, through
  the host; direct paths later) and keeps GGPO channels per match.
- **Sidecar**: hooks the online input director. On an online battle it opens a GGPO
  session with the battle's human players (2 to 4) and spectators, feeds GGPO's inputs
  into the director's rings in place of the lockstep exchange, and keeps the existing
  save/load/resim, pacing, desync check and reports.

## Milestones (each with automated tests)

1. **Loopback online, native netcode.** Ember xlive.dll implements the online calls;
   two game instances on one PC (multi-instance byte patch, applied by the sidecar) go
   from LIVE Battle to a finished match with the game's own delay netcode.
   Tests: xlive unit tests (session state machine, XNADDR mapping, socket routing),
   an automated two-instance e2e (scripted menus, logs checked for match end).
2. **Over the bridge.** Game sockets ride the Iroh bridge; an Ember room code or the
   public list joins a session; 3 and 4 members in a lobby. Tests: bridge integration
   with 4 local members; e2e two instances through the bridge.
3. **Rollback.** GGPO replaces the lockstep exchange for 2-player battles, then 2v2
   with 4 human players (GGPO allows 4). Spectators through GGPO's spectator path.
   Tests: two-instance e2e with injected delay/jitter/loss (port Ember's
   `ggpo_delay_rollback_test` impairment model), live desync check must stay clean,
   SyncTest lab on the online path.
4. **Room UI (V2 red).** Ember V2 room screens over the native flow: create/join by code,
   public rooms, member list with ping, delay setting, HUD (ping, rollback, delay).
5. **Retire forced Versus.** Remove the match forcing, Setting copy, Rematch/Start
   blocking and the room line; keep the lab and desync tooling.

## Roster and unlocks (owner's decisions, 2026-11-08)

- Every character is allowed in every room, so all players are on equal terms: the target data is
  the Ember patch version E1 (Fix v1.1 data, see `docs/design/patch/EMBER_PATCH.md` on
  `ember-patch/versions`), including the five PS3/Vita characters and costume 03.
- Everything is unlocked (DLC characters, costumes, colours) for everyone until Capcom acts on the
  game; development builds allow everything until the game is sold again. Ember's xlive.dll answers
  the game's content/licence queries so (no XLLN licence packs needed at runtime).
- Ember ships no Capcom files. A player whose install lacks the E1 content lines up from a copy
  they own (their Complete Edition folder, through the patch tool); rooms keep refusing a member whose
  gameplay-data fingerprint differs, so a match never starts on unequal data.

## Steam Deck

Every milestone must work on the Steam Deck (SteamOS, the game through Proton). That
constrains the build: the launcher's suspended start and import redirect, Ember's
xlive.dll, the sidecar and sfxt-bridge.exe all run inside the same Proton prefix
(Wine: Winsock, named pipes, job objects and the D3D9 overlay via DXVK behave a little
differently); paths are under steamapps / compatdata. A Deck run is part of the e2e
matrix (Deck to this PC, Deck to the test PC). Deck: deck@192.168.0.112 (was .178; address updated 2026-11-15), existing copy
~/Games/sfxt-community-bin, Steam shortcut "SFxT Community (sidecar)".

Install and deploy on the Deck/Linux as SF4 Ember does (its `src-linux` line:
`scripts/install-linux.sh`, `scripts/steam-shortcut.py`, `docs/guides/LINUX.md`):
find Steam (native, Flatpak, Snap), the library holding SFxT (app 209120) and its
Proton prefix, unpack the Ember package into `drive_c`, and either point the game's
own Steam entry at the launcher or add a non-Steam shortcut with the Proton tool set.
The shortcut carries the SFxT Ember pictures: the square icon (Deck left bar, list view,
taskbar), grid (wide and portrait), hero and logo. SFxT Ember has no icon set yet:
make one in the red V2 look (from Ember's brand pipeline, `ember/scripts/build-ember-
brand.py`), used by the launcher exe (.ico), the installer and the Steam shortcut.

Crash and problem reports: in scope for 1.0 (package CR in BUILD_PLAN): every dump symbolised
in Bugsink (sidecar, Ember xlive.dll, launcher and bridge PDBs), everything catchable caught.
After the stable alpha: the wiki/install guide and its screenshots, both generated automatically.

## Testing strategy

- **Unit** (ctest, no game): xlive session/socket model, bridge routing, pacing,
  delay choice, desync sum exchange, room/member model for 2-4 members.
- **Impairment** (no game): two to four GGPO peers in one process with per-link delay,
  jitter and loss, as Ember's `ggpo_delay_rollback_test`; assert no desync and bounded
  rollback depth.
- **E2E on one PC**: 2 (then 3, 4) game instances, menus driven by `SFXT_PRESS`, bots on
  the pads (`SFXT_BOT`), an impairment shim in the bridge (delay/jitter/loss per member),
  results read from the logs: match finished, final checksums equal, no DESYNC line.
- **Field**: nightlies with the Bugsink reports already in place.

## From SF4 Ember (reuse map)

R = as is, A = adapt, X = SF4 only. [2P] = assumes two players.

| Area | SF4 Ember | Use in SFxT |
|---|---|---|
| GGPO fork | `vcpkg-overlays/ports/ggpo` (14 patches: input repair, disconnect, spectator catch-up, UDP validation, sync retry) | R; already the port SFxT builds |
| Session start | `sf4e__Game__Battle__System__Ggpo.cxx` | A [2P]: 4 players and spectator slots |
| Pacing / delay | `sf4e__PacingController.hxx` (in use), `InputDelay.hxx`, `AutoDelayCheck`, `LatencyRoute`, `MemberLatency`, `LatencyBoard` | R; with 4 peers pace on the worst rift |
| Gate / disconnect | `sf4e__GgpoGate`, `GgpoTimeline`, `GgpoDisconnectTolerance`, `GgpoAbortLatch` | R |
| Desync | `sf4e__StateHash`, `RollbackAudit`, `RollbackDiagnostics`, `DESYNC_V2.md` | A; SFxT keeps its live `sum` exchange and `desync-diff.ps1` |
| Spectators | `SpectatorPolicy`, `SpectatorCatchUp`, `WatchPlay`, `MATCH_WATCH.md` | A, with the game's OnlineSpectateState |
| Replays | `Replay*`, `ReplayInputs` [2P] | A later (the game has its own NewReplay views too) |
| Rooms | `RoomModel` (queue, rotation modes, tables) [2P], `RoomRules` | Rules R; the game's own NetSys room replaces most of RoomModel |
| Iroh | `rust/sf4-net` (helper, service: seats, latency, public rooms, short links) | A: merge into `sfxt-bridge` where useful (latency, short links already shared) |
| Public rooms / short codes | `server/ember-rooms`, `ember-short` | SFxT keeps `sfxt-rooms` (list) and the short code service |
| UI kit | `V2.*`, `Theme.*`, fonts, `MenuNavigation`, `ControllerNavigation`, `Win32Input*` | R; newest V2 on `fraccie/nightly-next` + `SetPalette` (red) from `sfxt-v2-palette` |
| UI screens | `RoomCards`, `RoomPanel*`, `PublicRooms*`, `ChatPanel`, `MatchHud`, `ProblemReportPanel`, settings, toasts | A; table cards [2P] |
| UI lab | `src/ui/lab/UiLab.cxx` (`--shot/--check/--walk`) | R pattern (SfxtUiLab exists) |
| Tests | `ggpo_delay_rollback_test`, `degraded-connection/`, `iroh_*_integration_test`, `test-current-network.ps1`, soak, `ui_render_test`, `v2_layout_test` | A; port the impairment and integration ones first |
| Localization / settings | `Localization` + `locales/*.po`, `SettingsStore`, `JsonFileStore`, `DurableFile` | R |
| Reports / installer / update | `ProblemReport`, `ember-reports`, Inno scripts, `launcher/update` | A; SFxT has Sentry to Bugsink and expiry already |
| Discord | `src/discord` | A, later |

Two-player assumptions to lift (Ember and SFxT): `RoomLimits::FighterCount`, the
`Table{p1,p2}` model, GGPO's `ggpo_start_session(..., 2, ...)` in both sidecars,
`ReplayInputs[2]`, the bridge's `!pair a b`, RoomScreen's locked P3/P4.

## Loading Ember's xlive.dll

The launcher starts SFTK.exe suspended (Detours, as now), rewrites the name of the
`xlive.dll` import entry in the child's memory to the full path of Ember's xlive.dll
beside the launcher, and resumes it. The loader binds the game's ordinals to ours;
XLLN never loads, later `LoadLibrary("xlive.dll")` calls get ours, and nothing in the
game folder changes (no admin, nothing to uninstall). SFTK.exe imports xlive.dll by
ordinal only, with no bound imports. Proven on a test exe; a launch from Steam still
gets the game folder's xlive.dll. Fallbacks, if needed: a junction copy of the game
(as `D:\sfxt-re\Run-Sfxt.ps1`), or an installer swap that keeps XLLN beside it.

## Open questions

- The online input director's frame/ring contract on Fix v1.1 (`fc1d9604`), and how
  GGPO's frame count maps to it across rounds (the game restarts input frame numbers at
  each round start; XLLN's quick patch fixes that for spectators).
- What the game sends over TCP vs. VDP/UDP, and its timeouts (OnlineMainState flags a
  stall after 120 frames without remote progress).
- 2v2: how the native online mode assigns 4 human players to sides and pads.
