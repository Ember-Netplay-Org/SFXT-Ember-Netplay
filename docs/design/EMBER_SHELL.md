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
| `ember::Catalog()` (`common/GameCatalog.hxx`) | `src/ember/SfxtCatalog.cxx` | 55 fighters. The codec (`SfxtPick`) for `validPick`/`normalizePick`. Every fighter is an Ultra choice (the partner). The `lineup` a pick shows is the team, point then partner (`ShownTeam`), so a seat, a cabinet, a Members row and a post-match row show both faces and the caption names both (the library's team seat, its `docs/design/TEAM_SEAT.md`). Versus stages packed `stage * 4 + floor`; Random (255) resolved by P1's roll to a stage, then a floor. Rounds {1,3,5,7} of {30,60,99} s. No editions, no rematch in place. |
| `ember::game::Game()` (`sf4e/sf4e__GameAdapter.hxx`) | `src/ember/SfxtGame.cxx` | Every capability off but the shortcut hint. `NoTraining`, `NoReplays`, `NoThemes`, `NoMusic`. `Battle::Enter` returns `Rejected(UnsupportedMatch)`. Input is XInput (`SfxtPads`) plus the keyboard. Preferences use the library's `SettingsWriter`. |
| `GameState::BuildId` | `SfxtGame.cxx` `ReadBuildId` | `sfxt/<version>/<hash>`, where the hash covers the exe build, the game data fingerprint (`sfxt/GameData`) and the roster fingerprint. |
| `ember::ShellGame` (`sf4e/sf4e__ShellHost.hxx`) | `src/ember/SfxtShell.cxx`, forwarding the pick to `SfxtPicker` (`src/ember/SfxtSelectionScreen.cxx`) | `FillView` (build, Ready at the main menu; the pick's fields are the picker's), `StepSelection` (Ultra steps the partner, Color the point's colour), `AddPick`, `DrawSelection`. |
| `ember::GameTick` (`sf4e/sf4e__RuntimeTick.hxx`) | `src/ember/EmberHost.cxx` | Nothing yet. The game updates itself. |
| Pick labels (`ui/SelectionLabels.hxx`), `SelectionArt` members (`ui/SelectionArt.hxx`) | `src/ember/SfxtSelection.cxx` | Names and numbers; the partner by name. A fighter's portrait and figure are their face from the game's select screen (the partner's too, beside the point's on the shared screens), a stage its picture's card, from the picker's store (`overlay::Pictures()`, `SfxtPictures`). |
| `session::MakeBattleVerifier`, `music::Tracks`, `selection::IsSelectionAssetPath` | `src/ember/SfxtLinkSeams.cxx` | A verifier with nothing to compare, no tracks, no packaged selection files. |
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
- `src/ember/SfxtPickStore`: the team and stage, kept in `SFxTEmber\sfxt-pick.json` by fighter and stage codes.

## A presented frame, in order (game thread: the sidecar turns the game's render thread off)

1. `game::D3D9Hooks` hands the frame over from Present. When Present stopped passing the hook, it does this from the
   frame end instead (`FrameEnded`, called by the sidecar's limiter hook).
2. `EmberHost::Frame`:
   1. The sidecar's `NetplayFramePump` (the legacy pair's GGPO idle, pings, F8 frame times).
   2. The first time the main menu takes input (`MainMenuTakesInputNow`) and the build id is ready, the runtime starts.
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
- **Pads Ember reads.** The menu's device is the first connected XInput pad, else the keyboard. Its directions (D-pad or
  left stick) and its A, B, Start and View go through the runtime's menu sample (`Input::ReadController`).
  DirectInput sticks drive only the game's own menus for now.

## What M3 and later must connect

- `Battle::Enter` (`SfxtGame.cxx`): read the room's match (`RuntimeSession::netplay->client._lobbyData` and
  `_matchData`), decode both picks with `picks::FromPick`, take the stage and the rules, and arm a `BattleLaunch`
  (`game/VersusLaunch`) that enters Versus from the main menu. Return `Entered`. Return `Rejected` with the refusal's
  reason for a team or stage the codec refuses.
  - Then the rest of `Battle`: `OnSessionSynced`, `Live`, `Retire`/`Abort`/`Fail` as the battle's way out, the result,
    `Sample`, and the telemetry.
  - Also `RoomBattle` (endpoints, `BindRuntimeInput`, `ReleaseRuntimePortToGgpo`, `NotifyRuntimeBattleLoaded`, the
    result), `SfxtVerification`, and `GameTick::PollBattle`.
- The developer pair (F9) still runs on the sidecar's globals beside the shell. It goes when `RollbackSession` takes the
  battle.
- Leaving at the game's exit: `EmberHost` leaves the room and stops the helper on `WM_CLOSE`, but SFxT ends through
  its own Quit (ExitProcess), and the compositor's close request does not reach the game as `WM_CLOSE` under Proton. A
  room is therefore not told this copy left when the game quits from its menu; the helper still ends with the game
  (its job). The game's exit path needs a hook of its own.
- The launcher: `ember::launch::*` (`src/launcher/SfxtLaunch.cxx`) once the library's launcher replaces `SfxtLauncher`.
  That brings the helper started by the launcher, a first-start player name and the update check. The package script
  (`scripts/package.ps1`) must then ship `sf4-net.exe` (from `scripts/build-helper.ps1`) and `assets\input` and
  `assets\flags` (the `SfxtShellAssets` target).
- The game's own pictures (fighters, stages) for `SelectionArt`, the menu backdrop file, the battle HUD's measurements,
  and DirectInput sticks for Ember's menus.
