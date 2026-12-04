SFxT Ember Netplay - TEST BUILD
===============================

Rollback netplay and rooms for Street Fighter X Tekken (PC), on Ember (the netplay of SF4 Ember and SFV Ember).
This is a test build: it can crash or desync. Nothing is sent anywhere by itself (see "Reports" below).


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

The first start asks for the game's folder (the one with SFTK.exe: your Complete PC Fix v1.2 copy) and remembers it;
Ember never picks a copy by itself, so with both a Steam install and the Community copy you always play the one you
chose. To play another copy, start it with that folder:
    sfxt-ember-launcher.exe --game "D:\Games\Street Fighter X Tekken"

Every player needs the same game files: the Complete PC Fix v1.2 (a Steam copy is lined up to it with
--patch-reference "<your Complete PC Fix v1.2 folder>"). The room tells you when another player's files differ.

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
Start "SFxT Ember Netplay" (the launcher); it starts the game. Starting the game from Steam starts it without Ember.
At the main menu Ember opens over the game ("Ember is starting..." shows for a moment the first time: its network is
starting); F10 opens and closes it anywhere, Start on a pad at the main menu. The game's LIVE Battle item opens Online
play.

Your team: Ember's picker (the team page) holds your point and partner, their costumes and colours (the game's own,
the console colours and your Customize colours, shown on the fighter as it looks), and the stage. A stage with more
than one floor plays on All floors (the game's rule: the next floor after a round won by KO) unless you choose one.

Under "Online play": create a room and send its code or link, or join one. In a room you sit at a table (Classic
tables, or an Arcade or King of the hill floor) and press Ready; the match starts the game's Versus with both teams
and the stage, under Ember's rollback netcode. Your input delay is in Settings (Auto, or a fixed delay); a change
applies at the next Ready. In a match you can chat: the chat box opens over the fight, and F1-F4 send quick lines
(on a pad: View with a direction).

Training: Home's Training row opens Ember's Training select (your team and the dummy's), then the game's Training
with Ember's lab over it: F6 (or View held, then Start) opens its controls, F7 records the dummy, F8 plays it back, F5
hides the meter and the input display. In a room you can wait in Training: when your opponent sits down, Ember calls
you back (Enter, or the pad's View, goes at once; F10 goes back to the room at any time). The pause menu's Character
Select goes back to Ember's Training select.


NETWORK
-------
Ember's network helper (sf4-net.exe, beside the launcher) starts with the game and carries rooms and matches over
UDP: directly between players when the two networks allow it, else through Ember's relays. Windows may ask once to
let sf4-net.exe through the firewall: allow it on private networks for direct connections; without it matches still
work through a relay (slower). sfxt.log names the path each match takes.


YOUR FILES
----------
Your logs are in %APPDATA%\sfxt (type that in Explorer's address bar):
    sfxt.log           the game's log: include it when you report a problem (sfxt.prev.log is the run before)
    sfxt-launcher.log  the launcher's
Ember's settings, your picks and your costume pictures are in the SFxTEmber folder beside the launcher.


REPORTS
-------
Nothing is uploaded. When the game crashes or a match desyncs, sfxt.log says so (a "crash:" or "hang:" line, the
checkpoint that differed); send that log with your report.


UNINSTALL
---------
Installer: uninstall "SFxT Ember Netplay" from Windows' Apps & features.
Zip: delete its folder. %APPDATA%\sfxt holds your logs; delete it too if you want them gone.


Street Fighter X Tekken is (c) CAPCOM. TEKKEN is (c) Bandai Namco Entertainment. This project is not affiliated with
or endorsed by either.
