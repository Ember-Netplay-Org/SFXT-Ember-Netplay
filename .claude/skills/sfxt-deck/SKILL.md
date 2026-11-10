---
name: sfxt-deck
description: Install, run and test SFxT Ember on the Steam Deck (SteamOS, Proton) at deck@192.168.0.112, including the Steam shortcut with the SFxT Ember icon and art. Use for Deck/Linux install work and Deck matches.
---
# Steam Deck

- `deck@192.168.0.112`, reached from PowerShell through WSL: `wsl -e ssh -o BatchMode=yes deck@192.168.0.112 '<bash>'` (Linux side: bash is fine there).
- Game copies: Community Fix v1.1 at `~/Games/sfxt-community` (fc1d9604), Steam app 209120 (e1b987b6). Ember 1.0 install: `~/Games/SFxT-Ember`, Steam entry "SFxT Ember Netplay" (Proton Experimental). `~/Games/sfxt-community-bin` is an old Ember build folder, not a game. The Deck is on DHCP: if .112 does not answer, find it by its ssh host key.
- Install model (from SF4 Ember's Linux line, worktree `C:\Users\FRaccie\source\repos\ember-build\src-linux`): `scripts/install-linux.sh` finds Steam (native, Flatpak, Snap), the library holding the game and its Proton prefix (`steamapps/compatdata/<appid>/pfx/drive_c`), unpacks the Ember package there; `scripts/steam-shortcut.py` writes `shortcuts.vdf` (Steam must be closed) with the Proton tool, the square icon (Deck left bar, list view), grid wide/portrait, hero and logo. SFxT's Steam app id is 209120; a Community (non-Steam) install runs as a non-Steam shortcut.
- Everything Ember ships must run inside the one Proton prefix: the launcher (suspended start, import redirect), Ember's xlive.dll, the sidecar, sfxt-bridge.exe. Expect Wine differences in Winsock, named pipes, job objects and the D3D9 overlay (DXVK).
- Starting a game over ssh needs the Deck's desktop/game session; prefer `steam steam://rungameid/<shortcut id>` from the logged-in user, or ask the user to start it.
- Logs inside the prefix: `.../pfx/drive_c/users/steamuser/AppData/Roaming/sfxt/sfxt.log`.
- Do not change Steam settings or uninstall anything; back up `shortcuts.vdf` before writing it.

## Release check (package DECK): install, boot, one online room against the test PC
From the repo root on DEV, in PowerShell, after `scripts\build.ps1` and `scripts\package.ps1` (no game runs on DEV).
`$D` runs bash on the Deck. The install closes and restarts the Deck's Steam (owner's go needed: it is a Steam
change); everything before step 3 is read-only.
```powershell
$v = (Get-Content out\sfxt\generated\version.txt -Raw).Trim()
# Bash over stdin; PowerShell's pipe adds CRLF, which tr takes out before the Deck's bash sees it.
function D([string]$bash) { $bash | wsl -e sh -c "tr -d '\r' | ssh -o BatchMode=yes deck@192.168.0.112 'bash -s'" }
# 1. Read-only: system, Steam, shortcuts, locate 209120, installer dry runs (Steam game and ~/Games copy).
wsl -e bash tests/linux/deck-check.sh deck@192.168.0.112
# 2. Copy the package and dry-run it on the Community copy (expect SFTK.exe "Community Fix v1.1 (fc1d9604)").
D 'mkdir -p ~/sfxt-ember-test && rm -rf ~/sfxt-ember-test/*'
wsl -e scp -o BatchMode=yes "dist/sfxt-ember-$v.zip" "dist/sfxt-ember-$v-SHA256SUMS.txt" deck@192.168.0.112:sfxt-ember-test/
D @"
cd ~/sfxt-ember-test && python3 -I -m zipfile -e sfxt-ember-$v.zip pkg
GAME=`$(find ~/Games/sfxt-community -maxdepth 3 -iname SFTK.exe -printf '%h' -quit)
bash pkg/linux/install-linux.sh --zip sfxt-ember-$v.zip --game-dir "`$GAME" --dry-run
"@
# 3. Install (writes the folder SFxT-Ember beside the game's folder, the one with SFTK.exe, and the "SFxT Ember
#    Netplay" shortcut; .bak kept). Note the RUNGAMEID and the Logs: line it prints; the sfxt.env below goes in
#    that SFxT-Ember folder ($E).
D @"
cd ~/sfxt-ember-test && GAME=`$(find ~/Games/sfxt-community -maxdepth 3 -iname SFTK.exe -printf '%h' -quit)
bash pkg/linux/install-linux.sh --zip sfxt-ember-$v.zip --game-dir "`$GAME" | tee install.txt
python3 -I pkg/linux/steam-shortcut.py list --steam ~/.local/share/Steam
"@
# 4. Single game to the main menu: start the entry in the Deck's session, wait ~60 s, read the logs.
D 'id=$(sed -n "s/^RUNGAMEID //p" ~/sfxt-ember-test/install.txt); DISPLAY=:0 steam -ifrunning "steam://rungameid/$id"'
D @'
L=$(sed -n 's/^Logs: \(.*\) (sfxt.log.*/\1/p' ~/sfxt-ember-test/install.txt)
tail -n 20 "$L/sfxt-launcher.log"; grep -E 'XLiveInitializeEx|XUserGetSigninState' "$L/xlive.log" | head
grep -E 'sidecar: (multi-instance|data dir)|online: native item|menu: the main menu takes input|dialog:|notice:' "$L/sfxt.log"
'@
```
Pass for step 4: the launcher log has `game Z:\...\SFTK.exe`, `patch: ... lined up`, `xlive: Ember's ...`,
`started <pid>`; xlive.log has `XLiveInitializeEx` and `XUserGetSigninState ... -> 2`; sfxt.log has `online: native
item (xlive Ember v<k>)` and `menu: the main menu takes input`. Close the game (`pkill -f 'SFTK\.exe'`) after.

One online room, Deck hosting, the test PC joining over the bridge (take `D:\sfxt-re\tmp\testpc.lock` first, skill
`sfxt-testpc`; the test PC runs the same package's Windows files from `E:\GAMES\sfxt-bin\deck-2p\`):
```powershell
# Deck: host, bot on the pad, Ready by itself, bridge log on (sfxt.env beside the launcher), then start the entry.
D 'E=$(sed -n "s/^\(Installing to\|Updating\) //p" ~/sfxt-ember-test/install.txt); printf "SFXT_ROOM=host\nSFXT_ROOM_AUTO_READY=1\nSFXT_BOT=1\nSFXT_BRIDGE_LOG=1\n" >"$E/sfxt.env"'
D 'id=$(sed -n "s/^RUNGAMEID //p" ~/sfxt-ember-test/install.txt); DISPLAY=:0 steam -ifrunning "steam://rungameid/$id"'
$ticket = D 'L=$(sed -n "s/^Logs: \(.*\) (sfxt.log.*/\1/p" ~/sfxt-ember-test/install.txt); for i in $(seq 90); do t=$(sed -n "s/.*online: room ticket \([^ ]*\).*/\1/p" "$L/sfxt.log" | tail -n1); [ -n "$t" ] && echo "$t" && break; sleep 2; done'
# Test PC: unzip the package, write run.cmd with the ticket, start it in the console session.
wsl -e scp -o BatchMode=yes "dist/sfxt-ember-$v.zip" fraccie@192.168.0.189:E:/GAMES/sfxt-bin/
@"
`$d = 'E:\GAMES\sfxt-bin\deck-2p'; Remove-Item -Recurse -Force `$d -ErrorAction SilentlyContinue
Expand-Archive 'E:\GAMES\sfxt-bin\sfxt-ember-$v.zip' `$d
Set-Content "`$d\run.cmd" "set SFXT_ROOM=join:$ticket``r``nset SFXT_ROOM_AUTO_READY=1``r``nset SFXT_BOT=1``r``nset SFXT_BRIDGE_LOG=1``r``n```"`$d\sfxt-ember-launcher.exe```" --game ```"F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken```""
`$a = New-ScheduledTaskAction -Execute "`$d\run.cmd"; `$p = New-ScheduledTaskPrincipal -UserId fraccie -LogonType Interactive
Register-ScheduledTask SfxtDeck2p -Action `$a -Principal `$p -Force | Out-Null; Start-ScheduledTask SfxtDeck2p
"@ | wsl -e ssh -o BatchMode=yes fraccie@192.168.0.189 "powershell -NoProfile -Command -"
# After ~3 minutes: the battle lines on both sides.
D 'L=$(sed -n "s/^Logs: \(.*\) (sfxt.log.*/\1/p" ~/sfxt-ember-test/install.txt); grep -E "lobby: (armed|in the Endless lobby|hooks: (fallback|gave up))|e2e: battle|net: online battle .* cancelled|DESYNC|path to" "$L/sfxt.log"'
'Select-String -Path $env:APPDATA\sfxt\sfxt.log -Pattern "lobby: in the Endless lobby|e2e: battle|cancelled|DESYNC|path to" | % Line' | wsl -e ssh -o BatchMode=yes fraccie@192.168.0.189 "powershell -NoProfile -Command -"
```
Pass: both logs have `lobby: in the Endless lobby as host|guest`, `e2e: battle 1 start: members 2 ... netcode ggpo`,
`e2e: battle 1 over: ...` and a summary with `"desync":-1`; no `cancelled` and no `DESYNC`. Then clean up: on the
test PC `Stop-Process -Name SFTK -Force; Unregister-ScheduledTask SfxtDeck2p -Confirm:$false`, on the Deck
`pkill -f 'SFTK\.exe'` and remove that `sfxt.env`, delete `testpc.lock`, bring both `sfxt` log folders back to
`D:\sfxt-re\tmp\e2e-runs\<stamp>-deck2p\`.

- Waiting for the game from ssh: match with `pgrep -f '[S]FTK.exe'` so pgrep does not find its own ssh command line.
