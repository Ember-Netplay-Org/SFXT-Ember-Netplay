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

Antivirus programs can flag unsigned mods. If the game will not start, add an exception for Ember's folder.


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
