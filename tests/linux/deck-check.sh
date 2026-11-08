#!/usr/bin/env bash
# The read-only check on a real Steam Deck (or any Linux box with Steam): copies install-linux.sh and steam-shortcut.py
# to a temp folder there, lists the non-Steam shortcuts, locates the game, runs the installer's --dry-run for the Steam
# game and for a Community copy under ~/Games, then removes the temp folder. No Steam file is written: the dry run
# prints the writes it would make. From Windows: wsl -e bash tests/linux/deck-check.sh deck@192.168.0.178
set -euo pipefail

HOST=${1:?usage: deck-check.sh user@host}
REPO=$(realpath "$(dirname "$(realpath "$0")")/../..")
SSH=(ssh -o BatchMode=yes -o ConnectTimeout=10 "$HOST")

DIR=$("${SSH[@]}" 'mktemp -d /tmp/sfxt-deck-check.XXXX')
scp -q -o BatchMode=yes "$REPO/scripts/linux/install-linux.sh" "$REPO/scripts/linux/steam-shortcut.py" "$HOST:$DIR/"
# The remote script is quoted ('EOF'): every $ below is expanded on the Deck; the folder comes in as $1.
"${SSH[@]}" bash -s -- "$DIR" <<-'EOF'
	set -u
	cd "$1"
	echo "== system: $(. /etc/os-release && echo "$PRETTY_NAME"), $(python3 --version), bash $BASH_VERSION"
	echo "== Steam running: $(pgrep -x steam >/dev/null && echo yes || echo no)"
	STEAM=
	for d in ~/.steam/steam ~/.local/share/Steam ~/.var/app/com.valvesoftware.Steam/.local/share/Steam; do
		[ -d "$d/steamapps" ] && STEAM=$(realpath "$d") && break
	done
	echo "== Steam root: ${STEAM:-none}"
	if [ -n "$STEAM" ]; then
		echo "== shortcuts"; python3 -I steam-shortcut.py list --steam "$STEAM" || true
		echo "== locate 209120"; python3 -I steam-shortcut.py locate --steam "$STEAM" || true
		echo "== dry run, Steam game"; bash install-linux.sh --dry-run || true
		GAME=$(find ~/Games -maxdepth 4 -name SFTK.exe -printf '%h\n' 2>/dev/null | head -n1)
		if [ -n "$GAME" ]; then
			echo "== dry run, Community copy $GAME"; bash install-linux.sh --dry-run --game-dir "$GAME" || true
		fi
	fi
	cd / && rm -r -- "$1"
	echo "== temp folder removed"
EOF
