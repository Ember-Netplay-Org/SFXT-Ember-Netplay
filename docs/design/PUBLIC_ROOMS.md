# SFxT public rooms

Status: built 2026-12-05 for the next build (Kate: "I also want public rooms to work for the next build"). Branch
`ember/public-rooms`, against the library's `sfxt/rooms`. The VPS half is a staged kit Kate installs (below).

A public room is the library's: a player creates it on a bridge, the bridge lists it to every player of the same build,
and a room host on the VPS runs it, as SF4 Ember's and SFV Ember's public rooms run. SFxT Ember adds no new kind of
room; it adds its own instance of each server piece and the one product-specific part, the room host's catalog.

## The pieces

```
SFxT Ember ──> sf4-net helper ──HTTPS──> ember-bridge-sfxt ──loopback──> ember-rooms-sfxt ──spawns──> sfxte-room-host
 (the game)    (the client's)            sfxt-bridge.embernetplay.link   supervisor                  one per room, UDP
                                         127.0.0.1:47823, own database   127.0.0.1:47831             45900-45999
```

| Piece | Where | What is SFxT's own |
|---|---|---|
| Bridge | `ember-bridge-sfxt`, `~/ember-bridge-sfxt` on the VPS, nginx vhost `sfxt-bridge.embernetplay.link` (the wildcard certificate), loopback 47823 | Its database (SFxT's Ember IDs, ratings, Fighter Levels), `game: sfxt` in its rooms block, the tenant file `tenants.sfxt.json` |
| Room supervisor | `ember-rooms-sfxt` (unit, user, `/etc/ember-rooms-sfxt/config.json`, `/usr/local/lib/ember-rooms-sfxt`), loopback 47831 | Everything: SF4's and SFV's pool (`ember-rooms`, 47830) is not touched. At most 24 rooms (MemoryMax 1200M) |
| Room host | `builds/sfxt-<version>/sfxte-room-host` under the SFxT supervisor, with its `sf4-net` | The catalog it judges picks by: `src/roomhost/SfxtHostCatalog.cxx` with the build's `SfxtCatalog`, `SfxtRoster`, `SfxtPick`, `SfxtGems`, `SfxtLook`, built for Linux by `scripts/build-room-host-linux.sh` |
| Client | the shell's Public rooms pages (the library's) | The service it asks: `EMBER_SERVICE` (`CMakeLists.txt`), through `netplay::OwnService` only |

Ports chosen against what the VPS runs (2026-12-05): TCP loopback 47810-47896 has 47823 and 47831 free; SF4's room
hosts use the 45700s, so SFxT's take 45900-45999.

### The client asks only its own service

HouseWD's "this room is for another game" messages (2026-12-04) came from the Public rooms pages taking the identity
panel's default selection, which fell back to SF4's bridge when SFxT's was not trusted yet: SFxT Ember asked SF4's
bridge for rooms. The library now sends public-room and private-game requests only to the product's own service
(`src/netplay/OwnService.hxx`, the build's `SF4E_EMBER_SERVICE`, trusted and ready), and a bridge refuses another
game's report. Still open: the levels, rankings and archive pages read `UsableBridge`, which can still be SF4's in an
SFxT copy that trusts both (a follow-up in the library).

### Friends live on SF4's bridge

As SFV Ember's do, SFxT Ember's friends live on the account service every Ember game shares, SF4 Ember's production
bridge (`ProductIdentity::accountService`, from the library's `EMBER_ACCOUNT_SERVICE` through
`cmake/sfxt_70_ember_shell.cmake`): the friend list, requests, blocks, appear offline, the friend code and friends'
cards go there; rooms, rankings, points, room members' cards and the player's own card stay on SFxT's bridge
(`netplay/AccountRoutes.hxx`). A test build names a staging or local bridge with `-DEMBER_ACCOUNT_SERVICE=<origin>`, or
keeps friends on its own bridge with an empty one. SF4's production bridge needs no change: a presence's game is any
short id (`friends.rs` `check_game`) and a build id any printable text up to 128 bytes. SF4 Ember 1.7.2 and SFV Ember
0.2.0 show an SFxT friend's game without its name ("SFxT" is in the library's `GameTitle` from `b8710a208`) until
their next update.

## Build ids and the build family

A room is for one build id: `sfxt/<version>/<data>`, the version this build carries and 16 hex digits of the game
data's fingerprint (`SfxtGame.cxx`'s `ReadBuildId` hashes the exe, the data, the roster and the Versus setting;
`src/ember/SfxtRoomBuild.hxx` writes and reads it). The bridge lists a room only to players of the same id, so two copies
with different data never meet.

The rules a room's picks are judged by are compiled into a build, so every id of one version shares them. The room host
therefore serves a family, `sfxt/<version>/`, and refuses every other id (`other_build`) and every other game
(`other_game`). The supervisor's build key for it ends in `/` (the library's `ember-rooms` `build_for`): one entry
serves every data fingerprint of that version. SF4's and SFV's keys are whole ids and behave as before.

A new SFxT Ember version needs its room host staged and the `rooms` phase run again; earlier families stay in the
supervisor's config until removed by hand, so older copies keep their rooms.

## The door: Discord only

The bridge's rooms block takes SF4's door with `steam: false`: a player creates or joins a public room once they have
signed in with Discord and the account is at least SF4's `discord_min_age_days` old. If SF4's door is off (null), SFxT's
is off too. Steam is not a door for SFxT: there is no Steam copy (the community PC Fix is the one that runs), so the
protocol's `Game::Sfxt` has no Steam app. The Discord application is SF4 Ember's (client id 1546980049692135514); it
needs SFxT's redirect added once (Kate's step 3 below). The block also turns on friends and private-room points.

## What the SFV path proves and what is new

SFV Ember (2026-11-20 onward) proved: a second bridge instance from the same library binary and deploy files, with its
own database, tenant file and vhost, beside SF4's and never touching it; a product room host built from the library's
`server/roomhost` with the product's catalog; the Discord door copied from SF4's; and the client asking its own origin.
SFxT's kit (`server/sfxt-bridge` in the library) follows `server/sfv-bridge` for all of that.

New for SFxT:

- **Its own supervisor.** SFV's room builds join SF4's pool (`ember-rooms`); SFxT's run in `ember-rooms-sfxt`, a second
  instance of the same binary with its own user, config, secret, ports and limits. SF4's pool and its live rooms are
  never reloaded for an SFxT build.
- **Build families.** SFV's build id names one build; SFxT's carries the player's data fingerprint, so the supervisor
  serves a version by its family key (above). The library change is `build_for` in `ember-rooms/src/config.rs`.
- **Private-room points on.** The bridge counts private rooms' games for Fighter Points and Battle Points when both
  signed-in players report the same game (the library's `docs/design/FIGHTER_LEVELS.md`, "Private rooms"); SFxT's
  bridge is the first with `private_room_points: true`. SF4's and SFV's stay off until their own redeploy turns it on.
- **The room host's catalog check comes first,** before the helper starts, so `stage.sh` asks a built room host which
  family it serves instead of trusting a text in it.

## Testing

Unit tests: `tests/ember/SfxtRoomHostTests.cxx` (the `SfxtRoomHost` test: the family and ids, the host serving its own
version and refusing another game or version, its listing showing each member's pick), and the library's tests for
`build_for`, private-room points, and the bridge's refusal of another game's report.

End to end, on one Linux machine with two lab copies (the laptop rig, `~/sf4/scratch/sfxt/int/int-pair.sh`):

1. Build a lab copy with `scripts/build.ps1 -Lab -LabService http://127.0.0.1:<port>` (`-Lab` also names a local account
   service, `http://127.0.0.1:47924`, so its friends never reach production; the dev room refuses a service that is not on
   this PC), the Linux room host
   (`scripts/build-room-host-linux.sh <library checkout>`), and the library's `ember-bridge`, `ember-rooms` and `sf4-net`.
2. Start a local bridge (`ember-bridge init`, then `game: sfxt`, `private_room_points: true` and a rooms block with
   `supervisor_url`), and a supervisor whose `builds` has `"sfxt/<version>/"` pointing at the room host.
3. Run the copies with `SFXT_DEV_ROOM=public-host` and `public-guest` (`docs/guides/DEV_SWITCHES.md`): each makes its
   Ember ID and trusts the local service, the host creates a room, the guest finds it in the list and joins, both play
   and report.
4. For private-room points, run `SFXT_DEV_ROOM=host|guest` with `SFXT_DEV_TRUST=1`, with both Ember IDs linked to
   Discord accounts in the local bridge's database; each player's Fighter Points rise once per game.

## Kate's steps

`stage.sh` puts the kit at `~/ember-sfxt-rooms` on the VPS (binaries, `SHA256SUMS`, `DEPLOY_COMMIT`). Then:

1. `sudo bash ~/ember-sfxt-rooms/setup.sh check`: read-only; what would change, and that SF4's and SFV's services are
   as they are.
2. `sudo bash ~/ember-sfxt-rooms/setup.sh all`: the supervisor, then the bridge; it ends by printing the bridge's rooms
   block, its listing and its capabilities.
3. In the Discord developer portal, SF4 Ember's application, OAuth2: add the redirect
   `https://sfxt-bridge.embernetplay.link/v1/discord/callback`.

`setup.sh rollback-bridge` and `rollback-rooms` undo each half. The DNS record (`sfxt-bridge.embernetplay.link`, an A record to the VPS) is in place since 2026-12-05.
