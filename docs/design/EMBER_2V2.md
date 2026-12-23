# 2v2 with four humans (design, 2026-12-04)

Kate: "most matches will be just 1v1 but 2v2 should be supported". Today a room seats two players and a team pick is one
player playing both fighters of a team (point and partner, tagging). This document is the design for a 2v2 where each of
four humans plays ONE fighter: two teams of two, the game's own tag-team battle with "two humans per side". It answers
what the game offers, the room model, the netplay, what is library and what is SFxT, and the order it is built in.
Branches: SFxT `ember/2v2` (worktree `D:\sf4-wt\sfxt-2v2`, from the product line `a0ae523d`), library `sfxt/2v2`
(worktree `D:\sf4-wt\sfxt-lib-2v2`, from `sfxt/lib` `d4f81ac1a`).

Words used below: a **side** is one team (side 0 starts on the left, side 1 on the right); a side's **lead** is the
member who plays its point (the fighter that starts each round), its **partner** the member who plays the other one;
a **pair table** is a room table played 2v2, a **singles table** one played 1v1 (every table today).

## 1. What the game offers

Evidence: the decompile corpus (`D:\sfxt-re\corpus`), `VersusMode_CreateRequest` S 0x9A9330 / C 0x9A4A80 (read in
full for this design), `online/BATTLE_INPUT.md` (the input director, static RE of 2026-11-08), `EMBER_VERSUS_RE.md` Q1.

**Two humans per side is an offline Versus option, not only an online mode.** The Versus window's team mode (game
options +0x40, index 1, table S 0xE096F4 {0,1,0,0}) makes create-request build:

- Setting +0x18 = 1 (rules word 6). **Corrected 2026-12-11 (Beta 22 Tag):** this word is **Scramble** (all four
  fighters on screen at once), not "two humans per side"; every pair battle of stages 1 to 5 below was a Scramble
  battle, which is why TeamWatch counted no tag in any of them;
- `players per side` 2 and 2 (the Request's constructor S 0x817E80 is sized by them);
- **four player records** (Setting +0x84, 96 bytes each), in this order: [0] the device of select slot 0 (side 0's
  point), [1] select slot 1 (side 0's partner), [2] select slot 2 (side 1's point), [3] select slot 3 (side 1's partner).
  A slot with no device is a CPU (type 2). With team mode 0 the same function folds a side's two slots into one player
  when they hold the same device, which is how Ember's 1v1 gets exactly two records ({0,0,1,1}).

So player record k is chara info k (`+0x94`, the four fighters in the order side 0 point, partner, side 1 point,
partner). The battle's input director (`Input::Detail::Director`) has one input slot per player record (D+0x28 = the
player vector's size: 2 in 1v1, 4 here) and four rings; slot k carries record k's pad. The director, the rings, the
memento (4 x 0x8008 bytes) and our `PadIo` (four 16-bit words) already have four slots: no new state, no new hook.

**Who controls what.** Each human's pad is the input slot of their own fighter. The fighter on screen reads its own
slot; the off-screen fighter's slot is read for what the game lets an off-screen partner do. What that is exactly is
the game's rule and is not changed by Ember; stage 1 measures it with bots that press on one slot at a time (section
8): which fighter moves for each slot, who starts a tag (the point's human with MP+MK, the expected answer), who
controls the fighter that tags in (its own human), Cross Rush's tag at its end, Cross Assault (both fighters on screen,
each human their own), Cross Art (the point's input starts it; the partner's super follows), Pandora (the point's
input; the partner is sacrificed). Whatever the answers, they are a pure function of the four slots' pads, so they
need nothing from netplay beyond four synchronised slots.

**What the Request and Setting hold for four players.** The four chara infos are already filled in every Ember match
(both teams); the difference is only in the player records (four, each human, device = its index) and +0x18 = 1. The
side records (+0x74, two of them) are per side as before. A launch that asks for four records and gets another count
leaves the battle (`LaunchFault`, as for two today).

**Scramble and Tag (Beta 22).** Both are four records, one per human. **Scramble** is the team mode above with
Setting +0x18 = 1: all four fighters on screen. **Tag** is the same four records ({0,1,2,3}, each human their own
device) with team mode 0 and +0x18 = 0: the game's ordinary tag battle, one fighter a side on screen, each human
driving their own fighter and tagging it in (lab run tag-all, Beta 22: tags counted on both sides, one fighter a side in
every shot). `game::Lineup` {Singles, Scramble, Tag} names the three launches (`ShapeOf` in `game/VersusLaunch.hxx`); a
table of pairs plays one of the two by its rules' pair play (library `room::Rules::pairPlay`; a table that becomes one
of pairs starts at Tag since Beta 23, `room::RulesSwitchedTo`, and the wire's absent pair play stays Scramble).

## 2. The room model

### 2.1 What a pair table is

A table's rules gain one field, `Rules::teams`: `Singles` (every table today, the default) or `Pairs`. The host sets
it in Create and Table options, as the round count. It is offered only where the game says it plays pairs
(`GameCatalog::pairs`, below: SFxT yes, SF4 and SFV no) and only in **Classic** rooms; it can change only while the
table has nobody in its partner seats and no game.

**Seats.** A pair table has four seats: 0 and 1 are the two sides' leads (exactly today's P1 and P2, `Table::p1`,
`Table::p2`), 2 and 3 the two sides' partners (new: `Table::partners`). Seat s plays side `s % 2`. Keeping P1 and P2
as the sides' leads means everything that is per side today (score, the set, the winner, the stage P1 chooses, the
result P1 reports) is unchanged and right for teams. Each seat has what a fighter's seat has today: its member, its
Ready, its input delay and Lower input lag captured at Ready.

**Why not a new seat array.** A table's two seats are written field by field across the room model (about 2,900 lines),
the JSON form, the session server and the UI. Replacing them with an array of four is the cleaner end state, but it
touches every SF4 and SFV path at once. The pair seats are instead one typed extension (`PairSeats`) and one query
layer (`TableSeats`: the seats a table plays, each as {member, ready, delay, lowerLag, side}) that every new rule reads;
a later refactor can fold P1 and P2 into it. SF4 and SFV never have a pair table, so their paths run exactly as now.

### 2.2 Who picks what

Each member picks **one fighter** with its costume and colour, as their own pick, in the picker they have today. In
SFxT's pick codec the point fields are that fighter (`fighter`, `costume`, `color`, and the first 10 bytes of the seat
payload for a custom colour); at a pair table the pick's partner fields are not played. The SFxT picker shows only the
point slot ("Your fighter") while its player sits at a pair table. The team is the pair: side s's point is its lead's
fighter, its partner the partner's fighter.

Rule: **a side never fields one fighter twice** (the game's select never offers it, EMBER_PICKS.md). The room checks
it through the game: `GameCatalog::validPair(leadPick, partnerPick)` (null: any pair; SFxT: the two fighters differ).
The Ready that would complete a side with an invalid pair is refused (`RejectReason::PairNotAllowed`, appended) and
the player sees "Your partner plays Ryu: pick another fighter". The other side may mirror.

### 2.3 Ready, the authority's checks, the start

- A pair table's game starts when **all four seats are filled and Ready** (today: both). Each Ready carries the
  member's pick (`PreBattleSetChara`) as today; a fighter change still takes back the **opponents'** Readys (both
  members of the other side), and now also the **partner's** Ready (the pair rule depends on it).
- The authority's checks on a Ready at a pair table: the seat is the sender's, the pick is valid for the game
  (`ValidSeatPick`, unchanged), the pair rule against the partner's Ready pick, the stage rules as today (P1 = side 0's
  lead chooses the stage).
- `MatchData` gains, for a pair table only, `partners[2]`: each side's partner's {pick, payload, input delay, Lower
  input lag}. The key is written only for a pair match, so SF4's and SFV's match data stay byte-identical
  (`RoomPrivateGolden` pins them).
- Delay policy: Shared plays the room's shared delay for all four, Own gives each fighter their own, as today per
  fighter.
- The match's participants, in this order: side 0 lead, side 1 lead, side 0 partner, side 1 partner (slots 0 to 3),
  then nobody else (section 2.5). The slot is each fighter's GGPO player index.

### 2.4 Rematch, rotation, the line, leaving

- **Rematch**: as a 1v1's, in place (`EMBER_MATCH_FLOW.md`, "Rematch in place"). Each of the four gets the post-match
  prompt over the WIN, with a row for each of the three others (the library's `PostMatchPrompt::others`); the next game
  goes on in place once all four chose Rematch, and a fighter whose prompt runs out, or who goes back to the room,
  sends all four back to the table to Ready again. The WIN's decision reads all four machines' words
  (`RematchDecision`). Until Beta 22 the prompt opened for the two leads only, so a pair table never went on in place
  (Discord, 2026-12-10).
- **Rotation and the line**: a pair table does not rotate. Its four seats stay with their members until they stand up;
  a member in the table's line takes the first free seat (lowest seat number) when one opens. Winner stays / loser
  stays / both rotate are 1v1 rules; for teams they need a team line (who rotates with whom), which nobody asked for.
- **A member leaves mid-match** (the room, the seat, the game, or their connection drops): the game ends for all four
  (the U12 decision FRaccie also took: "end the battle for all"), no result is recorded, and the table returns to
  Waiting with the three others seated and not Ready; the leaver's seat is free. Replacing a dropped player by a CPU
  or idling their slot would need the dropped fighter's inputs agreed by the three others for every later frame; not
  in this design.
- **Replays**: a pair table's match is not recorded (`EMBER_REPLAYS.md` 4): a replay's frames hold a 1v1's two
  machines, and widening them would change every 1v1 file.
- **Sets**: a pair table's set is the sides' score as today; each member of the winning side counts a set won, each of
  the losing side a set lost.

### 2.5 Spectators

In 1.0.1, P1 streams confirmed inputs to watchers at competitive tables. The room assigns the fighters first,
then the watchers. The viewer gets the same lineup and fighter count as a player. A Tag 2v1 frame contains three
8-byte inputs and a Tag or Scramble 2v2 frame contains four. Co-op training has no viewers.

The SFxT library's GGPO overlay 24 holds 32 bytes in a GameInput. The highest changed bit is 255, which fits the
existing eight-bit index. Confirmation still waits for the full mesh. Local prediction uses received inputs to
bound rollback to eight frames and allows up to eight more for acknowledgements to travel back. A viewer never
predicts. Team replays still need their own recording format.

### 2.6 Arcade and King of the hill

**Pairs are Classic rooms only.** Arcade and King boards pair individuals by who waited longest at a cabinet; teams of
two humans would need a team line (who arrives with whom, who rotates out). A Classic room's host sets the table to
Pairs; that is enough for four friends in a private room, the case Kate named.

### 2.7 Private and public

A private room's authority runs in its host's game (the library's `SessionServer` in that process). A public room's
runs in the room host on the VPS, the same session server under SFxT's host catalog. Since Beta 23 a public Classic
room may be one of pairs too (the library's `PAIR_TABLES.md`): the room host opens every public room as singles, and
its creator's game sends one SetTeams as it enters (Create's 2v2, `netplay::CreatedRules`). The listing marks such a
room "2v2" and Quick join passes it by. A game at a table of pairs counts at no bridge, public or private
(`room::GameCounted`): a result names one winner and one loser, and four played. The bridge and the room host must be
the Beta 23 ones before a player build (Kate's deploy; the bridge's migration 076 is the listing's column).

## 3. Netplay

### 3.1 The core's session with four machines

GGPO players are machines; with four humans on four machines there are four GGPO players (`GGPO_MAX_PLAYERS` is 4,
`UDP_MSG_MAX_PLAYERS` 4). Each machine sends **one** 8-byte `SfxtInput` ({pad[0] = its fighter's pad, pad[1] = 0,
prompt}) exactly as in 1v1; the room's input size (`GgpoInputBytes`) does not change.

- `netplay::kMaxMachines` becomes 4; `RollbackSession::Config::players` is 2 to 4 (the match's fighters), `remotes`
  holds one endpoint per other machine, `handles` one per player. `FrameInputs` keeps four entries;
  `ggpo_synchronize_input` writes `players x 8` bytes of them, the rest stay zero.
- **Which input slot a machine's pad drives** is the game's map, not GGPO's: SFxT's `SessionPlan` carries
  `directorSlot[player]`: 1v1 {0, 1}; pairs {0, 2, 1, 3} (participant 1 is side 1's lead, chara info 2). `GameBattle`
  puts machine p's pad into director slot `directorSlot[p]`.
- **Delay** per machine, as today (`ggpo_set_frame_delay` on the local player).
- **Pacing with three remotes.** GGPO's time sync gives a rift per remote. The pacer takes the **mean** of the remotes'
  rifts: in a full mesh every machine averaging towards the others is a consensus that converges on one clock, while
  pacing on the worst remote makes two machines chase each other's worst. With one remote the mean is the rift, so 1v1
  is unchanged.
- **The link**: a warning while any remote is interrupted; the countdown from the first interruption (every link has
  the same tolerance, so it is the shortest); ping the largest round trip.
- **Disconnects**: GGPO drops a quiet remote and plays on with its input erased; the session treats any dropped
  remote as `PeerLeft` (section 2.4: the game ends for all four).
- **GGPO's own synctest backend** keeps every player's input in one `GameInput` (18 bytes): `Mode::GgpoSyncTest`
  refuses more than two machines. The synctest proper (`SyncTester`, ours) is game-agnostic and takes four.
- **Checkpoints**: every machine publishes its confirmed checkpoints as now; with four machines each checkpoint is
  compared against **each** other fighter's hash (section 3.3).

### 3.2 Transport between four peers

The library's match authority grants each match a set of **links**, each a pair of participants with a capability of
its own, and the helper (`rust/sf4-net`) opens one game slot per link (dialed or waited for, `prepare_game`); it
already holds several links at once (P1 to each spectator). Today the links are a star from slot 0. For a pair match
the authority grants a **full mesh among the fighters** (6 links for 4 fighters: lower slot waits, higher slot dials),
and spectators stay a star on slot 0. The helper needs no change; the authority's grant and the
match session's link bookkeeping do (`MatchAuthority::Begin(participants, fighters)`, `IrohMatchSession`: a fighter
link is any link between two fighter slots, and any of them closing fails the match). A relay through one host was
rejected: it doubles the latency of every non-host pair and makes the host's uplink carry 6 streams.

GGPO sends each local input to every remote: a machine sends three input streams instead of one (each well under 1 KB/s).

### 3.3 Desync detection with four

The room relays each fighter's confirmed-checkpoint hashes (`BattleHashV2`) to the other fighters. Today the client
keeps the remote hashes by frame alone, which is right with one remote. For a pair match the server stamps the
sender's fighter slot on each relayed hash (`fromSlot`, written only for a pair match), the client keys them by (slot,
frame), and SFxT's verifier compares each sender's hash with its own confirmed one: the first mismatch from any of
the three is the desync (logged with the slot), and the fight ends for that copy (as today; the others end with the
lost peer). Proof runs compare the four copies' `checkpoint:` lines offline (`tools/checkpoints.py` takes N logs).

### 3.4 Teardown with four

Any fighter's failure ends its session; the others see that peer dropped (GGPO's disconnect after the tolerance, or
the room's game end first) and end too. A result is published only from a confirmed frame (as today), so either all
four report the same result or the match ends without one.

## 4. Library or SFxT, and what needs a deploy

| Part | Where | Notes |
|---|---|---|
| `Rules::teams`, `PairSeats`, `TableSeats`, seat 2/3 actions, Ready-for-four, pair rule, `partners` in `MatchData`, `NotWatchable`, `PairNotAllowed` | library `session/`, `common/` | generic: any game whose catalog says `pairs` |
| `GameCatalog::pairs`, `GameCatalog::validPair` | library `common/GameCatalog.hxx` | SF4 and SFV: false / null |
| Mesh links among fighters, fighter count in the authority and its checkpoint, the match session's links | library `session/MatchAuthority`, `IrohMatchSession` | generic; SF4's star unchanged when fighters = 2 |
| Hash relay keyed by sender slot | library `session/` | key written only for pair matches |
| Pair table UI: Table options' Teams row, the four-seat card (each side's lineup from two members), Sit at a side | library `ui/` | SF4 and SFV pixel-identical (UiRender shots) |
| Four-machine `RollbackSession`, pacing on the mean rift, link over N remotes | SFxT `netplay/` | game-agnostic layer of SFxT's core |
| `TeamPlay` launch (four records, +0x18 = 1), the director slot map, LabBot for four slots, the 2v2 synctest | SFxT `game/`, `battle/`, `lab/` | |
| Room match to launch (each side's two members' points), the picker's one-fighter mode at a pair table, SFxT's catalog `pairs` / `validPair`, the verifier per sender | SFxT `ember/` | |
| Public pair tables | the room host and the bridge (VPS) | Beta 23; Kate's deploy before the player build |
| Bridge | nothing | the bridge sees match facts only |

## 5. Staging

Each stage: unit tests, the thermo-nuclear review on its diff, and its proof; nothing moves on until its proof holds.
After each library stage: a two-copy 1v1 regression (SFxT, `int-pair.sh`-style rig) and the library's targeted SF4
tests plus UiRender shots compared with the base.

1. **A four-human battle offline, one process.** `BattleLaunch::play` = `TeamPlay::Pairs` (four records, +0x18 = 1);
   the director slot map; LabBot with four slots. Proof: one copy, lab launch of a pair battle with a bot on each of
   the four slots (`SFXT_LAB_PAIRS=1`): "players per side 2/2", four records in the `setting:` lines, a whole match;
   and the control map measured with a bot on one slot at a time (which fighter moves, tag, Cross Assault).
2. **The core's session with four machines.** `RollbackSession` 2 to 4 players, `FrameInputs` of four, the mean
   rift, the link over N remotes; `SyncTester` over four machines. Proof: unit tests with four loopback sessions in one
   process on `MockBattle` (every confirmed checkpoint equal on all four, at delay 0 and 2, with an impaired link); the
   in-game synctest on a pair battle at N = 1, 2, 4, 8, random and random + mispredict, 0 mismatches, with the
   coverage line.
3. **The room model for pair tables, private rooms** (library). Rules, seats, Ready for four, the pair rule, match
   data, the mesh grant, the hash relay. Proof: the library's room tests (a scripted four-member room through Ready,
   a match, a result, a leave mid-match) and the private-room golden fixtures unchanged for 1v1; SF4 targeted tests;
   a two-copy 1v1 SFxT regression.
4. **The UI** (library and SFxT picker). Proof: UiRender shots of a pair table at 1280x720, 1600x900, 1920x1080; SF4
   and SFV shots pixel-identical to the base.
5. **Four copies through a private room.** Two on the laptop and two on the desktop (or four on the laptop when the
   other lanes are idle), the dev room opening a pair table, all four Ready, matches at delay 0 and delay 2. Proof:
   every confirmed checkpoint equal on all four copies, pictures of the same confirmed frames equal, a leave
   mid-match ending the game for all four.

## 6. Decisions taken for Kate (reversible)

1. Pair tables in Classic rooms only; Arcade and King stay 1v1.
2. Spectators connect only to P1 at competitive tables (section 2.5).
3. A member leaving mid-match ends the game for all four, no result; the others stay seated.
4. A pair table does not rotate; its line fills free seats in order.
5. Each member picks one fighter; the lead plays point.
6. Pacing in a four-machine match follows the mean of the rifts.

## 7. Later (accepted limits of the first version)

- **Spectators at a pair table** (section 2.5): needs a 4-byte 2v2 input or a GGPO change.
- **A leave mid-match ends the game for all four** (section 2.4): a CPU or an idle slot for the dropped player would need
  their inputs agreed by the other three for every later frame.
- **Pair tables in Arcade and King rooms**, and rotation for teams: needs a team line.
- **Public pair tables**: in since Beta 23 (2.7); the room host and the bridge are Kate's deploy.

## 8. Open, to be measured in stage 1

- The control map with two humans per side (which slot an off-screen partner's input reaches, and what it can do).
- Whether the game's HUD or results read the player records' names or devices (they are empty and 0..3).
- Whether the VS screen and the battle accept four human records with no select screen having run (the title demo
  path suggests yes, as for two).

## 9. As built

### Stage 1: two humans a side in one process (`ember/2v2`)

- `game/SidePlayers.hxx` owns the layout (slots, side of a slot, the slot across); `BattleLaunch::sidePlayers` and
  `ShapeOf` give create-request the device list and team mode of each layout; the Setting's +0x18 is the layout's; the
  Setting format is `versus-setting/5` (after the merge with the voices). `DirectorSlots` (battle/) maps each GGPO player to its input slot and checks one
  slot per machine; `SessionPlan` carries the layout, this machine, the map and every remote. `LabBot` plays two or four
  slots with a played mask (`SFXT_LAB_SLOTS`); `SFXT_FORCE_PAIRS=scramble|tag` (`1` is Scramble) makes the developer launch two humans a side.
- Proof (laptop, Proton, lab rigs `~/sf4/scratch/sfxt/2v2/lab*`): "players per side 2/2", "4 player records", the lab's
  "4 input slots"; whole matches to their result.
- Control map (section 1), `SFXT_LAB_SLOTS`: slot 0 alone: only fighter 0 acts (attacks, wins the round); slot 1 alone
  (side 0's partner): fighter 1 comes in and wins the round while fighter 0 never acts, so the off-screen partner's own
  input brings its fighter in. TeamWatch's tag counter (the cockpit's point index) counts no tag in any pair battle, so the
  cockpit's index is not the tag signal with two humans a side: unmeasured how the game shows the point then.

### Stage 2: the core with four machines

- `RollbackSession` plays 2 to 4 machines (`FrameInputs::machines`), paces on the mean rift, warns while any remote is
  interrupted (tracked by player), and ends on any drop; GGPO's own synctest backend is refused past two machines.
- Unit proof: `SfxtNetplayMeshSession` (four sessions through `MeshLink`, a full mesh of loopback links, 25 ms each way,
  10 ms jitter, 1 datagram in 17 lost): config, disconnect (the three others fail as PeerLeft), delay 0 and delay 2
  with every confirmed checkpoint equal on all four. **Found in GGPO: about 1 run in 13 at delay 0 one machine
  differed**, always at checkpoint 1140 of the scripted inputs: one machine played P1's input of frame 1139 as GGPO's
  guess (0006) where P1 played its own (0008), and never corrected it. Cause: with three or more players a rollback to
  frame F asked by one queue reset every queue's prediction (`InputQueue::ResetPrediction`), so a queue still waiting
  for inputs it had guessed before F took them, when they came, without comparing them. Ignored inputs make it likely
  (a guess that differs on an ignored frame starts no rollback, so guesses live long): with every frame read
  (`noignore-delay0`) 16 of 16 runs passed against 13 of 15 with ignored frames. Fix: the library's GGPO port patch
  `n-player-prediction.patch` (port version 22): such a queue keeps predicting through the replay. With two players
  only the queue that rolled back predicts, past F, so SF4's and SFV's GGPO behave as before.
- In-game synctest, two humans a side, every run 0 mismatches (whole matches to their result): N = 1 MSR 5,979 frames
  (3,546 checks); N = 2 ELV 9,683; N = 4 UWZ 5,340; N = 8 JUR 8,623 (712 checks of 8) and UWZ fireballs 5,536; random 8
  with mispredict, Cross Assault, full gauges, MSR 6,142. Random 8 with tags on HFP (Rolento, Poison, Law, Bryan) stops
  on a `Projectile::Detail::Actor` vector (+0x88, +0x25C, +0x300) at depth 7: **the same picks, stage and seeds in a
  1v1 stop on the same class** (frame 3129, depth 5), so it is the product line's, not 2v2's.
- 1v1 regression on this build: synctest N = 2 MSR 9,522 frames and N = 8 MSR 9,522 frames, 0 mismatches.
- Frame time at depth 8 with four slots (laptop at load 7-8 with seven game copies): median 2.1-2.5 ms, p99 12.8-18 ms,
  max 24.5 ms, against the 1v1's p99 9.8 / max 11.0 ms at the same moment.

- After the fix: the four-session test at delay 0 passed 25 of 25 runs (13 of 15 before it with the same build
  otherwise); the library's SF4 build with the patched GGPO passes its GGPO tests (UDP validation, input bits, spectator
  capacity, confirmed frame, pending output, input gap, send failure, spectator handle control, disconnect before input,
  outage tolerance, sync retry, spectator backlog, the five delay-rollback cases).

### Four copies with no room (`SFXT_DEV_MESH`, `ember/DevMesh`)

Four game copies on the laptop (Proton), each one human's fighter (bot `standard`, one seed, its own slot), GGPO
player k = director slot k, two matches of 3 rounds of 60 s each, every checkpoint compared a-b, a-c, a-d
(`tools/checkpoints.py`; runner `laptop-setup/linux/sfxt-2v2/mesh-run.sh`):

| Run | Teams, stage | Delay | Checkpoints equal on all four | Rollbacks per copy |
|---|---|---|---|---|
| m4-d2-msr | RYU/KEN v GUL/DSM, UWZ All floors (the runner dropped its stage switch: not MSR) | 2 | 485/485 | 0-7 |
| m4-d0-uwz | the same | 0 | 694/694 | 613-2,753 |
| m4-d0-jur | the same, the GGPO fix built in | 0 | 694/694 | ~2,200-2,700 |
| m4-d0-jur2 | KAZ/HEI v JIN/NIN, JUR All floors, GGPO fix | 0 | 567/567 | (ok) |

Results equal on all four and every copy back at the main menu after each match.

### The 1v1 through a room on this build (library `sfxt/2v2` with the mesh grant)

Two copies through a private room (`laptop-setup/linux/sfxt-2v2/pair.sh`, the dev room): delay 2, 2 matches, 256/256
checkpoints equal; delay 0, 2 matches, 256/256. The library's SF4 targeted tests at `096ac6cfd` (IrohMatchSession,
the session server's transport barriers / commit / departures / selection / terminal, watch, spectator policy /
runtime / sync, RoomPrivateGolden, latency, ready timeout, tournament, missing stages, seat payload): all pass. No file
under `src/ui` changed, so SF4's and SFV's pictures cannot have.

### Stage 3: the room's tables of pairs (library `sfxt/2v2`, docs/design/PAIR_TABLES.md "Built")

`Rules::teams`, the partner seats (`TableSeats.hxx`: seats 0 to 3, seat s side s % 2, player s of the match), Ready for
four and the pair rule (`PairNotAllowed`), no watching (`NotWatchable`), `MatchData::partners`, the grant of four
fighters, the hash relay stamped with the sender's slot, the leave that ends the game for all four. SF4 and SFV: no
`validPair`, nothing changes (`RoomPrivateGolden` and 38 room and session tests green with `RoomPairTablesTest`).

### Stage 4: SFxT through the room, the UI

- `SfxtCatalog::DifferentPoints` (validPair). `RoomLaunch`: a room's match is its fighters' picks in the room's order;
  at a table of pairs each side is its lead's point and its partner's point, `SidePlayers::Two`. `RoomBattle`: the plan
  from the room's seats (`DirectorSlots::RoomSeats` {0, 2, 1, 3}), one remote per other fighter, the fighter's own
  granted delay. The verifier steps once per sender's hash buffer.
- Picker: at a table of pairs the player picks one fighter ("Your fighter", `pickpages::SlotsPlayed`), saved as the
  whole pick; the board badges it YOU; the team page lists that fighter alone.
- Library shell (Kate's direction, 12-04): Teams is the ROOM's rule (Room settings, SetTeams); a room of pairs has half
  the table limit (room::TableLimit) and the switch halves its tables; a table of pairs is two tables tall, each player a
  row with their own full face and lines, an open place one Sit here (walked lead then partner, left side first); every
  member of a room of pairs shows their one fighter. Renders: notes\sfxt\2v2-shots\ui\pair-*.png.
- Dev room: `SFXT_DEV_ROOM=host|guest,<matches>,<seat>`, `SFXT_DEV_TEAMS=scramble|tag` (the host's SetTeams; `pairs` is Scramble; both switches read `game::PairLineupOfWord`); runner
  `laptop-setup/linux/sfxt-2v2/room4.sh` (four copies of the mesh rig).

### Stage 5: four humans through a private room (laptop, Proton, `room4.sh`, no global input)

Four copies of the mesh rig, each one human's fighter (LabBot `standard` on its own input slot), copy a hosting the
private room and making table 0 a table of pairs, b, c and d joining by the invitation file, each in its own seat (a P1,
b P2, c P1's partner, d P2's partner), every copy readying with its own pick's point. Rules 3 rounds of 60 s.

| Run | Teams, stage | Delay | Matches | Checkpoints equal a-b, a-c, a-d | Rollbacks per copy |
|---|---|---|---|---|---|
| r4-d2 | RYU/CNL v GUL/SGT, UWZ | 2 | 2 | 606/606 each | 0-4 |
| r4-d0 | KAZ/HEI v JIN/NIN, MSR | 0 | 2 | 699/699 each | 846-3,471 (depth up to 5) |
| r4-leave | RYU/CNL v GUL/SGT, d leaves 20 s in | 2 | 1 | 40/40 each until the leave | |
| r4-pics | KAZ/HEI v JIN/NIN, MSR | 0 | 1 | (pictures) | |
| r4-final-d0 | KAZ/HEI v JIN/NIN, JUR (after the room-of-pairs redesign, lib cf7493bd6) | 0 | 2 | 695/695 each | 431-3,809 (depth up to 3) |

Results identical on all four in every match; every copy back in the room between matches, the next match started by
the four Readys. The leave: the three others' battles left at once ("peer lost"), no result captured on any copy, the
room's game ended with the leaver's departure. Pictures (`notes\sfxt\2v2-shots`): the same battle frame (3691) as
each of the four copies drew it (`same-frame.py` over each copy's own frame stream; mean grey difference to a's 0.11 to
0.22), and the room's table of pairs as each copy showed it with three Ready and d seated (`room-board-*`).

1v1 regression through a room on the same build (`pair.sh`): delay 2, 2 matches, 652/652; delay 0, 2 matches, 673/673;
results equal.

### Beta 22: Tag (app `feat/b22-tag-pairs`, library `sfxt/b22-tag`)

Strawn asked for tag team 2v2 (Discord 12-10, Kate seconded). Section 1's +0x18 was the Scramble word, so every pair
battle above was Scramble. Built: `game::Lineup` (Singles, Scramble, Tag) and `ShapeOf(Lineup)`; the library's table
rule `Rules::pairPlay` (Scramble by default in Beta 22; since Beta 23 a table that becomes one of pairs starts at Tag,
what the beta group plays, and Scramble is the host's choice), carried to
the game in `LobbyData::pairPlay` and turned into the lineup by `LineupOf` (two fighters Singles, four the pair play,
any other count refused); the Pair play row in Create and in Table options, only at a table of pairs, and the library
refuses Tag anywhere else (`ember::PlayableRules(rules, teams)`, PAIR_TABLES.md). Create now keeps Teams (and the pair play in the table rules) with the room
defaults and in templates. `SFXT_FORCE_PAIRS=tag` (lab) and `SFXT_DEV_TEAMS=tag` (dev room) launch Tag; TeamWatch
counts each fighter's moves and point frames.

Proof (laptop, Proton, 2026-12-11; RYU/GUL v KEN/DSM on UWZ in the lab):

- One process, four LabBot slots (`tag-all`, 1 round of 99 s): result 1-0 at frame 5016, tags 5 (side 0) and 7
  (side 1), all four fighters with hits; shots (`notes\sfxt\2v2-shots\tag`) show one fighter a side, both teams'
  portraits, the on-screen fighter's player named.
- Control map, the bot on one slot (1 round of 60 s): slot 0 (side 0's point) tags once and then nothing moves; slot 1
  and slot 3 (the partners, off screen) move nothing and call no tag; slot 2 (side 1's point) attacks and wins by KO.
  So slot k drives fighter k; only the fighter on screen acts and tags, which hands the point to the partner's player.
  Cross Assault run (full gauges): both of side 1's fighters start one (`AssaultStart` fighters 2 and 3); Cross Art
  run: attack kind 0x100 tallied for both of side 0's fighters.
- In-game synctest, whole matches of 3 rounds of 60 s: N = 2, 11,077 frames, 4,299 checks, 0 mismatches (tags 6/13);
  N = 8 with full gauges, 11,402 frames, 1,135 checks to depth 8, 0 mismatches (tags 14/11, Pandora used).
- Four copies through a private room (`room4.sh` on the branch's own rig, `SFXT_DEV_TEAMS=tag`, delay 2, 2 matches of
  3 rounds of 60 s): every copy launched "4 player records, tag"; checkpoints 558/558 equal a-b, a-c, a-d; results
  equal (2-0, 0-2); tags on both sides; each fighter moved (47 to 62 moves) and held the point (4,836 to 5,605 frames).
- App release build: 144/144 ctest. Library (SF4 build): the room tests, RoomPrivateGolden, RoomPairTables,
  RoomDefaultsTeams, CreateTeams/CreateTeamsOn, SettingsStore, PlayerPreferencesLoad, Localization pass; PrivateGames
  fails as it did before this branch (KB, Beta 20).

**Private Classic layouts (Beta 26 testing).** The native three-record shape first measured with the solo on the left
is mirrored: devices `{0,1,2,2}` let the right player drive both fighters. Tag 2v1 maps room seats 0,1,2 to director
slots 0,2,1. Co-op training maps both peers to slots 0,1 on the left, leaving slot 2 neutral without adding a GGPO
peer. The drill refills the gauge on live and replayed input frames but retains Versus time limits and knockouts.
The shared table rules keep these layouts private and unranked. Neither records a replay. Tag 2v1 accepts spectators. Co-op training does not.

## 10. Not done (end of this pass)

- A desktop leg (two copies on the laptop and two on the desktop): all four proof copies ran on the laptop.
- A pair side's words on the smallest card (1280x720 with Members open): each player's tag is cut ("pla...") beside
  its ping chip and Ready; the faces and chips read, the names whole in the tooltip and on larger cards.
- The bar's Partner button stays (disabled) at a table of pairs: the library offers the Ultra row by the catalog's
  Ultra choices, which SFxT uses for the partner.
- The thermo-nuclear review's structural recommendation (one array of seats on `Table`, `teams` as a table field, a
  `TableShape` query, one hash buffer keyed by sender): the readers it found blind to partners are fixed; the fold is
  owed (PAIR_TABLES.md "Not built").
- Spectators, Arcade and King pairs: section 7. (Public tables of pairs came with Beta 23.)
