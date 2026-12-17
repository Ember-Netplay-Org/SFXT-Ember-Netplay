# Ember's shell in SFxT, as built (M2)

When SFxT's main menu first takes input, the Ember library's runtime starts in the game, and Ember's shell draws over
the game: Home, Online play, rooms and Settings, the same screens SF4 Ember and SFV Ember show, in SFxT Ember's red. The
player picks a team (point and partner, each with a costume and a colour) and a stage on SFxT's own pick screen inside
the shell. While the shell has the input, the game's own menu gets none. A room can be hosted and joined. A room's match
is refused for now, with the runtime's own notice. M3 starts the battle from it.

## The library's seams and where each is defined

| Seam (library header) | Defined in | What SFxT answers |
|---|---|---|
| `ember::Product()` (`common/ProductIdentity.hxx`) | `src/ember/SfxtProduct.cxx` | "SFxT Ember", red theme, settings beside the sidecar (`SFxTEmber\`), `roomGame` `sfxt`. No repositories, short-link page, links, Discord or Steam game. English overlay `SfxtLocale.inc` (Ultra reads Partner). |
| `ember::Catalog()` (`common/GameCatalog.hxx`) | `src/ember/SfxtCatalog.cxx` | 55 fighters. The codec (`SfxtPick`) for `validPick`/`normalizePick`. Every fighter is an Ultra choice (the partner). The `lineup` a pick shows is the team, point then partner (`ShownTeam`), so a seat, a cabinet, a Members row and a post-match row show both faces and the caption names both (the library's team seat, its `docs/design/TEAM_SEAT.md`). Versus stages packed `stage * 4 + floor`; Random (255) resolved by P1's roll to a stage, then a floor. Rounds {1,3,5,7} of {30,60,99} s. No editions; rematch in place on (`EMBER_MATCH_FLOW.md`). |
| `ember::game::Game()` (`sf4e/sf4e__GameAdapter.hxx`) | `src/ember/SfxtGame.cxx` | Every capability off but the shortcut hint and Training's features. Training is `SfxtTrainingService()` (`src/ember/SfxtTraining.cxx`, docs/design/EMBER_TRAINING.md); `NoReplays`, `NoThemes`, `NoMusic`. `Battle` is `src/ember/RoomBattle.cxx` (docs/design/EMBER_MATCH_FLOW.md, EMBER_ROLLBACK_CORE.md 5.4): a room's match is a netplay battle under the rollback core. Input is XInput (`SfxtPads`) plus the keyboard. Preferences use the library's `SettingsWriter`. |
| `GameState::BuildId` | `SfxtGame.cxx` `ReadBuildId` | `sfxt/<version>/<hash>`, where the hash covers the exe build, the game data fingerprint (`sfxt/GameData`: the patch, the voice language, voices in the sim, the guests), the roster fingerprint and the version of the Versus Setting's forced fields (`game/VersusLaunch` `kVersusSettingFormat`, `versus-setting/none` when this build cannot launch a battle). |
| `ember::ShellGame` (`sf4e/sf4e__ShellHost.hxx`) | `src/ember/SfxtShell.cxx`, forwarding the pick to `SfxtPicker` (`src/ember/SfxtSelectionScreen.cxx`) | `FillView` (build, Ready at the main menu; the pick's fields are the picker's), `StepSelection` (Ultra steps the partner, Color the point's colour), `AddPick`, `DrawSelection`. |
| `ember::GameTick` (`sf4e/sf4e__RuntimeTick.hxx`) | `src/ember/EmberHost.cxx` | `PollBattle` polls the room's battle (`RoomBattle::Poll`); the game updates itself. |
| Pick labels (`ui/SelectionLabels.hxx`), `SelectionArt` members (`ui/SelectionArt.hxx`) | `src/ember/SfxtSelection.cxx` | Names and numbers; the partner by name. A fighter's portrait and figure are their face from the game's select screen (the partner's too, beside the point's on the shared screens), a stage its picture's card, from the picker's store (`overlay::Pictures()`, `SfxtPictures`). |
| `session::MakeBattleVerifier` | `src/ember/SfxtVerification.cxx` | The battle's confirmed checkpoints published as `BattleHashV2` and compared with the other player's (EMBER_ROLLBACK_CORE.md 5.4 "As built (A3)"). |
| `music::Tracks`, `selection::IsSelectionAssetPath` | `src/ember/SfxtLinkSeams.cxx` | No tracks, no packaged selection files. |
| `ember::launch::*` (`launcher/LaunchSteps.hxx`) | not linked | FRaccie's `SfxtLauncher` still starts the game. See "What M3 and later must connect". |

## Modules

- `src/game/D3D9Hooks`: the device's hooks, moved from `Sidecar.cxx`. They are Direct3DCreate9, CreateDevice, Present,
  Reset, SwapChain::Present and the frame-end fallback, and they turn VSync off. `DrawOnBackBuffer` draws with plain
  states and puts back the game's states and target. It includes Windows, Direct3D 9 and Detours, nothing more.
- `src/game/MenuPadHold`: the hold on the menu pad entries, moved from `Match.cxx`. It asks one owner per pad update and
  keeps buttons hidden after a release until all of them are up.
- `src/game/MainMenuItems`: the main menu's LIVE Battle item, entry 2 of its item jump table (the table's addresses
  came back from FRaccie's build table). It is Ember's item: choosing it opens the shell on Online play (`SfxtShell`
  `TakeMainMenuItem`), and the game's case, which leads into its own online menus where the offline xlive searches
  forever, never runs. The LIVE item (entry 9, the Games for Windows LIVE guide) opens no online menu and stays the
  game's.
- `src/game/ModulePlace`: where code and files are, as "module+offset" for a log line and as a module's folder (the
  sidecar's crash log, the D3D9 hooks' Present line, the patch manifest, the helper and the assets).
- `src/ember/SfxtOverlay`: the D3D9 ImGui host. It has one context for the process, the DX9 and Win32 backends, Ember's
  input bridge and `OverlayLifecycle`, `SelectionArt` on the device, and the window procedure.
- `src/ember/SfxtShell`: presentation, `MenuPads`, the shell's frame and `ShellGame`. It also owns the menu pads.
- `src/ember/SfxtSelectionScreen`: `SfxtPicker`, the picker (below; `docs/design/EMBER_PICKER.md`), on `SfxtPickPages`
  (what each page lists and does), `SfxtPickDraw` (its drawing) and `SfxtPictures` (the game's pictures as textures).
- `src/ember/EmberHost`: the composition root of the shell side, and the runtime's start, tick and exit.
- `src/ember/SfxtPickStore`: the team and stage, kept in the overlay section of Ember's settings (`sfxtPicks` in
  `SFxTEmber\settings.json`, written by `SfxtSettings`' one writer) by fighter and stage codes; in a lab build a `sfxt-pick.json`
  beside them (a rig's `write-pick.py`) is taken in at the first use and removed.

## A presented frame, in order (game thread: the sidecar turns the game's render thread off)

1. `game::D3D9Hooks` hands the frame over from Present. When Present stopped passing the hook, it does this from the
   frame end instead (`FrameEnded`, called by the sidecar's limiter hook).
2. `EmberHost::Frame`:
   1. The sidecar's `NetplayFramePump` (the legacy pair's GGPO idle, pings, F8 frame times).
   2. The first time the main menu takes input (`game::MainMenuInFront`, game/MenuFlow) and the build id is ready, the runtime starts.
      This means `sf4-net.exe` (beside the sidecar, in a kill-on-close job), `ConfigureHelper`, `InitFromPayload`,
      `StartHelper`, `NotifyRuntimeGameReady`, `NoteGameWindow` and `NotifyRuntimeEventSystemReady`.
   3. `ember::Tick`.
3. `overlay::Frame`:
   1. Backbuffer size and scale: `max(1, height / 1080)`, times the player's interface size.
   2. `ApplyTheme`.
   3. The DX9 and Win32 `NewFrame`.
   4. The shell's `BeginFrame`: presentation, opens, navigation from the runtime's menu sample.
   5. `ImGui::NewFrame`.
   6. `SelectionArt::Pump`.
   7. The shell's `Draw`.
   8. The sidecar's `DrawDeveloperWindows` (F8 line, F9 pair, the pair's HUD).
   9. `Render`, then `DrawOnBackBuffer`.

A device Reset lets the DX9 backend's default-pool objects go (`BeforeReset`), and the next frame makes them again. The
context, the font atlas and the managed picture textures survive the Reset. If the game makes a new device, the DX9
backend and the pictures move to it.

## The picker, and how a selection screen gets its pictures

`SfxtPicker` (`src/ember/SfxtSelectionScreen.*`) is SFxT's whole answer to the four pick seams of `ember::ShellGame`:
`FillView`'s pick fields, `StepSelection`, `AddPick` and `DrawSelection`. `SfxtShell` only forwards to it. It adds
only what does not belong to the pick: the build id, and Ready only at the main menu. The picker is Ember's, as SF4 and
SFV Ember have it, for a team of two (`docs/design/EMBER_PICKER.md`, "As built"); it replaced the M2 picker's value rows
without a change to the shell.

Pictures, from files (the usual path):

- The overlay makes one `sf4e::ui::SelectionArt` per Direct3D device, on the library's `D3D9TextureUploader` (compiled
  into `sfxt_ember`). Its textures are `D3DPOOL_MANAGED` A8R8G8B8 with one level, so they survive a Reset.
  - The game root is `SFTK.exe`'s folder, and the asset root is `<sidecar>\assets\selection`.
  - Ember's own pictures (input prompts, flags) are read from `<sidecar>\assets\input` and `assets\flags`.
- A screen reaches it with `sf4e::ui::MenuArt()` inside the shell's frame. It asks again every frame and keeps neither
  the pointer nor a texture across frames.
- The game's pictures are `SelectionArt`'s game-defined members, in `src/ember/SfxtSelection.cxx`: `Portrait`,
  `Character`, `Appearance`, `Ultra` (the partner), `Stage`, `RankingEmblem`.
  - SFxT's answer them from the picker's own store (`overlay::Pictures()`, below), not through `Request`: the faces and
    stage pictures are the picker's, decoded once for both.
  - The library's own way, SF4's (`Sf4SelectionArt.cxx`): the members name files under the game root through
    `SelectionArt::Request`, including archive entries; decoding runs on the art's worker, and `Pump` (once per overlay
    frame, on the game thread) uploads the result.
  - The `SelectionImage` returned is drawn with `ImGui::Image` or `AddImage`. It says `missing` when there is no
    picture, and has no texture while the picture is still loading.
- Nothing is released by the screen: the art's memory budget evicts textures. When the game makes a new device, the
  overlay ends the old device's `SelectionArt` (`SetMenuArt(nullptr)`, then destroys it) before making the new one's.

Pictures a screen makes itself (pixels it has read from game memory or decoded itself), as the picker's store
(`SfxtPictures`, which the overlay keeps as `overlay::Pictures()`) does:

- `overlay::Device()` is the device. Make the textures `D3DPOOL_MANAGED` so a Reset keeps them.
- Release every one of them when `overlay::DeviceGeneration()` changes.
- Both may be used only on the game thread, inside a frame.

Room on screen: ImGui lays out in the game's backbuffer pixels (`ImGui_ImplWin32_SetRenderSize`), so
`ImGui::GetMainViewport()` is the whole picture.

- An embedded selection screen draws inside the shell's page (`GameMenu`'s body and detail pane).
- A page that lays out its own list and pane (SFxT's gem pages, `EMBER_GEMS.md`) is one `GameMenu` body: it places every
  row itself (`PressEntry`, so the pad moves by where rows are drawn), cuts its pane from the right of the body (two fifths
  of it), and leaves the cursor where the body started. Rows that scroll live in the body's own child region, which brings
  the focused row into view when the focus moves. Its saving state goes in `GameMenu::headerChips`, beside the title.
- A screen that needs the whole picture draws on the viewport or the foreground draw list.

## Input ownership

- **The game's menu pads.** `game::MenuPadHold` asks `HoldsMenuPads` (SfxtShell) in each pad update, before the game's
  menus read the pads.
  - The pads are held while `MenuPads` holds them: the shell is shown, or an open has been asked and not yet answered.
  - They are also held at a main menu that a room or a match locks (`input::NativeMenuLockFor`), shown or not.
  - Start on the menu's XInput pad asks for the shell in that same update, so the press, which is also the game menu's
    confirm, never reaches the game menu.
  - The keyboard is one of the pad manager's devices, so its menu presses are held too.
- **The keyboard and mouse.** They are Ember's while the shell is shown and the window has the focus, or while the F9
  window is open. `HandleOverlayMessage` swallows them, but key releases still reach the game. At a locked main menu,
  key presses never reach the game.
- **F10** belongs to Ember wherever the shell can show. Start on the pad opens the shell at the main menu.
- **Pads Ember reads.** Ember's menus read the four XInput slots as the game last read them (`pads/PadRecord`), so
  they see what the game sees. The menu's device is the slot pressed last, else the first connected slot, else the
  keyboard. Its directions (D-pad or left stick) and its A, B, Start and View go through the runtime's menu sample
  (`Input::ReadController`).
- **The controller layer (the library's `common/XInputLayer`; SFxT's hook site in src/pads).** SFV Ember's model:
  SDL3 runs on a thread of its own (`common/XInputLayerThread`, in `ember_sdl_pads`) and
  reads every pad the game does not read through XInput itself (a PlayStation or Switch pad, a stick in its PlayStation
  or DirectInput mode). The library's `Slots` places each in an XInput slot no real XInput pad holds.
  - The sidecar patches SFTK.exe's imports in `DllMain`, before the game's input driver starts: `XINPUT1_3.dll` #2, #3
    and #4 (GetState, SetState, GetCapabilities) answer a layer slot from `common/XInputLayer`, and every read is recorded
    for Ember's menus. A layer slot reads as a wired gamepad (never an arcade stick, whose right stick and triggers the
    game reads differently).
  - `DINPUT8.dll!DirectInput8Create` waits for the layer to place the pads (at most 3 s), then hands the game the
    library's `DirectInputFilter`, which hides the DirectInput copy of every pad the layer serves. The game enumerates
    its DirectInput devices once, at the input driver's start, so a copy hidden there never becomes a game device.
  - The title's fast boot pick (`Match.cxx`, `fastboot::PadsPlaced`) waits until the layer has settled and the game
    has read every slot once more, then gives player 1 the slot pressed last.
  - `controllerLayer` in Ember's settings (on by default) turns the layer off; the game then reads its pads as before.
  - Not served: a stick SDL cannot map stays a DirectInput device, which the game plays with and Ember's menus cannot
    read. The Controllers page's button layouts are SF4's alone (`SettingsFeatures::padLayer` stays off, as in SFV).

## What M3 and later must connect

- `Battle::Enter` reads the room's match and builds its `BattleLaunch` (`src/ember/RoomLaunch`, M3 W3); since package A3
  `RoomBattle` plays it as a netplay battle (`NetplayBattle`: endpoints, `BindRuntimeInput`, `ReleaseRuntimePortToGgpo`,
  the result on a confirmed frame, `Sample` and the telemetry) and `SfxtVerification` compares the checkpoints.
- The developer pair (F9) still runs on the sidecar's globals beside the shell. It goes when `RollbackSession` takes the
  battle.
- Leaving at the game's exit (M3 W3): `EmberHost` leaves the room and stops the helper on `WM_CLOSE` and in a detour of
  `ExitProcess`, which the game's own Quit ends in (docs/design/EMBER_MATCH_FLOW.md, "The game's exit").
- The launcher: `ember::launch::*` (`src/launcher/SfxtLaunch.cxx`) once the library's launcher replaces `SfxtLauncher`.
  That brings a first-start player name and the update check (the helper already starts with the sidecar, in DllMain
  once its hooks went in, while the game boots: `EmberHost` `StartEmberHelper`). The package script
  (`scripts/package.ps1`) must then ship `sf4-net.exe` (from `scripts/build-helper.ps1`) and `assets\input` and
  `assets\flags` (the `SfxtShellAssets` target).
- The game's own pictures (fighters, stages) for `SelectionArt`, the menu backdrop file, the battle HUD's measurements,
  and DirectInput sticks for Ember's menus.

## The shell's features against SFV Ember 0.2.0 (audit 2026-12-04)

What SFV Ember 0.2.0 (`D:\sf4-wt\sfv-020\src\ember`) wires through the library's seats and capabilities, and where SFxT
stood on 2026-12-04. "Proven" means seen in a two-copy run on the laptop (`EMBER_NETPLAY_RUNS.md` part 9); "off" means a capability
left false on purpose, with the reason in the file named. Historical audit from 2026-12-04 after the training and review merges; rows where SFxT has since moved on are annotated with their 2026-12-16 status.

| Feature | SFV 0.2.0 | SFxT | Next |
|---|---|---|---|
| Fight chat: feed, message box, F1-F4 quick lines | `SfvFightChat.cxx`, `SfvShell.cxx` (seat, keys, box closed on focus loss and detach) | wired and proven (`src/ember/SfxtFightChat`, the overlay's `takesMessage`/`holdsKeys`/`released` hooks): an open box holds the menu pads, and a copy's GGPO input record shows the typed keys' pad words with the box closed and none while it is open | none |
| Fight chat: pad chord (View + direction) | `UpdateFightChatPad` (holds the chord's directions) | wired; the quick lines proven with a virtual pad, the hold unproven: `fightchat::PadUpdate` samples it, `NetplayBattle::SetLocalHold` takes the directions out of the fight's local input while it is held, as SFV holds them (View itself still reaches the fight: SFxT's View bit in the pad word is not named) | a pad run |
| Mute, silenced, warnings, notice pages, rate limits | library only (`ui/ModerationGate`, `netplay/Moderation`) | mute proven (room chat); silencing and warnings need the bridge's moderation and were not exercised; no rate notice seen (a burst is queued one message at a time, as in SF4) | a bridge-side check |
| In-fight netplay notices (stall, unstable link, countdown, hard notices) | `SfvHud.cxx` `DrawMatchNotice` without the strip | wired, unproven (abf23bc2 `DrawFightNotice`): before, `PushAlert` reached only the shell's status line | an impaired-link run |
| Match strip (names, ping, delay, rollbacks) | `DrawSfvMatchHud` | 2026-12-04: not wired. 2026-12-16: wired (`DrawMatchHud` in `SfxtShell.cxx`, `kBattleHud` in `SfxtProduct.cxx`) | none |
| Spectating | `caps.spectators`, watcher streams | 2026-12-04: off. 2026-12-16: wired for 1v1 (`caps.spectators` in `SfxtGame.cxx`, `src/ember/RoomWatch.cxx`; 2v2/team games stay unspectated) | 1v1 only |
| Replays and shared replays (with the winner) | `SfvReplays.cxx` | 2026-12-04: off. 2026-12-16: wired (`SfxtReplaysService` in `SfxtGame.cxx`, `*.sfxtreplay` in `SfxtProduct.cxx`, Archive/shared replays, playlist, video export, seek, meter and takeover) | none |
| Rematch in place | `rematchInPlace`, held WIN frames | on (`SfxtCatalog.cxx`, `RoomBattle.hxx`; docs/design/EMBER_MATCH_FLOW.md "Rematch in place") | built: the WIN held under rollback, the game's own Restart |
| Player card, mastery (FP/AP), ready timers, room notices (kick, closed) | library | wired; FP/AP (`SfxtLocale.inc`) and idle stamps shown; 2026-12-04 kick-notice bug when the shell was away was fixed in library `c7e5e321c` (`EMBER_NETPLAY_RUNS.md`) | none |
| Rank names and emblems | `SfvRanks`, `LeagueImage` | 2026-12-04: not wired. 2026-12-16: wired (`rankingClasses = sfxte::ranks::kBattleClasses` in `SfxtProduct.cxx`, Battle Classes D to Grand Master with emblems) | none |
| Controller layouts / button setup | stubs (same as SFxT) | stubs (`SettingsFeatures::padLayer` off; device handoff only) | design |
| Update offer | release repository | 2026-12-04: off. 2026-12-16: wired (`Ember-Netplay-Org/SFXT-Ember-Netplay` in `SfxtProduct.cxx`, `SfxtLauncherUpdates` and `Updater.exe`) | none |
| Crash and desync report sending | launcher courier | 2026-12-04: off. 2026-12-16: wired in player builds (`DesyncCourier` in `Launcher.cxx`, `SfxtDesyncReporter.cxx`; disabled in `SFXT_LAB` builds; local `sfxt-crash.log` still kept) | none |
| Discord presence / invites, Steam identity | companion exe, Steam ticket | 2026-12-04: off. 2026-12-16: no companion; `SfxtSteam` reads the running client for a local public-room key, not an ownership ticket | Discord account linking remains separate |
| Random fighter follow | every game frame | wired (abf23bc2: every overlay frame, was only while the shell was shown) | none |
| Arcade winner keeps the fighter (picker cue) | `KeepsFighter` into the picker | not wired in the picker (the room enforces it) | a picker cue for a kept team (small design) |
| Banned stages | `caps.bannedStages` | off | the stand-in stage is a choice |
| Shortcut hint, menu backdrop (static), Online play, rooms, Arcade/King boards, tournaments' summons | library | wired (Online play, rooms, team seats and the units board proven) | none |
| Music, frame meter in matches | off in SFV too | off | none |
| Training: Home's Training row, Ember's Training select (the dummy's team), a room's Training while waiting, the call back with F10 and Go now (Enter or the pad's View), the pause menu's Character Select back to the select | `SfvTraining`, `SfvTrainingHost` | wired; Home's Training with the meter, wait-in-Training pairs (Setting diff 0), F10 back to the room and Go now (Enter) proven in pairs; the pause menu's Character Select and the pad's View unproven | a pad run |
| Training lab: recordings, playback, the dummy's reply, input history, frame data, hitboxes, the frame meter's HUD | `SfvTrainingLab`, library pages | wired (`SfxtTrainingBattle`, `SfxtTrainingLab`, `SfxtTrainingHost`, `SfxtTrainingLayer`); the meter shown; recording, playback and the reply from a pad, F5 to F8 proven (pad runs on `ember/training-2`) | done |
| "Ember is starting" at the main menu while the fingerprint or the helper is on its way | none (SFV's launcher starts the helper before the game) | wired (`SfxtShell` `Draw`, `runtime.ember_starting`) | none |

Settings rows the library offers to every game though SFxT has nothing behind them (Match HUD panel, HUD name offset,
Training auto ready, Save watched replays, Share replays, Watched picture, Send problem reports): a library gating fix,
described for main.
