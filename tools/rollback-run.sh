#!/usr/bin/env bash
# rollback-run.sh: wiring for the rollback rungs R3 and R4 on the Linux laptop. It starts tools/udp_impair.py with the
# impairment given, prints the remotes and the GGPO test-hook environment for each copy, and after the games are done
# compares their logs with tools/checkpoints.py. It never starts a game or any Wine process: launch the copies yourself.
#
#   rollback-run.sh start --a-listen P --a-target HOST:PORT --b-listen P --b-target HOST:PORT
#                         [--ggpo-delay MS] [--ggpo-oop PERCENT] [more udp_impair.py options]
#       starts the proxy in the background and prints how to launch each copy
#   rollback-run.sh check LOG_A LOG_B
#       stops the proxy (its stats print), then compares the two logs; the exit code is checkpoints.py's
#   rollback-run.sh stop
#       stops the proxy without checking anything
#
# Example, R4 (copy A binds 7001, copy B binds 7002, the proxy listens on 7101 and 7102):
#   rollback-run.sh start --a-listen 7101 --a-target 127.0.0.1:7002 --b-listen 7102 --b-target 127.0.0.1:7001 \
#       --delay 90 --jitter 15 --loss-every 100 --reorder 3 --seed 7 --ggpo-delay 60 --ggpo-oop 5
#   then launch copy A with: env 'ggpo.network.delay=60' 'ggpo.oop.percent=5' <copy A command>  (remote 127.0.0.1:7101)
#   and copy B with:         env 'ggpo.network.delay=60' 'ggpo.oop.percent=5' <copy B command>  (remote 127.0.0.1:7102)
#   rollback-run.sh check "$HOME/sf4/logs/r4-a.log" "$HOME/sf4/logs/r4-b.log"
#
# State (pid and proxy log) lives in $SFXT_ROLLBACK_STATE, default $HOME/sf4/scratch/sfxt-rollback.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
STATE=${SFXT_ROLLBACK_STATE:-$HOME/sf4/scratch/sfxt-rollback}
PIDF=$STATE/proxy.pid
LOG=$STATE/proxy.log

die() { echo "rollback-run: $*" >&2; exit 2; }

# Prints the running proxy's pid and succeeds, or fails when none is running.
proxy_pid() {
  local p
  p=$(cat "$PIDF" 2>/dev/null) && kill -0 "$p" 2>/dev/null && echo "$p"
}

# SIGINT makes udp_impair.py exit and print its stats; KILL only if it ignores that for 10 s.
stop_proxy() {
  local pid i
  pid=$(proxy_pid) || { rm -f "$PIDF"; return 0; }
  kill -INT "$pid"
  for i in $(seq 1 40); do kill -0 "$pid" 2>/dev/null || break; sleep 0.25; done
  if kill -0 "$pid" 2>/dev/null; then
    kill -KILL "$pid"
    echo "rollback-run: proxy $pid did not stop on SIGINT, killed" >&2
  fi
  rm -f "$PIDF"
}

cmd_start() {
  local ggpo_delay=0 ggpo_oop=0 a_listen="" b_listen="" args=() pid hooks=""
  while [ $# -gt 0 ]; do
    case $1 in
      --ggpo-delay|--ggpo-oop|--a-listen|--b-listen)
        [ $# -ge 2 ] || die "$1 needs a value"
        case $1 in
          --ggpo-delay) ggpo_delay=$2 ;;
          --ggpo-oop) ggpo_oop=$2 ;;
          --a-listen) a_listen=$2; args+=("$1" "$2") ;;
          --b-listen) b_listen=$2; args+=("$1" "$2") ;;
        esac
        shift 2 ;;
      *) args+=("$1"); shift ;;
    esac
  done
  [ -n "$a_listen" ] && [ -n "$b_listen" ] || die "start needs --a-listen and --b-listen"
  if pid=$(proxy_pid); then die "proxy already running (pid $pid): run check or stop first"; fi

  mkdir -p "$STATE"
  nohup python3 -I "$HERE/udp_impair.py" "${args[@]}" > "$LOG" 2>&1 < /dev/null &
  pid=$!
  echo "$pid" > "$PIDF"
  sleep 0.5
  if ! kill -0 "$pid" 2>/dev/null; then
    cat "$LOG" >&2; rm -f "$PIDF"; die "udp_impair.py exited at start"
  fi

  [ "$ggpo_delay" != 0 ] && hooks="$hooks 'ggpo.network.delay=$ggpo_delay'"
  [ "$ggpo_oop" != 0 ] && hooks="$hooks 'ggpo.oop.percent=$ggpo_oop'"
  echo "proxy pid $pid, log $LOG"
  echo "copy A: remote 127.0.0.1:$a_listen; launch with: env$hooks <copy A command>"
  echo "copy B: remote 127.0.0.1:$b_listen; launch with: env$hooks <copy B command>"
}

cmd_check() {
  [ $# -eq 2 ] || die "usage: rollback-run.sh check LOG_A LOG_B"
  stop_proxy
  if [ -f "$LOG" ]; then echo "proxy:"; cat "$LOG"; fi
  python3 -I "$HERE/checkpoints.py" "$1" "$2"
}

cmd_stop() {
  stop_proxy
  if [ -f "$LOG" ]; then echo "proxy:"; cat "$LOG"; fi
}

case ${1:-} in
  start) shift; cmd_start "$@" ;;
  check) shift; cmd_check "$@" ;;
  stop) cmd_stop ;;
  *) sed -n 2,22p "$0"; exit 2 ;;
esac
exit $?
