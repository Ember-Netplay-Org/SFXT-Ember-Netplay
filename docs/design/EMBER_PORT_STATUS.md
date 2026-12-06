# SFxT Ember: status

Where the port stands on `ember/integration` (2026-12-04), what is proven and how. "Proven" means seen in runs whose
logs and checks are in `EMBER_NETPLAY_RUNS.md` (part 9 for this line) or a named document; every run there is on the
laptop under Proton unless it says Windows.

## The product

A room's match is an offline Versus the sidecar starts from the room's match data (both teams, costumes, colours, the
stage and its floors, every player human) under SFxT Ember's own rollback core (`EMBER_ROLLBACK_CORE.md`,
`EMBER_MATCH_FLOW.md`); Ember's shell (the library's, `EMBER_SHELL.md`) is drawn over the game's Direct3D 9 frames; the
picker (`EMBER_PICKER.md`, `EMBER_PICKS.md`) holds the team, its looks (with the costume pass's cut-out pictures,
`EMBER_COSTUMES.md`) and the stage; Training (`EMBER_TRAINING.md`) has Ember's Training select, the lab and the frame
meter. The game's native online mode, its lobby and its battle object are not used (`SFXT_ONLINE.md` and `online/`
stay as the reverse-engineering record). Removed by policy: the crash report upload and the test-build expiry.

## Proven, and how

| What | How it was proven | Where |
|---|---|---|
| Determinism under rollback | every confirmed checkpoint equal between two copies (camera hashed) at delay 0 and 2 on All floors; Windows (desktop) v Proton (laptop); 4:3 v 16:9 | `EMBER_NETPLAY_RUNS.md` part 9; `EMBER_DETERMINISM.md` |
| State coverage | the lab's coverage sets (tags, Cross Assault, Pandora, supers, throws, time-over, double KOs) in two-copy matches, every checkpoint equal | part 9 "Coverage"; `EMBER_STATE_COVERAGE.md` |
| Sound under rollback | `tools/sound-pair.py` on paired logs: 0 defects | part 9 "Sound" |
| Rooms, seats, tables, Arcade and King boards, team seats | two-copy runs and grabs at 1280x720, 1600x900, 1920x1080, fullscreen and a device reset | part 9; `notes\sfxt\netplay-shots` in the workspace |
| Fight chat (feed, box, quick lines, the pad chord's lines) | two-copy runs with real keys and a virtual pad; the GGPO input record shows the box holds the keys | part 9 "Fight chat" |
| A match that ends badly | a copy killed during the battle's load and mid-fight: the other leaves and its shell comes back | part 9 "Morning" |
| Training: Home's Training with the meter, waiting in a room's Training, F10 back to the room, Go now (Enter) | two-copy runs with real keys (Setting diff 0 after the call) | part 9 "Later the same night", "Day" |
| Training with a pad: recording and playback (F7, F8), the dummy's reply, F5, F6, the pause menu's Change Character back to Training select, the meter's projectile owner | a virtual pad and keyboard made before the game (its device 0) | `notes\sfxt\TRAINING_PARITY.md` §7 in the workspace |
| First start on a busy PC | an empty-cache copy beside two other copies on Windows: every costume picture taken, no hang | part 9 "Day" |
| The helper's start | started at the sidecar's start: the main menu waits one or two frames, also at load 31 | part 9 "Day" |

## Not proven yet

- The pad chord's hold on the fight's directions (the integrator's pad was made after the game started; a pad made before
  it is the game's device 0, which the Training pad runs on `ember/training-2` used), go now's View on the pad.
- Silencing and warnings (the bridge's moderation), the in-fight notices under an impaired link.
- Spectating, replays, rank emblems, the match strip: off by design (`EMBER_SHELL.md`, the feature table). Rematch in
  place is on (`EMBER_MATCH_FLOW.md`).
- The package: `installer/sfxt-ember.iss` still names FRaccie's `sfxt-bridge.exe` and its firewall rule; shipping
  `sf4-net.exe` and the library's launcher belongs to the packaging work when it resumes (`ember/playtest` is its
  resume point; `EMBER_SHELL.md`, "What M3 and later must connect").

## Decisions for Kate

- **A library-level "match gone" event.** SFxT's `RoomBattle::Poll` asks `facade::IsRuntimeMatchLive()` every frame so
  that a battle loaded for a match that failed leaves (`NetplayBattle::MatchGone`), because the library's
  `CancelLocalMatch` aborts only a live session and drops only an armed launch. The library could instead tell the
  game adapter, from `CancelLocalMatch`, that the match is gone for a battle with no live session; SF4 and SFV do not
  need it today (SF4's session is live from GGPO's start, SFV polls before its session), so it changes their shape.
- **Training's host in the library.** `src/ember/SfxtTrainingHost.cxx` is close to SFV Ember's `SfvTrainingHost`
  (the pad's chord, the controls, F5-F8, the HUD); a `ui::TrainingHost` in the library over the lab's read and submit
  functions would leave each game only its install, and changes SFV's.
