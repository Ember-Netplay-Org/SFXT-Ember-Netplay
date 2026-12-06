#!/usr/bin/env bash
# Builds SFxT's public room host on Linux (docs/design/PUBLIC_ROOMS.md): the Ember library's room host
# (server/roomhost/build-linux.sh) with SFxT's catalog in place of SF4's. The catalog is SFxT's own code
# (src/ember/SfxtCatalog.cxx and the roster, pick and gem rules it hands on), so the host judges picks exactly as the
# game does, for the rooms of this version (src/roomhost/SfxtHostCatalog.cxx).
#
#   build-room-host-linux.sh <Ember library root> [<output file>]
#
# <output file> defaults to ./sfxte-room-host; <output file>.family gets the build family it serves, "sfxt/<version>/",
# which the library's server/sfxt-bridge/stage.sh stages it under. The version is CMakeLists.txt's (SFXT_VERSION and
# SFXT_PRERELEASE), with VERSION_SUFFIX appended when set, as scripts/build.ps1 -VersionSuffix does for a nightly: the
# host serves only the rooms of game builds with the same version. Needs what build-linux.sh needs, with a g++ that has
# C++20.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SFXT="$(cd "$HERE/.." && pwd)"
EMBER="$(cd "${1:?usage: build-room-host-linux.sh <Ember library root> [<output file>]}" && pwd)"
OUT="${2:-$PWD/sfxte-room-host}"

setting() { sed -nE "s/^set\\($1 \"([^\"]*)\"\\)\$/\\1/p" "$SFXT/CMakeLists.txt" | tr -d '\r'; }
VERSION="$(setting SFXT_VERSION)"
PRERELEASE="$(setting SFXT_PRERELEASE)"
if [ -z "$VERSION" ]; then
    echo "No SFXT_VERSION in $SFXT/CMakeLists.txt" >&2
    exit 1
fi
if [ -n "$PRERELEASE" ]; then VERSION="$VERSION-$PRERELEASE"; fi
VERSION="$VERSION${VERSION_SUFFIX:-}"

GEN="$(mktemp -d "${TMPDIR:-/tmp}/sfxte-room-host.XXXXXX")"
trap 'rm -rf "$GEN"' EXIT
# The game's generated Version.hxx, as CMakeLists.txt writes it.
printf '#pragma once\n#define SFXT_EMBER_VERSION "%s"\n' "$VERSION" > "$GEN/Version.hxx"
echo "SFxT room host for build ids sfxt/$VERSION/..."

SOURCES=""
for source in roomhost/SfxtHostCatalog.cxx ember/SfxtCatalog.cxx ember/SfxtRoster.cxx ember/SfxtPick.cxx \
    ember/SfxtGems.cxx ember/SfxtLook.cxx; do
    SOURCES="$SOURCES $SFXT/src/$source"
done
# The library builds as C++17; SFxT's sources are C++20, and the later -std wins.
CATALOG_SOURCES="${SOURCES# }" \
CXXFLAGS="-std=c++20 -I$GEN -I$SFXT/src -I$EMBER/src -I$EMBER/src/common -I$EMBER/server/roomhost ${CXXFLAGS:-}" \
    bash "$EMBER/server/roomhost/build-linux.sh" "$EMBER" "$OUT"
printf 'sfxt/%s/\n' "$VERSION" > "$OUT.family"
