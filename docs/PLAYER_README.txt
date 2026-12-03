SFxT Ember Netplay - TEST BUILD
===============================

Rollback netplay and private rooms for Street Fighter X Tekken (Steam, PC).
This is a test build: it can crash or desync. Crash reports are sent automatically (see "Reports" below).
Rooms hold up to four players, winner stays: two play, the others wait their turn.


INSTALL
-------
The game: this Ember needs the Community "Complete PC Fix" v1.2 (Community Fix v1.2 / PC Complete Edition v1.2).
Only v1.2 plays online. Players on v1.1 update the game: get v1.2 from the Community Fix links, unpack it to a
folder of its own and start Ember with that folder (--game, below). The launcher says when it finds v1.1
("Complete PC Fix v1.1 found: Ember needs v1.2"); v1.1 still starts for offline play, and online rooms are closed to it.
What v1.2 changes: Cole's Pandora effects are as on PS3 and Mega Man's charged shot has its fire-ring effect. The
16 extra console colours under Customize -> Color are added by Ember itself (on the Complete PC Fix, not on Steam).

Installer: run sfxt-ember-<version>-setup.exe. It installs into its own folder (no administrator needed) and adds
"SFxT Ember Netplay" to the Start menu. Nothing is put in the game's folder.

Zip: extract every file into a folder of your own and start sfxt-ember-launcher.exe.

Two mistakes to avoid:
- Never put Ember inside the game folder. There the game data cannot be lined up (data shows unknown, DLC stays
  locked). The launcher tells you when it runs from there: move Ember's folder out and start it again.
- Remove an older Ember from the game folder (its xlive.dll, ember.ini, SfxtSidecar.dll, sfxt-bridge.exe, ...;
  a portable drop-in, below, keeps its xlive.dll and ember.ini). Started, an old copy cannot join the current
  rooms. The launcher moves Ember's files it finds there into ember-old-<date and time> in the game folder;
  delete that folder once the game runs.

Updating: install the new version over the old one, the same way (the new setup.exe, or the new zip extracted over
your Ember folder), or let the launcher that installed Ember update it. Never copy a new version into the game folder.

The launcher finds the game through Steam. If it does not, start it with the game's folder:
    sfxt-ember-launcher.exe --game "D:\SteamLibrary\steamapps\common\Street Fighter X Tekken"

Every player needs the same game files: the Complete PC Fix v1.2 (a Steam copy is lined up to it with
--patch-reference "<your Complete PC Fix v1.2 folder>"). The room tells you when another player's files differ.

Portable folder (an option): with the game folder and Ember's folder side by side, Install-DropIn.ps1 (in the zip)
puts Ember's xlive.dll in the game folder and keeps XLiveLessNess's as xlive.xlln.dll, and starting SFTK.exe itself
then starts Ember. Uninstalling puts XLiveLessNess back. PORTABLE.md (in the zip) explains it, and what the game data
must be first.

Antivirus programs can flag unsigned mods. If the game will not start, add an exception for Ember's folder.

Linux and Steam Deck: Ember runs under Proton, in the game's own prefix. Extract the zip anywhere and run
    bash linux/install-linux.sh
from that folder (or, on a Deck in Desktop Mode, double-click install-sfxt-ember.desktop from the releases page).
It finds Steam and the game, installs Ember beside it and adds "SFxT Ember Netplay" to the Steam library with its
icon and pictures. linux/LINUX.md has the details and the manual steps.


PLAY
----
Start "SFxT Ember Netplay" (the launcher), with Steam running; it starts the game. Starting the game from Steam starts
it without Ember. The main menu's online item opens Ember's screens; F10 opens and closes them anywhere.

Under "Online play":
  Create        - opens a room and shows its code. Send the code to the players you want; a room can also be
                  listed publicly. Rooms hold up to four players; others can watch.
  Join          - type or paste a host's code. The last room you joined is offered again.
  Public rooms  - the open rooms; pick one to join.

In the room: the game's own online lobby opens by itself, and the room board shows who is in and whose turn it is.
Press Ready when you want to play. 1v1 rooms run a line: the first two play, the winner stays, the loser goes to the
back. 2v2 rooms play four humans as the game's team battle. You pick your characters on the game's own select screen,
each player their own side. Your input delay is in Settings; a change applies at the next Ready.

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
