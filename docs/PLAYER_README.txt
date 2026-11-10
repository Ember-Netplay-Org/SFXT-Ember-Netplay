SFxT Ember Netplay - TEST BUILD
===============================

Rollback netplay and private rooms for Street Fighter X Tekken (Steam, PC).
This is a test build: it can crash or desync. Crash reports are sent automatically (see "Reports" below).
Rooms hold up to four players, winner stays: two play, the others wait their turn.


INSTALL
-------
Installer: run sfxt-ember-<version>-setup.exe. It installs into its own folder (no administrator needed) and adds
"SFxT Ember Netplay" to the Start menu. Nothing is put in the game's folder.

Zip: extract every file into a folder of your own (not the game's folder) and start sfxt-ember-launcher.exe.

The launcher finds the game through Steam. If it does not, start it with the game's folder:
    sfxt-ember-launcher.exe --game "D:\SteamLibrary\steamapps\common\Street Fighter X Tekken"

Both players need the same game files: the Steam version as Steam installs it, or both the same patched copy.
The room tells you when the other player's files differ.

Portable folder (an option): with the game folder and Ember's folder side by side, Install-DropIn.ps1 (in the zip)
puts Ember's xlive.dll in the game folder in place of XLiveLessNess's, and starting SFTK.exe itself then starts Ember.
PORTABLE.md (in the zip) explains it, and what the game data must be first.

Antivirus programs can flag unsigned mods. If the game will not start, add an exception for Ember's folder.

Linux and Steam Deck: Ember runs under Proton, in the game's own prefix. Extract the zip anywhere and run
    bash linux/install-linux.sh
from that folder (or, on a Deck in Desktop Mode, double-click install-sfxt-ember.desktop from the releases page).
It finds Steam and the game, installs Ember beside it and adds "SFxT Ember Netplay" to the Steam library with its
icon and pictures. linux/LINUX.md has the details and the manual steps.


PLAY
----
Start "SFxT Ember Netplay" (the launcher), with Steam running; it starts the game. Starting the game from Steam starts
it without Ember. F10 opens and closes the room screen.

  Host a room          - your room's code goes on screen; "Copy code" puts it on your clipboard. Send it to the
                         players you want to play. A host can list the room publicly.
  Browse rooms         - the public rooms; pick one to join.
  Paste code and join  - copy a host's code, then press this.
  Ready                - pick your team (point and partner, costume, colour), then Ready. The first two in line
                         play: when both are ready, the match starts by itself. The winner stays and plays the
                         next in line; the loser goes to the back. While you wait, you can change your team.

A test build plays online for 7 days after it was built; then get the latest one from
    https://github.com/FRaccie/SFXT-Ember/releases


NETWORK
-------
Ember's bridge (sfxt-bridge.exe, started by the game) carries the room over UDP. Players on one network (LAN) talk to
each other directly; over the internet the room starts on a relay and switches to a direct path when the two
networks allow it. The host's room code and ticket carry its LAN addresses (never its public one), so a player on the
same LAN connects directly from the start.

Windows Firewall: the installer's task "Let the netplay bridge through Windows Firewall on private networks" adds one
rule for sfxt-bridge.exe (inbound UDP, private networks). It asks for administrator once (a UAC prompt for "Windows
Command Processor"); decline it and nothing else changes.
The rule lets in whatever sfxt-bridge.exe sits in Ember's folder, a folder your account can change, but only
inbound UDP and only on private networks: that is the accepted trade-off. The uninstaller removes the rule.
Without that rule (the zip, or the task left out), Windows may show "Windows Defender Firewall has blocked some
features of this app" for sfxt-bridge the first time you host or join, possibly behind the game's window:
    - tick "Private networks" and press "Allow access" (it asks for administrator): LAN players reach you directly;
    - "Cancel" makes Windows block the bridge's incoming traffic: rooms still work, but a LAN game can stay on the
      internet relay (slower). sfxt.log says which path a room is on: "path to ...: relay ... -> direct ..., rtt <n>
      ms" is each switch. To undo a Cancel, remove the sfxt-bridge block rules in "Windows Defender Firewall with
      Advanced Security" (Inbound Rules) and add the rule below.
Your network must be set to Private (Settings > Network & internet > your network > Private network) for a
private-network rule to apply. To add the rule by hand, from an administrator command prompt:
    netsh advfirewall firewall add rule name="SFxT Ember Netplay bridge" dir=in action=allow protocol=UDP profile=private program="<Ember's folder>\sfxt-bridge.exe"
Each copy of Ember in another folder needs its own rule: the rule names the program by its path.


YOUR FILES
----------
Your logs are in %APPDATA%\sfxt (type that in Explorer's address bar):
    sfxt.log           the game's log: include it when you report a problem (sfxt.prev.log is the run before)
    sfxt-launcher.log  the launcher's


REPORTS
-------
When the game crashes, a crash report (a minidump of the game's memory and sfxt.log) is sent to the developers' error
tracker. Problems such as a desync are reported too. To turn reports off, create an empty file named
sfxt-ember-no-reports.txt in %APPDATA%\sfxt.


UNINSTALL
---------
Installer: uninstall "SFxT Ember Netplay" from Windows' Apps & features.
Zip: delete its folder. %APPDATA%\sfxt holds your logs; delete it too if you want them gone.


Street Fighter X Tekken is (c) CAPCOM. TEKKEN is (c) Bandai Namco Entertainment. This project is not affiliated with
or endorsed by either.
