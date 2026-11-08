#!/usr/bin/env bash
# Installs or updates SFxT Ember Netplay for Street Fighter X Tekken under Proton (Linux, Steam Deck). Run it again to
# update. Ported from SF4 Ember's scripts/install-linux.sh; see docs/guides/LINUX.md.
#
#   install-linux.sh [options] [version]     version: 1.0.0, nightly, or latest (default: the newest numbered build,
#                                            else the nightly)
#
#   --zip FILE        install this package instead of downloading one (its SHA256SUMS beside it is checked if present)
#   --game-dir DIR    a Community (non-Steam) install: the folder with SFTK.exe. Without it, the Steam game (209120)
#   --entry KIND      shortcut (default): a non-Steam entry "SFxT Ember Netplay" with Proton and the pictures
#                     game: the game's own Steam entry starts Ember (Steam game only) · none: no Steam entry
#   --name NAME       the shortcut's name
#   --proton TOOL     compatibility tool for the shortcut (default proton_experimental; e.g. proton_9)
#   --dest DIR        where Ember goes (default: drive_c/SFxT-Ember in the game's prefix; ~/Games/SFxT-Ember for a
#                     Community install, which gets the shortcut's own prefix)
#   --dry-run         find everything and print what would be written; downloads and writes nothing
#
# Environment: STEAM_ROOT (the Steam folder; found otherwise: native, Flatpak or Snap).
set -euo pipefail

REPO=FRaccie/SFXT-Ember          # the public downloads repository (CI publishes every build there)
APPID=209120                     # Street Fighter X Tekken on Steam
LAUNCHER=sfxt-ember-launcher.exe # the package's entry point (scripts/package.ps1)
HERE=$(dirname "$(realpath "$0")")

die() { echo "install-linux: $*" >&2; exit 1; }
say() { echo "$*"; }

VERSION=latest ENTRY=shortcut NAME="SFxT Ember Netplay" PROTON=proton_experimental
ZIP='' GAME_DIR='' DEST='' DRY=''
while [ $# -gt 0 ]; do
	case $1 in
		--zip) ZIP=$(realpath "${2:?--zip needs a file}"); shift ;;
		--game-dir) GAME_DIR=$(realpath "${2:?--game-dir needs a folder}"); shift ;;
		--entry) ENTRY=${2:?--entry needs shortcut, game or none}; shift ;;
		--name) NAME=${2:?--name needs a name}; shift ;;
		--proton) PROTON=${2:?--proton needs a tool id}; shift ;;
		--dest) DEST=${2:?--dest needs a folder}; shift ;;
		--dry-run) DRY=1 ;;
		-h|--help) sed -n '2,/^set -eu/{/^set/d;s/^# \{0,1\}//;p}' "$0"; exit 0 ;;
		-*) die "unknown option $1 (see --help)" ;;
		*) VERSION=$1 ;;
	esac
	shift
done
case $ENTRY in shortcut|game|none) ;; *) die "--entry is shortcut, game or none" ;; esac

command -v python3 >/dev/null || die "need python3"
[ -n "$ZIP" ] || [ -n "$DRY" ] || command -v curl >/dev/null || die "need curl (or --zip)"
STEAM_PY=$HERE/steam-shortcut.py
[ -f "$STEAM_PY" ] || die "steam-shortcut.py is missing beside this script; keep the two together"
steam_py() { python3 -I "$STEAM_PY" "$@"; }
# Wine's Z: drive is the Linux root, so this is how the launcher inside the prefix sees a Linux path.
wine_path() { printf 'Z:%s' "$1"; }

# 1. Steam: native, Flatpak or Snap.
if [ -z "${STEAM_ROOT:-}" ]; then
	for d in ~/.steam/steam ~/.local/share/Steam ~/.var/app/com.valvesoftware.Steam/.local/share/Steam ~/snap/steam/common/.local/share/Steam; do
		[ -d "$d/steamapps" ] && STEAM_ROOT=$(realpath "$d") && break
	done
fi
[ -d "${STEAM_ROOT:-}/steamapps" ] || die "Steam not found; set STEAM_ROOT=/path/to/Steam"
say "Steam: $STEAM_ROOT"

# 2. The game: a Community folder given, else the Steam library that has app 209120 and its Proton prefix.
COMPAT=
if [ -n "$GAME_DIR" ]; then
	[ -f "$GAME_DIR/SFTK.exe" ] || die "no SFTK.exe in $GAME_DIR"
	[ "$ENTRY" != game ] || die "--entry game needs the Steam game; a Community install uses a shortcut"
	DEST=${DEST:-$HOME/Games/SFxT-Ember}
	say "Community install: $GAME_DIR"
else
	LOCATE=$(steam_py locate --steam "$STEAM_ROOT" --appid "$APPID") ||
		die "Street Fighter X Tekken ($APPID) is not in any Steam library. For a Community install, pass --game-dir."
	GAME_DIR=$(sed -n 's/^GAMEDIR=//p' <<<"$LOCATE")
	COMPAT=$(sed -n 's/^COMPAT=//p' <<<"$LOCATE")
	say "Game: $GAME_DIR"
	[ -d "$COMPAT/pfx/drive_c" ] ||
		die "no Proton prefix at $COMPAT. Start the game once from Steam with Proton, then run this again."
	DEST=${DEST:-$COMPAT/pfx/drive_c/SFxT-Ember}
fi
DEST=$(realpath -m "$DEST")
# Both paths end up in a Steam launch line; characters that would need shell quoting there are refused.
case $GAME_DIR$DEST in *[\"\'\`\$\\\&!]*) die "move the game and --dest to paths without quotes, \$, \\, & or !" ;; esac
# Nothing of Ember goes in the game's folder (the launcher injects from its own).
case "$DEST/" in "$(realpath "$GAME_DIR")"/*) die "--dest is inside the game's folder; pick another" ;; esac

# 3. The package: given, or the release asset from GitHub with its published SHA-256.
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
release_assets() {
	# Prints "<zip url> <sums url>" for the release asked for. Every build is a prerelease, so "latest" is the newest
	# one GitHub lists (its /releases/latest skips prereleases) other than the nightly, which CI recreates every night
	# (so it is nearly always first) and stops playing online 7 days after it was built. Only a repo with nothing else gets the nightly.
	local api=https://api.github.com/repos/$REPO/releases
	case $VERSION in
		latest) curl -fsSL "$api?per_page=10" ;;
		nightly) curl -fsSL "$api/tags/nightly" ;;
		*) curl -fsSL "$api/tags/v${VERSION#v}" ;;
	esac | python3 -I -c '
import json, re, sys
data = json.load(sys.stdin)
if isinstance(data, list):
    built = [r for r in data if not r.get("draft")]
    release = next((r for r in built if r.get("tag_name") != "nightly"), built[0] if built else None)
else:
    release = data
assets = {a["name"]: a["browser_download_url"] for a in (release or {}).get("assets", [])}
zips = [n for n in assets if re.fullmatch(r"sfxt-ember-.+\.zip", n) and not n.endswith("-symbols.zip")]
sums = [n for n in assets if n.endswith("-SHA256SUMS.txt")]
if len(zips) != 1 or len(sums) != 1: sys.exit("release %s has no single zip and SHA256SUMS" % (release or {}).get("tag_name"))
print(assets[zips[0]], assets[sums[0]])'
}
verify_zip() { # zip, sums file: the zip's line must be there and match (sums are written in upper case on Windows).
	local want have
	want=$(tr -d '\r' <"$2" | awk -v n="$(basename "$1")" '$2 == n { print tolower($1) }')
	[ -n "$want" ] || die "$(basename "$2") does not list $(basename "$1")"
	have=$(sha256sum "$1" | cut -d' ' -f1)
	[ "$want" = "$have" ] || die "$(basename "$1") does not match its SHA-256; download it again"
}
if [ -n "$ZIP" ]; then
	SUMS=$(grep -l -F "  $(basename "$ZIP")" "$(dirname "$ZIP")"/*-SHA256SUMS.txt 2>/dev/null | head -n1 || true)
	if [ -n "$SUMS" ]; then verify_zip "$ZIP" "$SUMS"; say "Package: $ZIP (SHA-256 checked)"; else say "Package: $ZIP (no SHA256SUMS beside it, not checked)"; fi
elif [ -n "$DRY" ]; then
	# Reading the release list is harmless, and shows the network and the release are there before a real run.
	if command -v curl >/dev/null && read -r ZIP_URL SUMS_URL < <(release_assets); then
		say "Package: would download $ZIP_URL"
	else
		say "Package: could not read release $VERSION from github.com/$REPO (a real run would stop here)"
	fi
else
	read -r ZIP_URL SUMS_URL < <(release_assets) || die "could not read release $VERSION from github.com/$REPO"
	ZIP=$WORK/$(basename "$ZIP_URL")
	say "Downloading $(basename "$ZIP")"
	curl -fL --progress-bar -o "$ZIP" "$ZIP_URL"
	curl -fsSL -o "$WORK/SHA256SUMS.txt" "$SUMS_URL"
	verify_zip "$ZIP" "$WORK/SHA256SUMS.txt"
fi

# 4. Extract over the install (an update keeps sfxt.env and anything else of the user's).
if [ -n "$ZIP" ]; then
	mkdir -p "$WORK/x"
	python3 -I -m zipfile -e "$ZIP" "$WORK/x"
	SRC=$WORK/x
	# package.ps1 zips the files at the top; tolerate one wrapping folder as well.
	TOP=("$SRC"/*)
	if [ ${#TOP[@]} = 1 ] && [ -d "${TOP[0]}" ]; then SRC=${TOP[0]}; fi
	[ -f "$SRC/$LAUNCHER" ] || die "$(basename "$ZIP") has no $LAUNCHER; is it an SFxT Ember package?"
	if [ -n "$DRY" ]; then
		say "would install $(find "$SRC" -type f | wc -l) files to $DEST"
	else
		if [ -d "$DEST" ]; then say "Updating $DEST"; else say "Installing to $DEST"; fi
		mkdir -p "$DEST" && cp -a "$SRC"/. "$DEST"/
	fi
fi
EXE=$DEST/$LAUNCHER

# 5. The Steam entry. The launcher gets the game's folder: inside Proton it cannot read the Linux Steam libraries.
GAME_ARG="--game \"$(wine_path "$GAME_DIR")\""
# The pictures: from the package (assets/brand, see package.ps1), else from this checkout.
BRAND=
for d in "$DEST/assets/brand" "$HERE/../../assets/brand"; do [ -f "$d/sfxt-ember-icon.png" ] && BRAND=$(realpath "$d") && break; done
if [ -z "$BRAND" ] && [ -n "$ZIP" ] && [ -f "$SRC/assets/brand/sfxt-ember-icon.png" ]; then BRAND=$SRC/assets/brand; fi
DRY_ARG=(); [ -z "$DRY" ] || DRY_ARG=(--dry-run)
manual_steps() {
	say "Add it to Steam by hand:"
	say "  1. Steam > Add a Non-Steam Game > Browse > $EXE"
	say "  2. Properties > Launch options:"
	if [ -n "$COMPAT" ]; then say "       STEAM_COMPAT_DATA_PATH=\"$COMPAT\" %command% $GAME_ARG"; else say "       %command% $GAME_ARG"; fi
	say "  3. Properties > Compatibility > force $PROTON (or your usual Proton)."
}
# Steam rewrites its files from memory when it exits, so the entry is written only while it is closed.
STEAM_UP=; pgrep -x steam >/dev/null 2>&1 && STEAM_UP=1
if [ "$ENTRY" = none ]; then
	say "No Steam entry (--entry none)."
	manual_steps
elif [ -n "$STEAM_UP" ] && [ -z "$DRY" ]; then
	say "Steam is running, so the Steam entry was not written. Close Steam (on a Deck: Desktop Mode, then quit Steam"
	say "from its tray icon) and run this again, or:"
	manual_steps
	exit 0
elif [ "$ENTRY" = game ]; then
	[ -z "$STEAM_UP" ] || say "(Steam is running: a real run would stop here and print the manual steps)"
	steam_py game-entry --steam "$STEAM_ROOT" --exe "$EXE" --appid "$APPID" --args "$GAME_ARG" "${DRY_ARG[@]}"
	say "Play Street Fighter X Tekken from Steam; it starts SFxT Ember now. Clear its launch options to undo."
else
	[ -z "$STEAM_UP" ] || say "(Steam is running: a real run would stop here and print the manual steps)"
	OPTIONS="%command% $GAME_ARG"
	# In the game's prefix the shortcut uses the game's Proton prefix (one save, one Wine setup); a Community install
	# gets the shortcut's own prefix, made by Steam on its first start.
	[ -z "$COMPAT" ] || OPTIONS="STEAM_COMPAT_DATA_PATH=\"$COMPAT\" $OPTIONS"
	PICTURES=()
	if [ -n "$BRAND" ]; then
		PICTURES=(--icon "$BRAND/sfxt-ember-icon.png" --wide "$BRAND/sfxt-ember-wide.png" --portrait "$BRAND/sfxt-ember-portrait.png"
			--hero "$BRAND/sfxt-ember-hero.png" --logo "$BRAND/sfxt-ember-logo.png")
	else
		say "No SFxT Ember pictures found; the entry gets Steam's default art."
	fi
	steam_py shortcut --steam "$STEAM_ROOT" --exe "$EXE" --name "$NAME" --launch-options "$OPTIONS" --compat "$PROTON" \
		"${PICTURES[@]}" "${DRY_ARG[@]}"
	say "Start Steam and play \"$NAME\"; it starts the game with SFxT Ember."
fi
say "Logs: <prefix>/pfx/drive_c/users/steamuser/AppData/Roaming/sfxt (sfxt.log, sfxt-launcher.log)"
[ -z "$DRY" ] || say "Dry run: nothing was downloaded or written."
