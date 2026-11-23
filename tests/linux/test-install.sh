#!/usr/bin/env bash
# Runs scripts/linux/install-linux.sh against copies of the fake Steam tree (tests/linux/fake-steam) with a fake
# package zip: a dry run, a Steam install with the shortcut, an update, the game entry, a Community install beside
# the game and one found under ~/Games, the patch reference, the refusals (bad checksum, game running, destination
# inside the game), a running Steam closed and started again (or kept with --keep-steam, or one that will not close),
# the two scripts run from a download folder with the package's pictures, the package's own linux folder, a Flatpak
# Steam, and the default release picked from a fake list. Linux or WSL; needs python3 and sha256sum.
# Nothing outside a temporary folder is touched: HOME and STEAM_ROOT point into it.
set -euo pipefail

HERE=$(dirname "$(realpath "$0")")
REPO=$(realpath "$HERE/../..")
INSTALL=$REPO/scripts/linux/install-linux.sh
STEAM_PY=$REPO/scripts/linux/steam-shortcut.py
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
PASS=0 FAIL=0

ok() { PASS=$((PASS + 1)); echo "ok   $*"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $*"; }
check() { local what=$1; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }

# A fresh tree per case; prints its root.
tree() {
	local root
	root=$(mktemp -d "$TMP/case.XXXX")
	cp -a "$HERE/fake-steam/." "$root/"
	sed -e "s#@STEAM@#$root/steam#" -e "s#@LIBRARY@#$root/library#" \
		"$root/steam/steamapps/libraryfolders.vdf.in" >"$root/steam/steamapps/libraryfolders.vdf"
	# One shortcut of the user's own, which every run must keep.
	python3 -I -B - "$STEAM_PY" "$root/steam/userdata/12345678/config/shortcuts.vdf" <<-'EOF'
		import importlib.util, sys
		spec = importlib.util.spec_from_file_location("ss", sys.argv[1]); ss = importlib.util.module_from_spec(spec); spec.loader.exec_module(ss)
		open(sys.argv[2], "wb").write(ss.write_binary_vdf({"shortcuts": {"0": {"appid": -1, "AppName": "Other game", "Exe": '"/x"'}}}))
	EOF
	mkdir -p "$root/home"
	echo "$root"
}

# The package as scripts/package.ps1 makes it: files at the top, SHA256SUMS in upper case with CRLF.
PKG=$TMP/pkg
mkdir -p "$PKG/files"
for f in sfxt-ember-launcher.exe SfxtSidecar.dll sfxt-bridge.exe README.txt; do echo "fake $f" >"$PKG/files/$f"; done
(cd "$PKG/files" && python3 -I -m zipfile -c ../sfxt-ember-1.0.0.zip ./*)
printf '%s  sfxt-ember-1.0.0.zip\r\n%s  sfxt-ember-1.0.0-setup.exe\r\n' \
	"$(sha256sum "$PKG/sfxt-ember-1.0.0.zip" | cut -d' ' -f1 | tr a-f A-F)" "$(printf '0%.0s' {1..64})" >"$PKG/sfxt-ember-1.0.0-SHA256SUMS.txt"

# Fake process tools. bin-idle: nothing runs. bin-steam: Steam runs until "steam -shutdown" (never with
# FAKE_STEAM_STUCK), "steam" alone starts it again; the game runs with FAKE_GAME. Both record in $FAKE_STATE.
mkdir -p "$TMP/bin-idle" "$TMP/bin-steam"
printf '#!/bin/sh\nexit 1\n' >"$TMP/bin-idle/pgrep"
cat >"$TMP/bin-steam/pgrep" <<-'EOF'
	#!/bin/sh
	case "$*" in
		*"-x steam"*) [ ! -e "$FAKE_STATE/stopped" ] ;;
		*) [ -n "${FAKE_GAME:-}" ] ;;
	esac
EOF
cat >"$TMP/bin-steam/steam" <<-'EOF'
	#!/bin/sh
	case " $* " in
		*" -shutdown "*) [ -n "${FAKE_STEAM_STUCK:-}" ] || touch "$FAKE_STATE/stopped" ;;
		*) touch "$FAKE_STATE/started" ;;
	esac
EOF
# Not Game Mode; systemd-run runs its command here.
printf '#!/bin/sh\nexit 1\n' >"$TMP/bin-steam/systemctl"
# shellcheck disable=SC2016 # the fake's own script: it expands when it runs
printf '#!/bin/sh\nwhile [ "${1#-}" != "$1" ]; do shift; done\nexec "$@"\n' >"$TMP/bin-steam/systemd-run"
chmod +x "$TMP"/bin-*/*
run() { # root, bin dir, install args...
	local root=$1 bin=$2; shift 2
	mkdir -p "$root/state"
	FAKE_STATE=$root/state HOME=$root/home STEAM_ROOT=$root/steam PATH=$bin:$PATH bash "$INSTALL" "$@" >"$root/out.txt" 2>&1
}
fingerprint() { (cd "$1" && find . -path ./out.txt -prune -o -type f -print0 | sort -z | xargs -0 sha256sum); }
shortcuts() { python3 -I "$STEAM_PY" list --steam "$1/steam"; }

# 1. Dry run: finds everything, writes nothing.
R=$(tree); before=$(fingerprint "$R")
check "dry run exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip" --dry-run
check "dry run writes nothing" test "$before" = "$(fingerprint "$R")"
check "dry run names the prefix" grep -q "would install 4 files to $R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember" "$R/out.txt"
check "dry run shows the shortcut write" grep -q "would write .*shortcuts.vdf" "$R/out.txt"
check "dry run checks the SHA-256" grep -q "SHA-256 checked" "$R/out.txt"
check "dry run names an unknown SFTK.exe" grep -q "SFTK.exe: a build SFxT Ember does not know" "$R/out.txt"

# 2. Steam install with the shortcut, then the same again (an update).
R=$(tree)
check "install exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip"
DEST=$R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember
check "package in the game's prefix" test -f "$DEST/sfxt-ember-launcher.exe"
check "nothing in the game's folder" test "$(ls "$R/library/steamapps/common/Street Fighter X Tekken")" = SFTK.exe
LIST=$(shortcuts "$R")
check "user's shortcut kept" grep -q "name 'Other game'" <<<"$LIST"
check "shortcut written" grep -q "name 'SFxT Ember Netplay' exe \"$DEST/sfxt-ember-launcher.exe\"" <<<"$LIST"
check "install prints the run id" grep -q "steam://rungameid/[0-9]*)" "$R/out.txt"
check "install names the logs in the game's prefix" grep -qF "Logs: $R/library/steamapps/compatdata/209120/pfx/drive_c/users/steamuser/AppData/Roaming/sfxt" "$R/out.txt"
check "shortcut uses the game's prefix and folder" grep -qF "STEAM_COMPAT_DATA_PATH=\"$R/library/steamapps/compatdata/209120\" %command% --game \"Z:$R/library/steamapps/common/Street Fighter X Tekken\"" <<<"$LIST"
APPID=$(sed -n "s/.*appid \([0-9]*\) name 'SFxT Ember Netplay'.*/\1/p" <<<"$LIST")
GRID=$R/steam/userdata/12345678/config/grid
for f in "$APPID.png" "${APPID}p.png" "${APPID}_hero.png" "${APPID}_logo.png" "${APPID}_icon.png" "$APPID.json"; do
	check "picture $f" test -f "$GRID/$f"
done
check "Proton mapped" grep -q "\"$APPID\"" "$R/steam/config/config.vdf"
check "other Proton mapping kept" grep -q '"45760"' "$R/steam/config/config.vdf"
echo "user setting" >"$DEST/sfxt.env"
check "update exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip"
check "update keeps one entry" test "$(shortcuts "$R" | grep -c "SFxT Ember Netplay")" = 1
check "update keeps sfxt.env" grep -q "user setting" "$DEST/sfxt.env"
check "update says updating" grep -q "Updating $DEST" "$R/out.txt"

# 3. The game's own entry starts the launcher.
R=$(tree)
check "game entry exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip" --entry game
check "game entry swaps SFTK.exe" grep -qF "SFxT-Ember/sfxt-ember-launcher.exe}" "$R/steam/userdata/12345678/config/localconfig.vdf"
check "game entry passes the folder" grep -qF -- "--game \\\"Z:$R/library/steamapps/common/Street Fighter X Tekken\\\"" "$R/steam/userdata/12345678/config/localconfig.vdf"
check "other game's options kept" grep -qF '"PROTON_LOG=1 %command%"' "$R/steam/userdata/12345678/config/localconfig.vdf"
check "no shortcut for the game entry" test "$(shortcuts "$R" | grep -c "SFxT Ember Netplay" || true)" = 0

# 4. Community install: beside the game's folder, the shortcut's own prefix.
R=$(tree)
check "community exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip" --game-dir "$R/community/Street Fighter X Tekken"
check "community beside the game" test -f "$R/community/SFxT-Ember/sfxt-ember-launcher.exe"
check "community game folder untouched" test "$(ls "$R/community/Street Fighter X Tekken")" = SFTK.exe
LIST=$(shortcuts "$R")
check "community shortcut has no game prefix" grep -qF "options 'SFXT_EMBER=1 %command% --game \"Z:$R/community/Street Fighter X Tekken\"'" <<<"$LIST"
APPID=$(sed -n "s/.*appid \([0-9]*\) name 'SFxT Ember Netplay'.*/\1/p" <<<"$LIST")
check "community logs in the shortcut's prefix" grep -qF "Logs: $R/steam/steamapps/compatdata/$APPID/pfx/" "$R/out.txt"

# A Community copy found by itself: no Steam game, one SFTK.exe under ~/Games.
R=$(tree); rm "$R/library/steamapps/appmanifest_209120.acf"
mkdir -p "$R/home/Games"; mv "$R/community/Street Fighter X Tekken" "$R/home/Games/"
check "community found: exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip"
check "community found under ~/Games" grep -qF "Game: $R/home/Games/Street Fighter X Tekken (not Steam's)" "$R/out.txt"
check "community found: installed beside it" test -f "$R/home/Games/SFxT-Ember/sfxt-ember-launcher.exe"
mkdir -p "$R/home/Games/copy2"; cp "$R/home/Games/Street Fighter X Tekken/SFTK.exe" "$R/home/Games/copy2/"
check "two community copies: refused" bash -c "! FAKE_STATE=$R HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' >'$R/out.txt' 2>&1"
check "two community copies: both named" grep -q "several game folders found.*copy2" "$R/out.txt"

# The patch reference goes into the launch line as a Wine path.
R=$(tree)
check "patch reference exits 0" run "$R" "$TMP/bin-idle" --zip "$PKG/sfxt-ember-1.0.0.zip" --patch-reference "$R/community/Street Fighter X Tekken"
check "patch reference in the launch line" grep -qF -- "--game \"Z:$R/library/steamapps/common/Street Fighter X Tekken\" --patch-reference \"Z:$R/community/Street Fighter X Tekken\"" <<<"$(shortcuts "$R")"
check "community refuses --entry game" bash -c "! HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' --game-dir '$R/community/Street Fighter X Tekken' --entry game >/dev/null 2>&1"

# 5. Refusals.
R=$(tree); cp "$PKG/sfxt-ember-1.0.0-SHA256SUMS.txt" "$TMP/sums.bak"
sed -i -e 's/^0/1/;t' -e 's/^./0/' "$PKG/sfxt-ember-1.0.0-SHA256SUMS.txt"
check "bad checksum refused" bash -c "! HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' >'$R/out.txt' 2>&1"
check "bad checksum explained" grep -q "does not match its SHA-256" "$R/out.txt"
check "bad checksum installs nothing" test ! -e "$R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember"
cp "$TMP/sums.bak" "$PKG/sfxt-ember-1.0.0-SHA256SUMS.txt"

R=$(tree)
check "Steam running: exits 0" run "$R" "$TMP/bin-steam" --zip "$PKG/sfxt-ember-1.0.0.zip"
check "Steam running: closed first" grep -q "Closing Steam to add the entry" "$R/out.txt"
check "Steam running: entry written" grep -q "name 'SFxT Ember Netplay'" <<<"$(shortcuts "$R")"
check "Steam running: started again" test -e "$R/state/started"
check "Steam running: says so" grep -q "Steam started again" "$R/out.txt"

R=$(tree); before=$(fingerprint "$R/steam")
check "--keep-steam: exits 0" run "$R" "$TMP/bin-steam" --zip "$PKG/sfxt-ember-1.0.0.zip" --keep-steam
check "--keep-steam: Steam files untouched" test "$before" = "$(fingerprint "$R/steam")"
check "--keep-steam: manual steps" grep -q "Add a Non-Steam Game" "$R/out.txt"
check "--keep-steam: Steam not closed" test ! -e "$R/state/stopped"

R=$(tree); before=$(fingerprint "$R/steam"); mkdir -p "$R/state"
check "Steam stuck: fails" bash -c "! FAKE_STEAM_STUCK=1 STEAM_CLOSE_WAIT=1 FAKE_STATE=$R/state HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-steam:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' >'$R/out.txt' 2>&1"
check "Steam stuck: Steam files untouched" test "$before" = "$(fingerprint "$R/steam")"
check "Steam stuck: manual steps" grep -q "Steam did not close" "$R/out.txt"
check "Steam stuck: not started a second time" test ! -e "$R/state/started"

R=$(tree); mkdir -p "$R/state"
check "game running: refused" bash -c "! FAKE_GAME=1 FAKE_STATE=$R/state HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-steam:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' >'$R/out.txt' 2>&1"
check "game running: explained" grep -q "quit Street Fighter X Tekken first" "$R/out.txt"
check "game running: nothing installed" test ! -e "$R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember"

R=$(tree)
check "dest in the game folder refused" bash -c "HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' --dest '$R/library/steamapps/common/Street Fighter X Tekken/Ember' 2>&1 | grep -q 'inside the game'"
check "no Steam game and no --game-dir refused" bash -c "rm '$R/library/steamapps/appmanifest_209120.acf'; HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' 2>&1 | grep -q 'Pass --game-dir'"

# 6. The two scripts as a player downloads them (a folder of their own, no checkout around them): the pictures come
# from the package's assets/brand (scripts/package.ps1), not from the repository.
DL=$TMP/download
mkdir -p "$DL" "$TMP/pkg-brand/files/assets/brand"
cp "$INSTALL" "$STEAM_PY" "$DL/"
for f in sfxt-ember-launcher.exe SfxtSidecar.dll sfxt-bridge.exe README.txt; do echo "fake $f" >"$TMP/pkg-brand/files/$f"; done
for s in icon wide portrait hero logo; do echo "package $s" >"$TMP/pkg-brand/files/assets/brand/sfxt-ember-$s.png"; done
(cd "$TMP/pkg-brand/files" && python3 -I -m zipfile -c ../sfxt-ember-1.0.0.zip ./*)
R=$(tree)
check "downloaded installer exits 0" bash -c "HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$DL/install-linux.sh' --zip '$TMP/pkg-brand/sfxt-ember-1.0.0.zip' >'$R/out.txt' 2>&1"
check "downloaded installer finds the package's pictures" bash -c "! grep -q 'No SFxT Ember pictures' '$R/out.txt'"
check "package pictures installed" test -f "$R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember/assets/brand/sfxt-ember-icon.png"
APPID=$(shortcuts "$R" | sed -n "s/.*appid \([0-9]*\) name 'SFxT Ember Netplay'.*/\1/p")
GRID=$R/steam/userdata/12345678/config/grid
for f in "$APPID.png:wide" "${APPID}p.png:portrait" "${APPID}_hero.png:hero" "${APPID}_logo.png:logo" "${APPID}_icon.png:icon"; do
	check "picture ${f%%:*} from the package" grep -qx "package ${f##*:}" "$GRID/${f%%:*}"
done

# The package's own linux folder (scripts/package.ps1): run from an extracted package, the script installs that
# package; run again from the install, it finds Ember already in place and only rewrites the entry.
X=$TMP/extracted
mkdir -p "$X"
(cd "$X" && python3 -I -m zipfile -e "$TMP/pkg-brand/sfxt-ember-1.0.0.zip" .)
mkdir -p "$X/linux"; cp "$INSTALL" "$STEAM_PY" "$X/linux/"
R=$(tree); DEST=$R/library/steamapps/compatdata/209120/pfx/drive_c/SFxT-Ember
check "from the package: exits 0" bash -c "FAKE_STATE=$R HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$X/linux/install-linux.sh' >'$R/out.txt' 2>&1"
check "from the package: names it" grep -qF "Package: the extracted one at $X" "$R/out.txt"
check "from the package: installed" test -f "$DEST/sfxt-ember-launcher.exe"
check "from the package: its linux folder too" test -f "$DEST/linux/install-linux.sh"
check "from the install: exits 0" bash -c "FAKE_STATE=$R HOME=$R/home STEAM_ROOT=$R/steam PATH=$TMP/bin-idle:\$PATH bash '$DEST/linux/install-linux.sh' >'$R/out.txt' 2>&1"
check "from the install: already in place" grep -qF "Ember is already in $DEST" "$R/out.txt"
check "from the install: one entry" test "$(shortcuts "$R" | grep -c "SFxT Ember Netplay")" = 1

# A Flatpak Steam: found by its folder, and told to allow a game folder outside its sandbox.
R=$(tree); FP=$R/home/.var/app/com.valvesoftware.Steam/.local/share
mkdir -p "$FP"; mv "$R/steam" "$FP/Steam"
sed -e "s#@STEAM@#$FP/Steam#" -e "s#@LIBRARY@#$R/library#" "$FP/Steam/steamapps/libraryfolders.vdf.in" >"$FP/Steam/steamapps/libraryfolders.vdf"
check "flatpak: exits 0" bash -c "FAKE_STATE=$R HOME=$R/home PATH=$TMP/bin-idle:\$PATH bash '$INSTALL' --zip '$PKG/sfxt-ember-1.0.0.zip' --game-dir '$R/community/Street Fighter X Tekken' >'$R/out.txt' 2>&1"
check "flatpak: found" grep -qF "Steam: $FP/Steam (flatpak)" "$R/out.txt"
check "flatpak: override for the game folder" grep -qF "flatpak override --user --filesystem=\"$R/community/Street Fighter X Tekken\" com.valvesoftware.Steam" "$R/out.txt"
check "flatpak: shortcut written" test -f "$FP/Steam/userdata/12345678/config/shortcuts.vdf"

# 7. The default build: the newest numbered release, not the nightly that CI recreates (first in the list) every night;
# the nightly only when the repository has nothing else. A fake curl answers with the release list.
mkdir -p "$TMP/bin-gh"
cp "$TMP/bin-idle/pgrep" "$TMP/bin-gh/pgrep"
cat >"$TMP/bin-gh/curl" <<-'EOF'
	#!/bin/sh
	cat "$FAKE_RELEASES"
EOF
chmod +x "$TMP/bin-gh/curl"
release() { # tag, draft, zip url
	printf '{"tag_name": "%s", "draft": %s, "assets": [{"name": "sfxt-ember-%s.zip", "browser_download_url": "%s"},
		{"name": "sfxt-ember-%s-SHA256SUMS.txt", "browser_download_url": "%s.sums"}]}' "$1" "$2" "$1" "$3" "$1" "$3"
}
export FAKE_RELEASES=$TMP/releases.json
printf '[%s, %s, %s]' "$(release nightly false https://x/nightly.zip)" "$(release v1.0.1 true https://x/draft.zip)" \
	"$(release v1.0.0 false https://x/v1.0.0.zip)" >"$FAKE_RELEASES"
R=$(tree)
check "latest: dry run exits 0" run "$R" "$TMP/bin-gh" --dry-run
check "latest skips the nightly and the draft" grep -q "would download https://x/v1.0.0.zip$" "$R/out.txt"
# GitHub's own order (Beta 14 era): beta.9 listed before beta.14, and a stable release beats its betas.
printf '[%s, %s, %s]' "$(release v1.0.0-beta.9 false https://x/b9.zip)" "$(release v1.0.0-beta.14 false https://x/b14.zip)" \
	"$(release v1.0.0-beta.13 false https://x/b13.zip)" >"$FAKE_RELEASES"
R=$(tree)
check "latest by version: dry run exits 0" run "$R" "$TMP/bin-gh" --dry-run
check "latest picks beta.14 over beta.9" grep -q "would download https://x/b14.zip$" "$R/out.txt"
printf '[%s, %s]' "$(release v1.0.0-beta.14 false https://x/b14.zip)" "$(release v1.0.0 false https://x/v100.zip)" >"$FAKE_RELEASES"
R=$(tree)
check "latest stable: dry run exits 0" run "$R" "$TMP/bin-gh" --dry-run
check "latest picks 1.0.0 over its betas" grep -q "would download https://x/v100.zip$" "$R/out.txt"
printf '[%s]' "$(release nightly false https://x/nightly.zip)" >"$FAKE_RELEASES"
R=$(tree)
check "latest with only a nightly: dry run exits 0" run "$R" "$TMP/bin-gh" --dry-run
check "latest falls back to the nightly" grep -q "would download https://x/nightly.zip$" "$R/out.txt"

echo "test-install: $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
