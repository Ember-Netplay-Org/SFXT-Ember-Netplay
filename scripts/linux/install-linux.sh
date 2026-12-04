#!/usr/bin/env bash
# Installs or updates SFxT Ember Netplay for Street Fighter X Tekken under Proton (Linux, Steam Deck). Run it again to
# update. Ported from SF4 Ember's Linux and Steam Deck installers; see docs/guides/LINUX.md.
#
#   install-linux.sh [options] [version]     version: 1.0.0, nightly, or latest (default: the newest numbered build,
#                                            else the nightly). Run from the linux folder of an extracted package, it
#                                            installs that package unless a version or --zip is given.
#
#   --zip FILE        install this package instead of downloading one (its SHA256SUMS beside it is checked if present)
#   --game-dir DIR    the game folder with SFTK.exe to play (the Complete PC Fix v1.2 copy). Without it: the one copy
#                     found (the Steam game 209120, or one Community copy under ~/Games, ~ or a memory card); with more
#                     than one, nothing is chosen for the player: they name one with --game-dir
#   --patch-reference DIR
#                     a Complete PC Fix v1.2 folder the launcher takes the data a Steam copy lacks
#                     from (the Ember SFxT Patch); read only, never written
#   --entry KIND      shortcut (default): a non-Steam entry "SFxT Ember Netplay" with Proton and the pictures
#                     game: the game's own Steam entry starts Ember (Steam game only) · none: no Steam entry
#   --name NAME       the shortcut's name
#   --proton TOOL     compatibility tool for the shortcut (default proton_experimental; e.g. proton_9)
#   --dest DIR        where Ember goes (default: drive_c/SFxT-Ember in the game's prefix; for a Community copy, the
#                     folder SFxT-Ember beside the game's folder, and the shortcut gets its own prefix)
#   --keep-steam      never close Steam: while it runs, print the manual steps instead of writing the entry
#   --dry-run         find everything and print what would be written; downloads and writes nothing
#
# Steam rewrites its files when it exits, so the entry is written while Steam is closed: a running Steam is closed
# first (on a Deck in Game Mode, its service) and started again afterwards.
# Environment: STEAM_ROOT (the Steam folder; found otherwise: native, Flatpak or Snap).
set -euo pipefail

REPO=FRaccie/SFXT-Ember          # the public downloads repository (CI publishes every build there)
APPID=209120                     # Street Fighter X Tekken on Steam
LAUNCHER=sfxt-ember-launcher.exe # the package's entry point (scripts/package.ps1)
HERE=$(dirname "$(realpath "$0")")
# SFTK.exe builds by the first 8 hex digits of their SHA-256 (docs/design/patch/VERSIONS.md).
declare -A BUILDS=([fc1d9604]="Complete PC Fix with the XLLN quick patch" [13d70093]="Complete PC Fix v1.2 / v1.1 (retail 1.4)"
	[e1b987b6]="Steam" [cfd1fe88]="retail 1.0")
UNSUPPORTED_BUILD=cfd1fe88      # pre-v2013; the sidecar has no addresses for it
STEAM_CLOSE_WAIT=${STEAM_CLOSE_WAIT:-60} # seconds to wait for Steam to exit

die() { echo "install-linux: $*" >&2; exit 1; }
say() { echo "$*"; }

VERSION=latest VERSION_GIVEN='' ENTRY=shortcut NAME="SFxT Ember Netplay" PROTON=proton_experimental
ZIP='' GAME_DIR='' DEST='' DRY='' REFERENCE='' KEEP_STEAM=''
while [ $# -gt 0 ]; do
	case $1 in
		--zip) ZIP=$(realpath "${2:?--zip needs a file}"); shift ;;
		--game-dir) GAME_DIR=$(realpath "${2:?--game-dir needs a folder}"); shift ;;
		--patch-reference) REFERENCE=$(realpath "${2:?--patch-reference needs a folder}"); shift ;;
		--entry) ENTRY=${2:?--entry needs shortcut, game or none}; shift ;;
		--name) NAME=${2:?--name needs a name}; shift ;;
		--proton) PROTON=${2:?--proton needs a tool id}; shift ;;
		--dest) DEST=${2:?--dest needs a folder}; shift ;;
		--keep-steam) KEEP_STEAM=1 ;;
		--dry-run) DRY=1 ;;
		-h|--help) sed -n '2,/^set -eu/{/^set/d;s/^# \{0,1\}//;p}' "$0"; exit 0 ;;
		-*) die "unknown option $1 (see --help)" ;;
		*) VERSION=$1 VERSION_GIVEN=1 ;;
	esac
	shift
done
case $ENTRY in shortcut|game|none) ;; *) die "--entry is shortcut, game or none" ;; esac
[ -z "$REFERENCE" ] || [ -d "$REFERENCE" ] || die "--patch-reference: no folder $REFERENCE"
# This script inside an extracted package (its linux folder, scripts/package.ps1): that package is the one to install.
PACKAGE_DIR=
if [ -z "$ZIP" ] && [ -z "$VERSION_GIVEN" ] && [ -f "$HERE/../$LAUNCHER" ]; then PACKAGE_DIR=$(realpath "$HERE/.."); fi

command -v python3 >/dev/null || die "need python3"
[ -n "$ZIP$PACKAGE_DIR" ] || [ -n "$DRY" ] || command -v curl >/dev/null || die "need curl (or --zip)"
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
STEAM_ROOT=$(realpath "$STEAM_ROOT")
# How this Steam is started and stopped; a Flatpak Steam also sees only its own folders and the ones it was given.
FLATPAK_HOME=$HOME/.var/app/com.valvesoftware.Steam
case $STEAM_ROOT/ in
	"$(realpath -m "$FLATPAK_HOME")"/*) STEAM_KIND=flatpak STEAM_CMD=(flatpak run com.valvesoftware.Steam) ;;
	"$(realpath -m ~/snap/steam)"/*) STEAM_KIND=snap STEAM_CMD=(snap run steam) ;;
	*) STEAM_KIND=native STEAM_CMD=(steam) ;;
esac
say "Steam: $STEAM_ROOT ($STEAM_KIND)"
steam_up() { pgrep -x steam >/dev/null 2>&1; }
RESTART=
close_steam() { # Game Mode runs Steam as a user service; restarting it any other way would leave gamescope.
	if systemctl --user -q is-active steam-launcher.service 2>/dev/null; then
		say "Closing Steam (Game Mode) to add the entry..."
		systemctl --user stop steam-launcher.service
		RESTART=service
	else
		say "Closing Steam to add the entry..."
		"${STEAM_CMD[@]}" -shutdown >/dev/null 2>&1 || true
		RESTART=desktop
	fi
	local _
	for _ in $(seq "$STEAM_CLOSE_WAIT"); do steam_up || return 0; sleep 1; done
	! steam_up
}
start_steam() {
	case $RESTART in
		service) systemctl --user start steam-launcher.service ;;
		desktop)
			if command -v systemd-run >/dev/null; then systemd-run --user --collect --quiet "${STEAM_CMD[@]}" >/dev/null 2>&1 || true
			else setsid "${STEAM_CMD[@]}" >/dev/null 2>&1 </dev/null & fi ;;
		*) return 0 ;;
	esac
	RESTART=
	say "Steam started again."
}

# 2. The game: a folder given, else the one copy found (the Steam library that has app 209120 and its Proton prefix, or one Community
# copy in the usual places); more than one, the player names it.
community_copies() { # SFTK.exe folders under ~/Games, ~ and memory cards, Steam libraries and hidden folders left out
	local d
	for d in ~/Games ~ /run/media; do
		[ -d "$d" ] || continue
		find "$d" -maxdepth 5 \( -name '.*' -o -name steamapps -o -name compatdata \) -prune -o \
			-type f -iname SFTK.exe -printf '%h\n' 2>/dev/null || true
	done | awk '!seen[$0]++'
}
COMPAT='' LIBRARY='' LOCATED=3
if [ -z "$GAME_DIR" ]; then
	LOCATE_ERR=$(mktemp)
	LOCATED=0
	LOCATE=$(steam_py locate --steam "$STEAM_ROOT" --appid "$APPID" 2>"$LOCATE_ERR") || LOCATED=$?
	[ "$LOCATED" = 0 ] || [ "$LOCATED" = 3 ] || { cat "$LOCATE_ERR" >&2; rm -f "$LOCATE_ERR"; die "could not read Steam's libraries"; }
	rm -f "$LOCATE_ERR"
fi
if [ "$LOCATED" = 0 ]; then
	GAME_DIR=$(sed -n 's/^GAMEDIR=//p' <<<"$LOCATE")
	COMPAT=$(sed -n 's/^COMPAT=//p' <<<"$LOCATE")
	LIBRARY=$(sed -n 's/^LIBRARY=//p' <<<"$LOCATE")
	say "Game: $GAME_DIR (Steam)"
	[ -f "$GAME_DIR/SFTK.exe" ] || die "no SFTK.exe in $GAME_DIR; let Steam finish installing the game"
	[ -d "$COMPAT/pfx/drive_c" ] ||
		die "no Proton prefix at $COMPAT. Start the game once from Steam with Proton, then run this again."
	DEST=${DEST:-$COMPAT/pfx/drive_c/SFxT-Ember}
	OTHERS=$(community_copies | grep -vxF "$GAME_DIR" || true)
	# A Steam install and another copy: the player chooses (the game data is read from the copy they chose).
	[ -z "$OTHERS" ] || die "several game folders found; pass --game-dir with the one to play: $GAME_DIR (Steam)" \
		"$(tr '\n' ' ' <<<"$OTHERS")"
else
	if [ -z "$GAME_DIR" ]; then
		mapfile -t FOUND < <(community_copies)
		case ${#FOUND[@]} in
			0) die "Street Fighter X Tekken ($APPID) is not in any Steam library and no SFTK.exe was found under ~/Games," \
				"~ or a memory card. Pass --game-dir with the game's folder." ;;
			1) GAME_DIR=$(realpath "${FOUND[0]}") ;;
			*) die "several game folders found; pass --game-dir with one of: ${FOUND[*]}" ;;
		esac
	fi
	[ -f "$GAME_DIR/SFTK.exe" ] || die "no SFTK.exe in $GAME_DIR"
	[ "$ENTRY" != game ] || die "--entry game needs the Steam game; a Community copy uses a shortcut"
	# Beside the game, never in it: the package's xlive.dll would replace the game's own (XLLN on a Community copy).
	DEST=${DEST:-$(dirname "$GAME_DIR")/SFxT-Ember}
	say "Game: $GAME_DIR (not Steam's)"
fi
GAME_SHA=$(sha256sum "$GAME_DIR/SFTK.exe" | cut -c1-8)
[ "$GAME_SHA" != "$UNSUPPORTED_BUILD" ] ||
	die "SFTK.exe is ${BUILDS[$GAME_SHA]} ($GAME_SHA), which SFxT Ember does not support; use the Complete PC Fix v1.2"
say "SFTK.exe: ${BUILDS[$GAME_SHA]:-a build SFxT Ember does not know} ($GAME_SHA)"
[ -n "${BUILDS[$GAME_SHA]:-}" ] || say "  SFxT Ember is made for the Complete PC Fix v1.2; the launcher's log says what it found."
DEST=$(realpath -m "$DEST")
# Every path ends up in a Steam launch line; characters that would need shell quoting there are refused.
case $GAME_DIR$DEST$REFERENCE in *[\"\'\`\$\\\&!]*) die "move the game, --dest and --patch-reference to paths without quotes, \$, \\, & or !" ;; esac
# Nothing of Ember goes in the game's folder (the launcher gives the game Ember's files from its own).
case "$DEST/" in "$(realpath "$GAME_DIR")"/*) die "--dest is inside the game's folder; pick another" ;; esac
case "$(realpath "$GAME_DIR")/" in "$DEST"/*) die "the game's folder is inside --dest; pick another" ;; esac

# The game must not run while its files and its entry change (an update would rewrite DLLs the game has mapped).
# Wine shows a Windows process by its Windows path (Z:\...\SFTK.exe), which no Linux command line starts with.
if pgrep -f -i '^"?[a-z]:\\.*\\(SFTK|sfxt-ember-launcher)\.exe' >/dev/null 2>&1; then
	[ -n "$DRY" ] || die "quit Street Fighter X Tekken first"
	say "(Street Fighter X Tekken is running: a real run would stop here)"
fi

# 3. The package: given, the extracted one around this script, or the release asset from GitHub with its SHA-256.
WORK=$(mktemp -d)
# On every exit: a Steam closed here is started again, whatever happened in between.
trap 'start_steam; rm -rf "$WORK"' EXIT
release_assets() {
	# Prints "<zip url> <sums url>" for the release asked for. Every build is a prerelease, so "latest" is the highest
	# numbered release (its /releases/latest skips prereleases), picked by version: GitHub's list is not in version
	# order (it put beta.9 before beta.14). The nightly, which CI recreates every night and which stops playing online
	# 7 days after it was built, only for a repo with nothing else.
	local api=https://api.github.com/repos/$REPO/releases
	case $VERSION in
		latest) curl -fsSL "$api?per_page=100" ;;
		nightly) curl -fsSL "$api/tags/nightly" ;;
		*) curl -fsSL "$api/tags/v${VERSION#v}" ;;
	esac | python3 -I -c '
import json, re, sys
data = json.load(sys.stdin)
if isinstance(data, list):
    built = [r for r in data if not r.get("draft")]
    def version(r):  # v1.2.3 > v1.2.3-beta.14 > v1.2.3-beta.9; None for the nightly and other tags
        m = re.fullmatch(r"v(\d+)\.(\d+)\.(\d+)(?:-beta\.(\d+))?", r.get("tag_name", ""))
        if not m: return None
        major, minor, patch, beta = m.groups()
        return (int(major), int(minor), int(patch), 1 if beta is None else 0, int(beta or 0))
    numbered = [r for r in built if version(r)]
    release = max(numbered, key=version) if numbered else next((r for r in built if r.get("tag_name") == "nightly"), None)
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
SRC=
if [ -n "$ZIP" ]; then
	SUMS=$(grep -l -F "  $(basename "$ZIP")" "$(dirname "$ZIP")"/*-SHA256SUMS.txt 2>/dev/null | head -n1 || true)
	if [ -n "$SUMS" ]; then verify_zip "$ZIP" "$SUMS"; say "Package: $ZIP (SHA-256 checked)"; else say "Package: $ZIP (no SHA256SUMS beside it, not checked)"; fi
elif [ -n "$PACKAGE_DIR" ]; then
	SRC=$PACKAGE_DIR
	say "Package: the extracted one at $PACKAGE_DIR"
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

# 4. Extract over the install (an update keeps sfxt.env, the patch overlay and anything else of the user's).
if [ -n "$ZIP" ]; then
	mkdir -p "$WORK/x"
	python3 -I -m zipfile -e "$ZIP" "$WORK/x"
	SRC=$WORK/x
	# package.ps1 zips the files at the top; tolerate one wrapping folder as well.
	TOP=("$SRC"/*)
	if [ ${#TOP[@]} = 1 ] && [ -d "${TOP[0]}" ]; then SRC=${TOP[0]}; fi
fi
if [ -n "$SRC" ]; then
	[ -f "$SRC/$LAUNCHER" ] || die "$(basename "${ZIP:-$SRC}") has no $LAUNCHER; is it an SFxT Ember package?"
	if [ "$(realpath "$SRC")" = "$DEST" ]; then
		say "Ember is already in $DEST"
	elif [ -n "$DRY" ]; then
		say "would install $(find "$SRC" -type f | wc -l) files to $DEST"
	else
		if [ -d "$DEST" ]; then say "Updating $DEST"; else say "Installing to $DEST"; fi
		mkdir -p "$DEST" && cp -a "$SRC"/. "$DEST"/
	fi
fi
EXE=$DEST/$LAUNCHER

# 5. The Steam entry. The launcher gets the game's folder: inside Proton it cannot read the Linux Steam libraries.
GAME_ARG="--game \"$(wine_path "$GAME_DIR")\""
[ -z "$REFERENCE" ] || GAME_ARG="$GAME_ARG --patch-reference \"$(wine_path "$REFERENCE")\""
# The pictures: from the install, the package, else this checkout.
BRAND=
for d in "$DEST/assets/brand" "${SRC:-/nonexistent}/assets/brand" "$HERE/../assets/brand" "$HERE/../../assets/brand"; do
	[ -f "$d/sfxt-ember-icon.png" ] && BRAND=$(realpath "$d") && break
done
DRY_ARG=(); [ -z "$DRY" ] || DRY_ARG=(--dry-run)
manual_steps() {
	say "Add it to Steam by hand:"
	say "  1. Steam > Add a Non-Steam Game > Browse > $EXE"
	say "  2. Properties > Launch options:"
	if [ -n "$COMPAT" ]; then say "       STEAM_COMPAT_DATA_PATH=\"$COMPAT\" %command% $GAME_ARG"; else say "       SFXT_EMBER=1 %command% $GAME_ARG"; fi
	say "  3. Properties > Compatibility > force $PROTON (or your usual Proton)."
}
# A Flatpak Steam reaches only its own folder, its libraries and what it was given (flatpak override).
if [ "$STEAM_KIND" = flatpak ]; then
	for d in "$GAME_DIR" "$DEST" ${REFERENCE:+"$REFERENCE"}; do
		case $d/ in "$(realpath -m "$FLATPAK_HOME")"/*|"${LIBRARY:-/nonexistent}"/*) continue ;; esac
		say "Flatpak Steam cannot see $d until you allow it once:"
		say "  flatpak override --user --filesystem=\"$d\" com.valvesoftware.Steam"
	done
fi

if [ "$ENTRY" != none ] && [ -z "$DRY" ] && steam_up; then
	if [ -n "$KEEP_STEAM" ]; then
		say "Steam is running and --keep-steam was given, so the Steam entry was not written. Close Steam and run this"
		say "again, or:"
		manual_steps
		exit 0
	fi
	if ! close_steam; then
		# A desktop Steam that did not close still runs: nothing to start again. A stopped service is started again.
		[ "$RESTART" = service ] || RESTART=
		say "Steam did not close. Quit it yourself (on a Deck: Desktop Mode, Steam's tray icon > Exit) and run this"
		say "again, or:"
		manual_steps
		exit 1
	fi
elif [ "$ENTRY" != none ] && [ -n "$DRY" ] && steam_up; then
	say "(Steam is running: a real run closes it, writes the entry and starts it again)"
fi

STATUS=0
if [ "$ENTRY" = none ]; then
	say "No Steam entry (--entry none)."
	manual_steps
elif [ "$ENTRY" = game ]; then
	steam_py game-entry --steam "$STEAM_ROOT" --exe "$EXE" --appid "$APPID" --args "$GAME_ARG" "${DRY_ARG[@]}" || STATUS=$?
	[ "$STATUS" != 0 ] || say "Play Street Fighter X Tekken from Steam (steam://rungameid/$APPID); it starts SFxT Ember now. Clear its launch options to undo."
else
	# Something must come before %command%: with it first, Steam runs the arguments as the command (Deck, 2026-11-10).
	OPTIONS="%command% $GAME_ARG"
	# In the game's prefix the shortcut uses the game's Proton prefix (one save, one Wine setup); a Community copy
	# gets the shortcut's own prefix, made by Steam on its first start.
	if [ -n "$COMPAT" ]; then OPTIONS="STEAM_COMPAT_DATA_PATH=\"$COMPAT\" $OPTIONS"; else OPTIONS="SFXT_EMBER=1 $OPTIONS"; fi
	PICTURES=()
	if [ -n "$BRAND" ]; then
		PICTURES=(--icon "$BRAND/sfxt-ember-icon.png" --wide "$BRAND/sfxt-ember-wide.png" --portrait "$BRAND/sfxt-ember-portrait.png"
			--hero "$BRAND/sfxt-ember-hero.png" --logo "$BRAND/sfxt-ember-logo.png")
	else
		if [ -n "$DRY" ]; then say "Pictures: they come with the package (none at hand for this dry run)."; else say "No SFxT Ember pictures found; the entry gets Steam's default art."; fi
	fi
	OUT=$(steam_py shortcut --steam "$STEAM_ROOT" --exe "$EXE" --name "$NAME" --launch-options "$OPTIONS" \
		--compat "$PROTON" "${PICTURES[@]}" "${DRY_ARG[@]}") || STATUS=$?
	say "$OUT"
	SHORTCUT=$(sed -n 's/^SHORTCUT //p' <<<"$OUT" | head -n1)
	RUNGAMEID=$(sed -n 's/^RUNGAMEID //p' <<<"$OUT" | head -n1)
	[ -n "$COMPAT" ] || [ -z "$SHORTCUT" ] || COMPAT=$STEAM_ROOT/steamapps/compatdata/$SHORTCUT
	[ "$STATUS" != 0 ] || say "Play \"$NAME\" from your Steam library${RUNGAMEID:+ (steam://rungameid/$RUNGAMEID)}; it starts the game with SFxT Ember."
fi
[ "$STATUS" = 0 ] || die "the Steam entry was not written (see above)"
say "Logs: ${COMPAT:-<the prefix of the entry>}/pfx/drive_c/users/steamuser/AppData/Roaming/sfxt (sfxt.log, sfxt-launcher.log, xlive.log)"
[ -z "$DRY" ] || say "Dry run: nothing was downloaded or written."
