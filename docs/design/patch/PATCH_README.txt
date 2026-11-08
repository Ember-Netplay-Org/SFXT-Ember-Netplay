Ember SFxT Patch E1
===================

What it does
------------
Gives every Ember player the same game data: the Community Fix v1.1 (PC
Complete Edition v1.1) data the SFxT community plays, with the 12 DLC
characters unlocked, Cole, Mega Man, Pac-Man, Kuro and Toro, and the console
costumes. Your SFTK.exe is not touched. Your game folder is not touched: the
files your copy lacks go into a folder of Ember's own (patch\overlay), and
Ember's sidecar hands them to the game while it runs.

This package holds no game files. It holds Ember's tools, a list of the
target files (names, sizes, SHA-256 hashes) and three small deltas that are
built from the files you already have. The new content (the five PS3/Vita
characters, the console costumes, their menus and voices) comes only from a
copy of the Complete Edition v1.1 that you already have. Point the patcher at
it once.

On Windows
----------
1. Unzip this next to the Ember launcher (sfxt-ember-launcher.exe), so that
   SfxtPatch.exe and the patch folder sit beside it.
2. See where you stand:
      SfxtPatch detect --game "<your game folder>"
3. If you play from the Steam install, line it up once from your Complete
   Edition folder:
      SfxtPatch build --game "<Steam game folder>" --reference "<Complete Edition folder>"
   The launcher remembers the folder and checks the data at every start
   (the check takes about a second). You can also start the launcher once with
      sfxt-ember-launcher.exe --patch-reference "<Complete Edition folder>"
4. If you play from a Complete Edition / Fix v1.1 folder, there is nothing
   to do: it already is the target.

On the Steam Deck (SteamOS)
---------------------------
Ember runs inside the game's Proton prefix, and so does the launcher's
check. To build the overlay from desktop mode:
      python3 sfxt_patch.py build --reference ~/Games/<your Complete Edition folder>
(It finds the Steam install by itself; add --game "<folder>" if it does not.)
      python3 sfxt_patch.py detect
tells you what is lined up. Names on Linux are case-sensitive; the tool
finds the game's files whatever their case.

Optional: the Fix v1.1 exe bytes
--------------------------------
Only for the GFWL retail 1.4 exe (SHA-256 13d70093...). The Fix v1.1 exe is
that file with two bytes changed by the XLLN quick patch (allow several
copies of the game at once; spectator input from round 2). Ember does not
need them. If you want them:
      SfxtPatch exe-patch --game "<folder>"     (keeps SFTK.exe.ember-backup)
      SfxtPatch exe-restore --game "<folder>"   (puts the original back, checked)
The Steam exe is never patched.

Check your data
---------------
      SfxtPatch verify --game "<folder>"
hashes every file the game will read (overlay included). In a room, players
whose data differs see "Different game data".
