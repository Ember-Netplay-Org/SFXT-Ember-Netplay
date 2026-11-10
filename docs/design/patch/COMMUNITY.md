# What SFxT PC players want fixed (research, 2026-11-08)

Sources were read on 2026-11-08. PCGamingWiki was read through its MediaWiki API, since the page itself
returns 403 to bots. SteamDB asked not to be queried, so its dates are quoted as PCGamingWiki cites them.
"Data" means files beside the exe can fix it (lua, emz, cfg, ini). "Code" means it needs the exe's
behaviour changed, in memory or on disk. "Ember" means the Ember sidecar, launcher or xlive does it.

## Where the PC game stands

- **v2013 (1.08)**: the last balance update reached PC on April 22, 2013 through Steam and GFWL
  ([Softpedia](https://games.softpedia.com/blog/Street-Fighter-X-Tekken-Patch-1-08-for-PC-Available-for-Download-on-April-22-346982.shtml);
  leaked early on Xbox.com: [EventHubs](https://www.eventhubs.com/news/2013/mar/28/official-v2013-patch-street-fighter-x-tekken-pc-unofficially-released/)).
  - SRK players who kept the old exe with the new data saw v2013 changes missing, such as grey damage on throws
    and life-recovery speed ([SRK archive](https://archive.supercombo.gg/t/sf-x-tekken-pc-update/148363?page=39)).
  - **So part of v2013 is in the exe.** Every exe in our census is a v2013 build, both linked on 2013-04-05
    (VERSIONS.md). The retail 1.0 exe is not.
- **Delisted**: the game left sale on November 9, 2021
  ([Capcom post](https://store.steampowered.com/news/app/209120/view/3108040880367324935)).
- **GFWL removed from the Steam build on May 29, 2025**
  ([PCGamingWiki](https://www.pcgamingwiki.com/wiki/Street_Fighter_X_Tekken), citing SteamDB).
  - No Steamworks online replaced it, so Steam players have no online play
    ([Steam thread](https://steamcommunity.com/app/209120/discussions/0/509577661714025780/),
    [Notebookcheck](https://www.notebookcheck.net/Capcom-strips-Games-for-Windows-Live-from-Street-Fighter-X-Tekken-and-Lost-Planet-2-crippling-multiplayer.1026765.0.html)).
  - GFWL saves were lost. DLC became usable for owners who had no CD key
    ([EventHubs 2025](https://www.eventhubs.com/news/2025/jun/01/gfwl-street-fighter-x-tekken/)).
  - Our Steam copy matches: its `xlive.dll` is Capcom's 31 KB offline stub, and the exe has `DLC::LoaderSteam`.
- **Going back to the GFWL build**: a guide restores the pre-removal build with
  `download_depot 209120 209121 3361013771048793733`
  ([Black_Mamba guide](https://steamcommunity.com/sharedfiles/filedetails/?id=3532253441)).

## The community patches

| Patch | By / when | What it does | Our copy |
|---|---|---|---|
| **Community Mod Patch v1.2** | Carlmundo, July 1, 2016; credits liljon042 and 2DGraphix (PS3 character port), Robhal (fixes, costumes), catspaw (PS3 lua decompiler), baoulettes ([Steam guide 649186874](https://steamcommunity.com/sharedfiles/filedetails/?id=649186874)) | Offline only; removes GFWL. Adds Cole, Mega Man, Pac-Man, Kuro and Toro, plus alternate costumes. A separate "Online Patch" fixed black screens and crashes and kept GFWL. Known bug: Mega Man's gun and Cole's amp sit in the wrong hand on player 2. | `cp12`: GFWL 1.4 exe, a dinput8 ASI loader and mod, a 51 KB XLive.dll, 3 lua files. The model/costume part of the patch is not in this extract. |
| **10th Anniversary Edition** (offline repack) | JaseC, 2022 ([guide 2546622560](https://steamcommunity.com/sharedfiles/filedetails/?id=2546622560)) | xlive.ini GamerTag. The extra characters load through a dinput8.dll hook (Proton needs `WINEDLLOVERRIDES='dinput8.dll=n'`). "Unknown" hangs when anti-aliasing is on. | – |
| **PC Complete Edition v1.1** (our "Community Fix v1.1") | PsychoblueSFxT, main developer Sokiee, with the XLLN team; announced September 12, 2026 ([video](https://www.youtube.com/watch?v=_hT8cX0aZ4M), [setup doc](https://docs.google.com/document/d/19kGxBiXwISv9U4lKbHRPFuSt7reww7WjuRwksVoL75M/edit)) | Pair Play fixed. Spectator desync after round 1 fixed. All console costumes unlocked. The PS3 characters play online with v2013 rebalancing and corrected effects. Online through XLLN (TCP 39001 or Radmin VPN). Ships as a full standalone folder (Google Drive / OneDrive, password-protected), not as a patch over Steam. | `fix11` (VERSIONS.md) |
| **XLiveLessNess (XLLN)** | Glitchy Scripts, LGPL-2.1 ([GitLab](https://gitlab.com/GlitchyScripts/xlivelessness)) | A GFWL replacement. Game fixes go in modules (`xlln-street-fighter-x-tekken.dll`, the quick patch JSON). Commits from July to October 2026 by "sokie" add content-store packs ("license, verify and serve the packs"), an overlay and session fixes. We think this is the Sokiee above, but have not verified it. | `fix11\XLiveLessNess` |

**The community's current standard is the Complete Edition v1.1 with XLLN.** It is what the SFxT Discord
plays online. No public tournament ruleset says so explicitly. Before May 2025 the standard was the GFWL
Online Patch.

- **Hub**: the SFxT Discord (https://discord.gg/BGK6GTa), run by Psychoblue and SaltLevelsMax, with Phantom
  Striker credited ([guide 2940573164](https://steamcommunity.com/sharedfiles/filedetails/?id=2940573164)).
- **Events**: "SFXT Discord Tourney" ([YouTube](https://www.youtube.com/watch?v=z8hHCw8TiCg)).
- **Other ways online**: Parsec ([thread](https://steamcommunity.com/app/209120/discussions/0/597402121489370369/)),
  RPCS3 netplay, and our own [SFXT-Ember](https://github.com/FRaccie/SFXT-Ember).

## What players want, and what kind of fix each is

| Want / problem | Source | Kind of fix | Where Ember stands |
|---|---|---|---|
| Play online at all (GFWL dead, Steam online gone since 2025) | above | Code | Ember: rollback netplay, rooms (the project itself) |
| Everyone on the same version and data (v2013, same characters and costumes) | the community's move to one Complete Edition folder | Data | **The Ember SFxT Patch** (EMBER_PATCH.md) |
| The PS3/Vita characters (Cole, Mega Man, Pac-Man, Kuro, Toro) with v2013 balance and correct effects | Complete Edition video | Data: const.lua, regulation .bac/.bcm, models, UI | Patch E1 brings the Fix v1.1 data |
| Mega Man's gun / Cole's amp in the wrong hand on P2 (old 1.2 patch) | guide 649186874 | Data (fixed in the Complete Edition's newer port, by its video) | Patch E1 |
| All DLC characters and costumes, including console costumes PC never got | guides 2940573164, PCGamingWiki | Data (unlock flags, costume 03 files) **and** code (licence checks: Steam ownership or GFWL content licences) | Data: Patch E1. Licences: decided, everything unlocked for everyone; Ember's xlive answers on the GFWL exe, the Steam exe is still a work item (EMBER_PATCH.md) |
| Gems: the competitive scene uses default gem loadouts only | guide 2940573164 | Rules / room option | Proposal: a room setting "default gems" forced through the match Request's gem ids (code, sidecar) |
| Spectator desync after round 1; Pair Play broken | Complete Edition video, guide 2940573164 | Code (the XLLN quick patch byte for spectators) | Not needed: Ember does not use the game's GFWL spectating; Ember spectating is future work |
| Minimizing mid-match desyncs (GFWL) | guide 2940573164 | Code | Ember: the sidecar keeps simulating; a pause/focus policy belongs in the room |
| Crash scrolling over DLC characters online | guide 2940573164 | Code/data (licence state) | Watch in tests with the overlay |
| Frame rate: the game speeds up above 60 FPS; stutter, slow motion after v2013, ShadowPlay stalls | [PCGamingWiki](https://www.pcgamingwiki.com/wiki/Street_Fighter_X_Tekken), [thread](https://steamcommunity.com/app/209120/discussions/0/846958724742967488/), guide 649186874 | Config (`config.ini` `FrameRate=FIXED`, Vsync off, drivers) and code (frame pacing) | Ember's pacing controller paces netplay frames (`common/sf4e__PacingController`) |
| Borderless window, ultrawide (not supported) | PCGamingWiki | Code (window, projection) | Proposal: a sidecar borderless option, as SF4 Ember has (`src-borderless`) |
| Controller: Select and Start cannot be remapped; the first start needs a keyboard for GFWL | PCGamingWiki | Code (input) / config (`default_input.ini`) | GFWL sign-in is gone with Ember's xlive. Remapping is a proposal (sidecar pad map) |
| Input lag | no SFxT-specific source found | – | Measure before claiming anything |
| Saves (no Steam Cloud; GFWL saves lost in 2025) | PCGamingWiki, EventHubs 2025 | – | Out of scope; Ember's saves note is `docs/design/online/SAVES.md` |
| Steam Deck / Linux: the extra characters need the dinput8 override; DXVK HUD black screen report | guide 2546622560, [issue](https://github.com/danfromtico/autorun/issues/8) | Config | Patch E1 needs no dinput8 hook: files only, served by the sidecar inside Proton |

## Licensing and Capcom's stance

- XLLN is LGPL-2.1. Neither Carlmundo nor Psychoblue/Sokiee published redistribution terms we could find.
  The Complete Edition is a whole game folder behind a password, which is a grey area. We do not ship it or
  any part of it.
- Capcom (CEDEC 2023, Taro Yahagi): "for the purposes of anti-cheat and anti-piracy, all mods are defined as
  cheats" ([VGC](https://videogameschronicle.com/news/capcom-programmer-says-mods-should-be-blocked-as-theyre-no-different-than-cheating)).
  We found no SFxT-specific takedown. Capcom has tolerated fan work before (Street Fighter X Mega Man), but
  that is weak evidence.

## Not verified

- Any public file list of the 1.2 patch or the Complete Edition. Our file-level facts come from our own copies
  (VERSIONS.md).
- Whether "sokie" (XLLN commits) is "Sokiee".
- Which version tournaments require.
- An SFxT input-lag fix, a dgVoodoo/DXVK guide, or any anti-cheat issue: none found.
