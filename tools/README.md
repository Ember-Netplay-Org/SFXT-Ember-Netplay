# tools

Test tools for the rollback netcode rungs R3 and R4 (`docs/design/EMBER_ROLLBACK_CORE.md`, section 7). They run on
the Linux laptop with no root and start no game, but for `determinism-check.py`, which drives the rigs' lab runs.

| File | What it is |
|---|---|
| `udp_impair.py` | User-space UDP proxy between two loopback game copies: delay, jitter, loss, reorder, outages. Standard library only. |
| `checkpoints.py` | Compares the `checkpoint:` (and `net: final frame`) lines of two game logs, per battle. Exit 0 only if something was compared and all of it is equal. |
| `rollback-run.sh` | Wrapper: starts the proxy and prints how to launch each copy, then checks the two logs. It never starts a game. |
| `refdiff.py` | Aligns two reference runs' frame records (`SFXT_LAB_FRAMES`, `src/lab/FrameRecord.hxx`) by battle frame and names the first difference per scope, per part, down to byte ranges with dumps. Exit 0 equal, 1 different, 3 not the same battle. `docs/design/EMBER_DETERMINISM.md`. |
| `determinism-check.py` | Runs reference pairs (desktop twice; desktop and laptop at once) of the claimed battle sets through the rigs' `sfxt-det-run` scripts (it starts lab runs) and fails on any Peers-scope or simulation difference. |
| `sfxtlog.py` | The sfxt.log line kinds the tools read (checkpoints, rollbacks, coverage, sound, match lines) and the state dump lines, as typed records: one pattern per kind. Every tool that reads a log or a dump goes through it. |
| `address_table.py` | Reads an X-macro address table (`src/game/BattleAddresses.inc` and any table in its row form) into typed rows; the row kinds and their arguments are one table (`KINDS`). `check_addresses.py` (every row against an exe) and `coverage/declared.py` read the table through it. |
| `test_udp_impair.py`, `test_checkpoints.py`, `test_refdiff.py`, `test_sfxtlog.py`, `test_address_table.py` | Self-tests (unittest). |

## Wiring

Copy A binds port PA and copy B binds PB. Their remotes point at the proxy, not at each other:

- copy A: bind PA, remote `127.0.0.1:<a-listen>`
- copy B: bind PB, remote `127.0.0.1:<b-listen>`
- `--a-target` is copy B's bind port (where A's datagrams go); `--b-target` is copy A's bind port.

The proxy sends A's traffic from the `b-listen` socket and B's from `a-listen`, so each copy sees the source it expects.

Impairment options take an optional direction prefix: `--delay 60` sets both directions, `--delay ab:60` only A to B,
`--delay ba:20` only B to A. Delay and jitter are in ms; `--outage START:SECONDS` is from proxy start.

## udp_impair.py

Wiring example, copy A bound to 7001, copy B to 7002, the proxy on 7101 and 7102, 90 ms +- 15 ms each way,
every 100th datagram dropped, reorder window 3, seed 7, exit after 600 s:

```sh
python3 -I tools/udp_impair.py --a-listen 7101 --a-target 127.0.0.1:7002 \
    --b-listen 7102 --b-target 127.0.0.1:7001 \
    --delay 90 --jitter 15 --loss-every 100 --reorder 3 --seed 7 --duration 600
```

On exit it prints one line per direction (`ab` = A to B, `ba` = B to A): forwarded, dropped, reordered, max queue.
Datagrams still held or queued at exit count as dropped. The same seed gives the same drop and reorder sequence.

## checkpoints.py

Compare the two copies' logs after a run:

```sh
python3 -I tools/checkpoints.py ~/sf4/logs/r4-a.log ~/sf4/logs/r4-b.log; echo "exit $?"
```

Output: one line per battle (`battle N: compared, equal, only in A, only in B`), a total, and on a mismatch the first
differing frame with both lines and their line numbers. A battle starts at a line beginning `battle System` or
`e2e: battle <key> start`; lines before the first one are battle 0.

## rollback-run.sh

R4 with the GGPO test hooks, then the check (the games are launched by you, not by this script):

```sh
tools/rollback-run.sh start --a-listen 7101 --a-target 127.0.0.1:7002 --b-listen 7102 --b-target 127.0.0.1:7001 \
    --delay 90 --jitter 15 --loss-every 100 --reorder 3 --seed 7 --ggpo-delay 60 --ggpo-oop 5
# prints: copy A remote 127.0.0.1:7101, launch with: env 'ggpo.network.delay=60' 'ggpo.oop.percent=5' <copy A command>
# ...run both copies, play the matches...
tools/rollback-run.sh check ~/sf4/logs/r4-a.log ~/sf4/logs/r4-b.log
```

`check` stops the proxy (SIGINT, so its stats print), then runs `checkpoints.py`, and exits with its code. State lives
in `$SFXT_ROLLBACK_STATE` (default `~/sf4/scratch/sfxt-rollback`).

## Tests

```sh
cd tools && python3 -I -m unittest -v
```

The socket tests use loopback ports picked free at run time and take about 5 s in total. The build runs every self-test
here and under `coverage/` and `roster/` with ctest (`tests/tools/tools.cmake`, label `script`, names `SfxtTools*`):

```sh
ctest --test-dir <build folder> -R SfxtTools
```
