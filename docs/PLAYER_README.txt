SFxT Ember Netplay - BETA
=========================

Rollback netplay and rooms for Street Fighter X Tekken (PC), on Ember (the netplay of SF4 Ember and SFV Ember).
This is a beta: it can crash or desync (BETA_NOTES.txt says what to try and how to report). Nothing is sent
anywhere by itself (see "Reports" below).


INSTALL
-------
The game: SFxT Ember plays the Community "Complete PC Fix" copy (Community Fix / PC Complete Edition), not the Steam
copy. v1.2 plays online; v1.1 plays offline, and the launcher says so once. The 16 extra console colours under
Customize -> Color are added by Ember itself.

Zip: extract every file into a folder of its own and start sfxt-ember-launcher.exe. Nothing is put in the game's
folder.

Two mistakes to avoid:
- Never put Ember inside the game folder. There the game data cannot be lined up (data shows unknown, DLC stays
  locked). The launcher tells you when it runs from there: move Ember's folder out and start it again.
- Remove an older Ember from the game folder (its xlive.dll, ember.ini, SfxtSidecar.dll, sfxt-bridge.exe, ...).
  Started, an old copy cannot join the current rooms. The launcher moves Ember's files it finds there into
  ember-old-<date and time> in the game folder; delete that folder once the game runs.

Updating: when a new beta is out, Home offers it; Update now closes the game, installs it and starts SFxT Ember again.
Your settings and saves stay. Updating by hand still works: extract the new zip over your Ember folder. Never copy a
new version into the game folder.

The first start asks "Where is Street Fighter X Tekken?": choose the folder that holds SFTK.exe (your Complete PC Fix
copy). The launcher checks it at once, remembers it and starts the game; Ember never picks a copy by itself. When the
game cannot start from it (the folder moved, a drive not connected, the game closed at once), the launcher says what
went wrong and offers Try again and Choose another folder. To change the folder yourself, start
    sfxt-ember-launcher.exe --choose-game
(--game "<folder>" plays another copy for one start; add --remember-game to keep it.)

Your save: SFxT Ember keeps its own save and game settings, apart from the game played without Ember. The first start
asks once whether to copy the save you have into it; your original always stays where it is. A new save is made by the
game itself at the first start: fast boot answers the game's own questions on the way (Yes to "create new save
data?", No to the tutorial, OK to the unlock notices), so the game's menus never wait for you.

Every player needs the same game files (the Complete PC Fix v1.2); the room tells you when another player's differ.

Antivirus programs can flag unsigned mods. If the game will not start, add an exception for Ember's folder.

Linux and Steam Deck: not in this beta package.


PLAY
----
Start sfxt-ember-launcher.exe; it starts the game. Starting SFTK.exe by itself starts the game without Ember.
At the main menu Ember opens over the game ("Ember is starting..." shows for a moment the first time: its network is
starting); F10 opens and closes it anywhere, Start on a pad at the main menu. The game's LIVE Battle item opens Online
play.

Your team: Ember's picker (the team page) holds your point and partner, their costumes and colours (the game's own,
the console colours and your Customize colours, shown on the fighter as it looks), and the stage. A stage with more
than one floor plays on All floors (the game's rule: the next floor after a round won by KO) unless you choose one.

Under "Online play": create a private room and send its invitation (a code or link), or join one you were sent. Public
rooms are not open yet for SFxT: the Public rooms row and a Public room do not work in this beta. In a room you sit at a table (Classic tables, or an Arcade or King of the hill floor) and
press Ready; the match starts the game's Versus with both teams
and the stage, under Ember's rollback netcode. Your input delay is in Settings (Auto, or a fixed delay); a change
applies at the next Ready. In a match you can chat: the chat box opens over the fight, and F1-F4 send quick lines
(on a pad: View with a direction).

Black screen after minimising the game or clicking another program: the game's exclusive full screen does not come
back. If that happens to you, open Settings > Player and turn Borderless on: the game then fills the screen in a
window without a frame, over its monitor, and the picture no longer disappears. Borderless works whether the game's
own display option is full screen or windowed; while it is on, that option and Alt+Enter change nothing, and the game
keeps your own setting for when you turn Borderless off. The game's resolution option still works. It applies from
the next start. A game error now also says what went wrong instead of leaving a black screen.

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
    documents\CAPCOM\SFTK  Ember's own save, config.ini and input.ini
Ember's settings (with the game folder you chose), your picks and your costume pictures are in the SFxTEmber folder
beside the launcher.


REPORTS
-------
Nothing is uploaded. When the game crashes or a match desyncs, sfxt.log says so (a "crash:" or "hang:" line, the
checkpoint that differed); send that log with your report.


UNINSTALL
---------
Delete Ember's folder. %APPDATA%\sfxt holds your logs; delete it too if you want them gone.


Street Fighter X Tekken is (c) CAPCOM. TEKKEN is (c) Bandai Namco Entertainment. This project is not affiliated with
or endorsed by either.
