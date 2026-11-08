---
name: sfxt-deck
description: Install, run and test SFxT Ember on the Steam Deck (SteamOS, Proton) at deck@192.168.0.178, including the Steam shortcut with the SFxT Ember icon and art. Use for Deck/Linux install work and Deck matches.
---
# Steam Deck

- `deck@192.168.0.178`, reached from PowerShell through WSL: `wsl -e ssh -o BatchMode=yes deck@192.168.0.178 '<bash>'` (Linux side: bash is fine there).
- Existing copy: `~/Games/sfxt-community-bin`, Steam shortcut "SFxT Community (sidecar)".
- Install model (from SF4 Ember's Linux line, worktree `C:\Users\FRaccie\source\repos\ember-build\src-linux`): `scripts/install-linux.sh` finds Steam (native, Flatpak, Snap), the library holding the game and its Proton prefix (`steamapps/compatdata/<appid>/pfx/drive_c`), unpacks the Ember package there; `scripts/steam-shortcut.py` writes `shortcuts.vdf` (Steam must be closed) with the Proton tool, the square icon (Deck left bar, list view), grid wide/portrait, hero and logo. SFxT's Steam app id is 209120; a Community (non-Steam) install runs as a non-Steam shortcut.
- Everything Ember ships must run inside the one Proton prefix: the launcher (suspended start, import redirect), Ember's xlive.dll, the sidecar, sfxt-bridge.exe. Expect Wine differences in Winsock, named pipes, job objects and the D3D9 overlay (DXVK).
- Starting a game over ssh needs the Deck's desktop/game session; prefer `steam steam://rungameid/<shortcut id>` from the logged-in user, or ask the user to start it.
- Logs inside the prefix: `.../pfx/drive_c/users/steamuser/AppData/Roaming/sfxt/sfxt.log`.
- Do not change Steam settings or uninstall anything; back up `shortcuts.vdf` before writing it.
