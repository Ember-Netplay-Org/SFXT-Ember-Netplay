SFxT Ember Netplay - 1.0.1
============================

Rollback netplay and rooms for Street Fighter X Tekken (PC), on Ember (the netplay of SF4 Ember and SFV Ember).


INSTALL
-------
The game: SFxT Ember plays the Community "Complete PC Fix" copy (Community Fix / PC Complete Edition), v1.2, not
the Steam copy. v1.1 plays offline, and the launcher reminds you at each start. The 16 extra console colours under
Customize -> Color are added by Ember itself.

Zip: extract every file into a folder of its own and start sfxt-ember-launcher.exe. Nothing is put in the
game's folder.

Two mistakes to avoid:
- Never put Ember inside the game folder. There the game data cannot be lined up (data shows unknown, DLC
  stays locked). The launcher tells you when it runs from there: move Ember's folder out and start it again.
- Remove an older Ember from the game folder (its xlive.dll, ember.ini, SfxtSidecar.dll, sfxt-bridge.exe, ...).
  Started, an old copy cannot join the current rooms. The launcher moves Ember's files it finds there into
  ember-old-<date and time> in the game folder; delete that folder once the game runs.

Updating: when a new version is out, Home offers it; Update now closes the game, installs it and starts SFxT
Ember again. Your settings and saves stay. Updating by hand still works: extract the new zip over your Ember
folder. Never copy a new version into the game folder.

The first start asks "Where is Street Fighter X Tekken?": choose the folder that holds SFTK.exe (your Complete
PC Fix copy). The launcher checks it at once, remembers it and starts the game; Ember never picks a copy by
itself. When the game cannot start from it (the folder moved, a drive not connected, the game closed at once),
the launcher says what went wrong and offers Try again and Choose another folder. To change the folder
yourself, start
    sfxt-ember-launcher.exe --choose-game
(--game "<folder>" plays another copy for one start; add --remember-game to keep it.)

Your save: SFxT Ember keeps its own save and game settings, apart from the game played without Ember. The
first start asks once whether to copy the save you have into it; your original always stays where it is. A new
save is made by the game itself at the first start: fast boot answers the game's own questions on the way (Yes
to "create new save data?", No to the tutorial, OK to the unlock notices), so the game's menus never wait
for you.

Every player needs the same game files (the Complete PC Fix v1.2); the room tells you when another player's
differ.

Antivirus programs can flag unsigned mods, but turning one off or adding an exception is not something Ember
recommends: keep your antivirus as it is, and if the game will not start, check with your antivirus vendor
before changing its settings.

Linux and Steam Deck: the linux folder holds the installer. In the extracted folder run
bash linux/install-linux.sh: it installs this package under Proton and adds it to Steam.


PLAY
----
Start sfxt-ember-launcher.exe; it starts the game. Starting SFTK.exe by itself starts the game without Ember.
At the main menu Ember opens over the game ("Ember is starting..." shows for a moment the first time: its
network is starting); F10 opens and closes it anywhere, Start on a pad at the main menu. The game's LIVE
Battle item opens Online play.

Your team: Ember's picker (the team page and fighter board) holds your point and partner, their costumes,
colours and gems (the game's own, the console colours and your Customize colours, shown on the fighter as it
looks), and the stage. A stage with more than one floor plays on All floors (the game's rule: the next floor
after a round won by KO) unless you choose one.

For public rooms, go to Online play > Ember ID and create an ID if you don't already have one. Your
player name and team are your profile, not your ID. Open Public rooms and accept the code of
conduct when prompted. If a room is missing, clear Filters and check the host's Ember version,
Complete PC Fix v1.2 files and voice language.

On services that support it, leave Steam running and signed in. You don't need to own SFxT on Steam
or launch the game through Steam. When you create or join a public room, Ember sends the service a
code specific to this Windows user and Steam account, not your Steam number. This helps enforce bans
even if someone creates a new Ember ID. You can also connect Discord in Settings > Online > Discord.
Steam entry alone doesn't link a Discord account for points or ranking.

In a qualifying 1v1, each of your two fighters earns Fighter Points (FP). Account Points (AP) count the
game once. For a private 1v1 both players must report the same result. Private games don't change class.

Under "Online play": create a private room and send its invitation (a code or link), or join one you were
sent. Public rooms have Quick join, and a room's table can be 1v1 or 2v2
(Create room, Teams row). 2v2 is four players, two to a team, Tag by default (host can pick Scramble); a
2v2 game does not count for rating or points. In a room you sit at a table (Classic tables, or an Arcade or
King of the hill floor) and press Ready; the match starts the game's Versus with both teams
and the stage, under Ember's rollback netcode. Your input delay is in Settings (Auto, or a fixed delay); a
change applies at the next Ready. In a match you can chat: the chat box opens over the fight, and F1-F4
send quick lines (on a pad: View with a direction).

Press Start during the opening scene or a floor change to skip it for everyone. If nobody presses Start,
the scene plays normally. A new scene needs a new press.

Private Classic rooms: select Team play under Teams, then choose a Team mode at the table.
  Tag 2v1: two friends on the left pick one fighter each. The player on the right picks and controls both.
  Co-op training: pick one fighter each on the left and practise Cross Assault against a stationary team.
  The Cross Gauge refills. Time and knockouts still end rounds, so turn on Instant rematch for longer drills.
Choose Watch for 1v1, Tag 2v1, 2v2 Tag or Scramble. If play has started, you watch from the next match.
Co-op training has no spectators. Team games have no replay recordings, ratings or points.

Display and input timing
Ember already turns off the extra rendering thread and requests immediate presentation. These settings
reduce display buffering and can allow tearing. Borderless still uses your desktop compositor.
The game reads your mapped pad or keyboard just before submitting an online input. SF4's optional
input and keyboard patches do not apply to this game. Online delay is separate. At Ready, Shared uses
the highest delay among all seated players. Own keeps each player's choice.

Rematch in place at a table with Instant rematch on: all fighters choose Rematch on the WIN screen and
the next game starts in the same battle (same fighters, costumes, colours, gems and stage) with no trip back
to the main menu. A Rematch with a changed pick leaves and loads the next game from the room, as before. The
whole 1v1 battle is one replay file, and its games are listed in it.

Black screen after minimising the game or clicking another program: the game's exclusive full screen does
not come back. If that happens to you, open Settings > Player and turn Borderless on: the game then fills
the screen in a window without a frame, over its monitor, and the picture no longer disappears. Borderless
works whether the game's own display option is full screen or windowed; while it is on, that option and
Alt+Enter change nothing, and the game keeps your own setting for when you turn Borderless off. The game's
resolution option still works. It applies from the next start. A game error now also says what went wrong
instead of leaving a black screen.

Training: Home's Training row opens Ember's Training select (your team and the dummy's), then the game's
Training with Ember's lab over it: F6 (or View held, then Start) opens its controls, F7 records the dummy,
F8 plays it back, F5 hides the meter and the input display. In a room you can wait in Training: when your
opponent sits down, Ember calls you back (Enter, or the pad's View, goes at once; F10 goes back to the room at
any time). The pause menu's Character Select goes back to Ember's Training select.

To change buttons without leaving a public or private room, choose Wait in Training before you ready up.
If an opponent is already seated, leave your seat, not the room. In Training press Start, choose Button
Configuration, then return to Training. F10 takes you back to the room.

Replays: Home > Replays lists your recorded matches (one file per battle). Watch plays through SFxT's replay
system and follows recorded rematches; recorded names can show with the match HUD. Replay controls: pause,
step, jump, speed, inputs, frame meter, A–B loop; a 1v1 replay lets you take P1 or P2 (L3/F6, R3/F7) for
practice, with View to retry or return to the recording. A–B marks reset between rounds, and rewind needs a
retained fight state. Home > Replays > Archive is the public Replay Channel (not the game's native Battle
Log): browse, filter and download shared matches. Shared recordings are public; recordings made while
spectating stay local. Share my replays shares newly recorded, completed games you played (not imported or
downloads); a linked Discord account is required, the sent recording omits the room names, and only your
own side's name goes with yours. Watching does not publish a copy. Home > Replays > Playlist can hold matches
in the order you want and Play all watches them back to back; Render separate MP4s makes one video per game
(including rematches), Render one MP4 makes one video for the whole playlist. Videos go in the replay folder;
keep the game running (do not minimize or change display mode) and they get SFxT's own sound, not the
microphone or desktop audio. An incomplete recording can be watched locally but not rendered or shared.


NETWORK
-------
Ember's network helper (sf4-net.exe, beside the launcher) starts with the game and carries rooms and matches
over UDP: directly between players when the two networks allow it, else through Ember's relays. Windows may
ask once to let sf4-net.exe through the firewall: allow it on private networks for direct connections; without
it matches still work through a relay (slower). sfxt.log names the path each match takes.


YOUR FILES
----------
Your logs are in %APPDATA%\sfxt (type that in Explorer's address bar):
    sfxt.log           the game's log: include it when you report a problem (sfxt.prev.log is the run before)
    sf4-net.log        the network helper's log: include it for connection problems
    sfxt-launcher.log  the launcher's
    documents\CAPCOM\SFTK  Ember's own save, config.ini and input.ini
    replays\            your recorded matches
Ember's settings (with the game folder you chose), your picks and your costume pictures are in the
SFxTEmber folder beside the launcher.


REPORTS
-------
Crash and desync reports may be sent to the Ember team automatically with your PC's user name taken out;
turn them off in Settings if you do not want that. Logs stay local. When the game crashes or a match
desyncs, sfxt.log says so (a "crash:" or "hang:" line, or the checkpoint that differed); send that
log with your report. A crashed or ended-early match leaves its replay in %APPDATA%\sfxt\replays (the
Replays screen marks it Ended early; Show in folder opens the file): send it too.


UNINSTALL
---------
Delete Ember's folder. %APPDATA%\sfxt holds your logs and replays; delete it too if you want them gone.


Street Fighter X Tekken is (c) CAPCOM. TEKKEN is (c) Bandai Namco Entertainment. This project is not
affiliated with or endorsed by either.
