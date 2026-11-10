# E2e flow files

A flow drives one game instance through the menus by pressing buttons through `SFXT_PRESS` and waiting for log
lines. `Invoke-E2e.ps1` runs one flow per instance, all at once. The scenario in `../matrix.json` names the
files: instance n runs `flows/<role>-<flow>.flow` for each entry of the scenario's `flows`, after the matrix's
`preflight` steps. The real flows come with M1 (`two`, `rematch`), M2 (`three`, `four`, `drop`, `hostquit`) and M3
(`*-rollback`). This file covers only the syntax. The parser and interpreter are `../Flow.psm1`, and
`tests/e2e/harness_test.ps1` tests them.

## Syntax

There is one step per line, and `;` puts several steps on one line. `#` starts a comment. A token is either bare
(no spaces) or `'single quoted'`, where `''` stands for one quote. Durations are written `500ms`, `90s` or `2m`.

| Step | Meaning |
|---|---|
| `wait <log> <regex> [x<n>] <timeout>` | Waits for the next line (the n-th with `x<n>`) after the log's cursor that matches the .NET regex, then moves the cursor past it. After a `press`, only lines logged after that press count (below). |
| `expect <log> <regex> <timeout>` | Waits until any line of the log so far matches. The cursor does not move, so order does not matter (used for DllMain lines). |
| `press <mask> [x<n>]` | Writes the hex mask (`0x40`) to `<data>\press.txt`. The step waits until the sidecar has taken the press and deleted the file, then writes the next one. A press must be taken within 30 s. |
| `emit <name> <log> <regex> [<timeout>]` | Like `wait`, then stores group 1 as `${name}` for every instance. The default timeout is 60 s. |
| `shot <name>` | Saves `<data>\shots\<nn>-<name>.png` of this instance's window. It never fails the run. |
| `kill` | Ends this instance on purpose (the drop scenarios). Its exit is not a crash. The other instances' xlive.log length is recorded for the verdict's "back to the lobby" check. Make it the last step. |
| `guard <log> <regex>` | From here to the end of the run, a line of the log that matches (one logged before the guard too) fails the run at once, with a `fail-` picture. For lines that decide the run, so nothing waits out a timeout after them: `../matrix.json`'s preflight guards a cancelled battle and a room match over as `failed` or `abandoned`. |
| `stop-after <n>` | A run of n battles ends this instance's flow here: the plan's battles are the cell's `matches` (`../matrix.json`) when that is fewer than the scenario's. A run of the scenario's full count skips every `stop-after`; a shorter run whose flows have no `stop-after <n>` is refused. |

Writing a press moves every log's cursor to the end of what has been read, so a `wait` or `emit` after a `press`
(`0x0` included) needs a line logged after the last press written. A line from before the press, such as an
`EB_Lobby` transition another press or the other player caused, never satisfies it; a timeout then says how many
matching lines came before the press. A line that may come while presses run (the guest joining) is waited for before
them, or checked with `expect`, which ignores the cursor.
The logs are `sidecar` (`<data>\sfxt.log`), `xlive` (`<data>\xlive.log`), `launcher` (`<data>\sfxt-launcher.log`),
`bridge` (`<data>\bridge.log`) and `hub` (`<run>\hub.log`).

`${name}` can appear in a regex (the value is escaped there), in a press mask, and in `matrix.json` env values. A
bridge-mode guest has `SFXT_ROOM=join:${ticket}`, so it starts only after the host's flow has run
`emit ticket sidecar 'online: room ticket (\S+)'`. A step whose variable is not known yet keeps waiting until its
own timeout runs out. Launching waits up to 180 s. To wait only for a variable, use
`expect <log> '(?:${name})?<a line already logged>' <timeout>`: the line is there already, so the step passes as soon
as the variable is known (guest-two.flow waits this way for `${hosted}` before it searches).

Every instance starts with an implicit launch step. The first step that fails (a timeout, or the game exiting)
takes a `fail-<file>_<line>` picture and stops the whole run. The other instances are stopped too, and their logs
are kept.

## Writing one

```
# host-two.flow (Community masks: confirm 0x40 per Match.cxx; directions 1/2/4/8 as SF4)
wait  sidecar  'fastboot: main menu after'          90s
press 0x2 ; press 0x2 ; press 0x40                  # cursor path: record it with SFXT_PAD_LOG=1 and shots
wait  sidecar  'flow: .*OnlineBattle'               30s
press 0x40
wait  xlive    'XSessionCreate flags 0x0000002f'    30s
wait  xlive    'XSessionJoinRemote' x1              120s
press 0x40
wait  xlive    'XSessionStart'                      120s
shot  lobby-start
wait  sidecar  'e2e: battle 1 over:'                5m
wait  sidecar  'e2e: battle 1 summary'              30s
```

End a battle flow on the `summary` line, so the verdict has every I10 line before the harness stops the games.
Cursor paths and button masks that are not recorded yet are guesses (TEST_PLAN open question 1). Record them once
with `SFXT_PAD_LOG=1` and screenshots, and mark them in the flow until then.
