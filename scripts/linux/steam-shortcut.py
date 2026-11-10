#!/usr/bin/env python3
"""Steam helpers for installing SFxT Ember on Linux and the Steam Deck. Standard library only, so it runs on
SteamOS as shipped. Ported from SF4 Ember's scripts/steam-shortcut.py (which follows steamtinkerlaunch's
addnonsteamgame), with the Steam files parsed into typed models instead of edited by regex.

  steam-shortcut.py locate   --steam ROOT [--appid 209120]
      prints LIBRARY=, INSTALLDIR=, COMPAT= for the library holding the game (exit 3 when it is not installed)
  steam-shortcut.py shortcut --steam ROOT --exe .../sfxt-ember-launcher.exe [--name N] [--launch-options O]
      [--compat proton_experimental] [--icon/--wide/--portrait/--hero/--logo PNG] [--tag T] [--dry-run]
      adds or updates a non-Steam shortcut with its pictures and Proton mapping (Steam must be closed); prints
      SHORTCUT <appid> and RUNGAMEID <id> (steam steam://rungameid/<id> starts it)
  steam-shortcut.py game-entry --steam ROOT --exe .../sfxt-ember-launcher.exe [--appid 209120] [--args A] [--dry-run]
      makes the game's own Steam entry start the launcher instead of SFTK.exe (no shortcut)
  steam-shortcut.py list     --steam ROOT
      prints every user's non-Steam shortcuts; reads only (the check run on the Deck)

Every write keeps a .bak of the file it replaces. --dry-run prints the writes and changes nothing.
"""
import argparse
import dataclasses
import glob
import json
import os
import posixpath
import shutil
import struct
import subprocess
import sys
import zlib

SFXT_APPID = 209120          # Street Fighter X Tekken on Steam
GAME_EXE = "SFTK.exe"        # the exe Steam starts for SFXT_APPID; game-entry swaps it for the launcher
DEFAULT_NAME = "SFxT Ember Netplay"
DEFAULT_COMPAT = "proton_experimental"
# Steam marks a non-Steam shortcut's id with the top bit; the rest is the CRC of its quoted exe and name.
SHORTCUT_APPID_FLAG = 0x80000000
# A shortcut's 64-bit game id (steam://rungameid/<id>, the Big Picture and Game Mode id): its appid in the high 32
# bits and the "shortcut" type (2) in bits 24-31.
SHORTCUT_GAMEID_TYPE = 0x02000000
# Priority Steam itself writes for a per-app compatibility tool chosen in Properties.
COMPAT_PRIORITY = "250"
# The grid file suffix Steam looks up for each picture slot (<appid><suffix>.png in userdata/<id>/config/grid).
PICTURE_SUFFIXES = {"wide": "", "portrait": "p", "hero": "_hero", "logo": "_logo", "icon": "_icon"}
# Characters that would need quoting inside a Steam launch line or bash's ${@/pattern/replacement}; such paths
# are refused rather than escaped, because Steam's own quoting of launch options is not documented.
UNSAFE_PATH_CHARS = set("\"'`$\\&!")


class SteamError(Exception):
    """A Steam file or tree is not in the shape this script can safely edit; nothing is written."""


# ---- binary VDF (shortcuts.vdf): 0x00 map, 0x01 string, 0x02 int32, 0x08 end of map ----

BIN_MAP, BIN_STRING, BIN_INT32, BIN_END = 0x00, 0x01, 0x02, 0x08


def read_binary_vdf(data, at=0):
    """Returns (dict, next offset). Keys keep their order, which Steam uses for the shortcut slots."""
    out = {}
    while data[at] != BIN_END:
        kind = data[at]
        end = data.index(b"\0", at + 1)
        key = data[at + 1:end].decode("utf-8")
        at = end + 1
        if kind == BIN_MAP:
            out[key], at = read_binary_vdf(data, at)
        elif kind == BIN_STRING:
            end = data.index(b"\0", at)
            out[key] = data[at:end].decode("utf-8", "replace")
            at = end + 1
        elif kind == BIN_INT32:
            out[key] = struct.unpack_from("<i", data, at)[0]
            at += 4
        else:
            raise SteamError("unknown binary vdf type %d at %d" % (kind, at))
    return out, at + 1


def write_binary_vdf(node):
    out = bytearray()
    for key, value in node.items():
        name = key.encode("utf-8") + b"\0"
        if isinstance(value, dict):
            out += bytes([BIN_MAP]) + name + write_binary_vdf(value)
        elif isinstance(value, int):
            out += bytes([BIN_INT32]) + name + struct.pack("<i", value)
        else:
            out += bytes([BIN_STRING]) + name + value.encode("utf-8") + b"\0"
    return bytes(out) + bytes([BIN_END])


# ---- text VDF (config.vdf, localconfig.vdf, libraryfolders.vdf, appmanifest_*.acf) ----

class TextVdf:
    """A text VDF map as an ordered list of [key, value] pairs, value a str or a TextVdf. A list rather than a dict
    because Steam files can repeat a key, and a rewrite must not drop the repeats. Lookups ignore case, as Steam's do."""

    def __init__(self, pairs=None):
        self.pairs = pairs if pairs is not None else []

    def get(self, key):
        return next((v for k, v in self.pairs if k.lower() == key.lower()), None)

    def child(self, key):
        """The map under key, created at the end when missing."""
        value = self.get(key)
        if value is None:
            value = TextVdf()
            self.pairs.append([key, value])
        if not isinstance(value, TextVdf):
            raise SteamError("%s is a value, expected a section" % key)
        return value

    def path(self, *keys):
        node = self
        for key in keys:
            node = node.get(key) if isinstance(node, TextVdf) else None
        return node

    def set(self, key, value):
        for pair in self.pairs:
            if pair[0].lower() == key.lower():
                pair[1] = value
                return
        self.pairs.append([key, value])

    def remove(self, key):
        self.pairs = [p for p in self.pairs if p[0].lower() != key.lower()]


def _vdf_tokens(text):
    """Quoted strings, bare words, braces; comments skipped. Conditionals ([$WIN32]) are refused: rewriting a file
    that has them could change what Steam reads, and the files edited here do not use them."""
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c.isspace():
            i += 1
        elif text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
        elif c in "{}":
            yield c
            i += 1
        elif c == "[":
            raise SteamError("conditional %s in a text vdf" % text[i:text.find("]", i) + 1])
        elif c == '"':
            i += 1
            out = []
            while i < n and text[i] != '"':
                if text[i] == "\\" and i + 1 < n and text[i + 1] in '\\"nt':
                    out.append({"n": "\n", "t": "\t"}.get(text[i + 1], text[i + 1]))
                    i += 2
                else:
                    out.append(text[i])
                    i += 1
            if i >= n:
                raise SteamError("unterminated string in a text vdf")
            yield ("s", "".join(out))
            i += 1
        else:
            start = i
            while i < n and not text[i].isspace() and text[i] not in '{}"':
                i += 1
            yield ("s", text[start:i])


def parse_text_vdf(text):
    stack = [TextVdf()]
    key = None
    for token in _vdf_tokens(text.lstrip("\ufeff")):
        if token == "{":
            if key is None:
                raise SteamError("section without a name in a text vdf")
            node = TextVdf()
            stack[-1].pairs.append([key, node])
            stack.append(node)
            key = None
        elif token == "}":
            if len(stack) == 1 or key is not None:
                raise SteamError("unbalanced braces in a text vdf")
            stack.pop()
        elif key is None:
            key = token[1]
        else:
            stack[-1].pairs.append([key, token[1]])
            key = None
    if len(stack) != 1 or key is not None:
        raise SteamError("truncated text vdf")
    return stack[0]


def _quote(text):
    return '"%s"' % text.replace("\\", "\\\\").replace('"', '\\"')


def format_text_vdf(node, depth=0):
    """Steam's own layout: tab indents, key and value separated by two tabs."""
    lines = []
    pad = "\t" * depth
    for key, value in node.pairs:
        if isinstance(value, TextVdf):
            lines += [pad + _quote(key), pad + "{"]
            lines += format_text_vdf(value, depth + 1)
            lines.append(pad + "}")
        else:
            lines.append(pad + _quote(key) + "\t\t" + _quote(value))
    return lines if depth else "\n".join(lines) + "\n"


# ---- writes, collected first: --dry-run prints them, and a problem found while planning writes nothing ----

@dataclasses.dataclass
class Write:
    path: str
    data: bytes
    why: str
    backup: bool  # Steam's own files get a .bak; pictures this script owns do not.


class Changes:
    def __init__(self):
        self.writes = []
        self.removals = []

    def write(self, path, data, why, backup=True):
        self.writes.append(Write(path, data if isinstance(data, bytes) else data.encode("utf-8"), why, backup))

    def remove(self, path):
        self.removals.append(path)

    def apply(self, dry_run):
        # Each file is written beside itself and then renamed over the old one, so a crash or a full disk leaves
        # Steam's file whole (old or new). Stale pictures go only after every write succeeded; a removal never names
        # a file written here (plan_shortcut leaves the target out).
        for w in self.writes:
            print("%s %s (%s, %d bytes)" % ("would write" if dry_run else "write", w.path, w.why, len(w.data)))
            if dry_run:
                continue
            os.makedirs(os.path.dirname(w.path), exist_ok=True)
            if w.backup and os.path.exists(w.path):
                shutil.copy2(w.path, w.path + ".bak")
            tmp = w.path + ".tmp"
            with open(tmp, "wb") as f:
                f.write(w.data)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, w.path)
        for path in self.removals:
            print("%s %s" % ("would remove" if dry_run else "remove", path))
            if not dry_run:
                os.remove(path)


# ---- Steam tree ----

def read_text(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def steam_users(steam):
    """The userdata/<id> folders of accounts that have logged in here (id 0 is the anonymous placeholder)."""
    users = []
    for folder in sorted(glob.glob(os.path.join(steam, "userdata", "*"))):
        name = os.path.basename(folder)
        if name.isdigit() and name != "0" and os.path.isdir(os.path.join(folder, "config")):
            users.append(folder)
    if not users:
        raise SteamError("no Steam user under %s/userdata; log in to Steam once" % steam)
    return users


def steam_running():
    # Steam rewrites shortcuts.vdf and localconfig.vdf from memory when it exits, which would undo the edit.
    try:
        return subprocess.run(["pgrep", "-x", "steam"], capture_output=True).returncode == 0
    except FileNotFoundError:
        return False


@dataclasses.dataclass
class GameInstall:
    library: str
    installdir: str
    compat: str

    @property
    def game_dir(self):
        return os.path.join(self.library, "steamapps", "common", self.installdir)


def locate_game(steam, appid):
    """The library whose steamapps has the game's manifest: Steam's own folder first, then libraryfolders.vdf."""
    libraries = [steam]
    folders_file = os.path.join(steam, "steamapps", "libraryfolders.vdf")
    if os.path.exists(folders_file):
        folders = parse_text_vdf(read_text(folders_file)).get("libraryfolders") or TextVdf()
        for _, entry in folders.pairs:
            # Current Steam: numbered sections with a "path"; old Steam: "1" "path" directly.
            path = entry.get("path") if isinstance(entry, TextVdf) else entry
            if path and os.path.isdir(path):
                libraries.append(path)
    for library in libraries:
        manifest = os.path.join(library, "steamapps", "appmanifest_%d.acf" % appid)
        if os.path.exists(manifest):
            state = parse_text_vdf(read_text(manifest)).get("AppState")
            installdir = state.get("installdir") if isinstance(state, TextVdf) else None
            if not installdir:
                raise SteamError("%s has no installdir" % manifest)
            return GameInstall(os.path.realpath(library), installdir,
                               os.path.join(os.path.realpath(library), "steamapps", "compatdata", str(appid)))
    return None


def shortcut_appid(exe_field, name):
    """Steam's id for a non-Steam shortcut, from its Exe field exactly as stored (quotes included) and its name."""
    return (zlib.crc32((exe_field + name).encode("utf-8")) | SHORTCUT_APPID_FLAG) & 0xFFFFFFFF


def shortcut_gameid(appid):
    """The id steam://rungameid/ takes for the shortcut with this (unsigned) appid."""
    return (appid << 32) | SHORTCUT_GAMEID_TYPE


def as_signed32(value):
    return struct.unpack("<i", struct.pack("<I", value))[0]


def check_path(path):
    bad = UNSAFE_PATH_CHARS.intersection(path)
    if bad:
        raise SteamError("%s has %s in it; move it to a path without those characters" % (path, "".join(sorted(bad))))
    return path


# ---- shortcut ----

def upsert_shortcut(root, name, fields):
    """Updates the shortcut called name in place (keeping its play time and tags) or appends one; returns its slot."""
    entries = root.setdefault("shortcuts", {})
    slot = next((k for k, e in entries.items() if (e.get("AppName") or e.get("appname")) == name), None)
    if slot is None:
        slot = str(max((int(k) for k in entries if k.isdigit()), default=-1) + 1)
    entry = entries.get(slot, {})
    # Older Steam wrote some keys in lower case (appname, exe); keep one spelling of each, the one written here.
    spelled = {key.lower(): key for key in fields}
    for key in [k for k in entry if k.lower() in spelled and k != spelled[k.lower()]]:
        del entry[key]
    fields = dict(fields)
    fields.setdefault("LastPlayTime", entry.get("LastPlayTime", 0))
    if not fields.get("tags"):
        fields["tags"] = entry.get("tags", {})
    entry.update(fields)
    entries[slot] = entry
    return slot


def plan_shortcut(a, user, changes):
    exe = os.path.abspath(a.exe)
    if '"' in exe:  # Steam stores the Exe in quotes and does not escape them.
        raise SteamError('%s has " in it; move it to a path without one' % exe)
    exe_field = '"%s"' % exe
    appid = shortcut_appid(exe_field, a.name)
    grid = os.path.join(user, "config", "grid")
    pictures = {slot: getattr(a, slot) for slot in PICTURE_SUFFIXES if getattr(a, slot)}
    for slot, picture in pictures.items():
        if not os.path.isfile(picture):
            raise SteamError("picture %s (%s) not found" % (picture, slot))
        target = os.path.join(grid, "%d%s%s" % (appid, PICTURE_SUFFIXES[slot], os.path.splitext(picture)[1].lower()))
        for stale in glob.glob(os.path.join(grid, "%d%s.*" % (appid, PICTURE_SUFFIXES[slot]))):
            if not stale.endswith(".json") and os.path.normcase(stale) != os.path.normcase(target):
                changes.remove(stale)
        with open(picture, "rb") as f:
            changes.write(target, f.read(), slot + " picture", backup=False)
    if a.logo:
        # Where the logo sits over the hero; Steam writes the same file when it is placed by hand.
        width, height = (int(v) for v in a.logo_size.split(","))
        layout = {"nVersion": 1, "logoPosition": {"pinnedPosition": a.logo_position, "nWidthPct": width, "nHeightPct": height}}
        changes.write(os.path.join(grid, "%d.json" % appid), json.dumps(layout), "logo position", backup=False)

    path = os.path.join(user, "config", "shortcuts.vdf")
    if os.path.exists(path):
        with open(path, "rb") as f:
            root = read_binary_vdf(f.read())[0]
    else:
        root = {"shortcuts": {}}
    icon = os.path.join(grid, "%d_icon%s" % (appid, os.path.splitext(a.icon)[1].lower())) if a.icon else ""
    upsert_shortcut(root, a.name, {
        "appid": as_signed32(appid), "AppName": a.name, "Exe": exe_field, "StartDir": '"%s"' % os.path.dirname(exe),
        # The grid copy, not the source: the source may be a download that is deleted after the install.
        "icon": icon, "ShortcutPath": "", "LaunchOptions": a.launch_options,
        "IsHidden": int(a.hidden), "AllowDesktopConfig": 1, "AllowOverlay": int(not a.no_overlay), "OpenVR": 0,
        "Devkit": 0, "DevkitGameID": "", "DevkitOverrideAppID": 0, "FlatpakAppID": "",
        "tags": {str(i): t for i, t in enumerate(a.tag)},
    })
    changes.write(path, write_binary_vdf(root), "shortcut %s, appid %d" % (a.name, appid))
    return appid


def set_compat_tool(config, appid, tool):
    """config.vdf: Software/Valve/Steam/CompatToolMapping/<appid> = the Proton to force for that id."""
    steam = config.child("InstallConfigStore").child("Software").child("Valve").child("Steam")
    mapping = steam.child("CompatToolMapping")
    mapping.remove(str(appid))
    mapping.pairs.append([str(appid), TextVdf([["name", tool], ["config", ""], ["priority", COMPAT_PRIORITY]])])


def cmd_shortcut(a):
    users = steam_users(a.steam)
    changes = Changes()
    appids = {plan_shortcut(a, user, changes) for user in users}
    if a.compat:
        path = os.path.join(a.steam, "config", "config.vdf")
        config = parse_text_vdf(read_text(path)) if os.path.exists(path) else TextVdf()
        for appid in appids:  # The same for every user: the exe and name are.
            set_compat_tool(config, appid, a.compat)
        changes.write(path, format_text_vdf(config), "Proton %s" % a.compat)
    changes.apply(a.dry_run)
    for appid in sorted(appids):
        print("SHORTCUT %d" % appid)
        print("RUNGAMEID %d" % shortcut_gameid(appid))


# ---- game entry ----

def game_entry_option(launcher, extra_args):
    """A launch line for the game's own entry. Steam expands %command% to Proton's command ending in SFTK.exe; bash
    swaps that one word for the launcher, so Proton, the prefix, playtime and the overlay stay the game's."""
    pattern = "*" + "".join("[%s%s]" % (c.upper(), c.lower()) if c.isalpha() else c for c in GAME_EXE)
    script = 'exec "${@/%s/%s}"%s' % (pattern, check_path(launcher), " " + extra_args if extra_args else "")
    return "bash -c '%s' -- %%command%%" % script


def set_launch_options(localconfig, appid, option):
    apps = localconfig.child("UserLocalConfigStore").child("Software").child("Valve").child("Steam").child("apps")
    apps.child(str(appid)).set("LaunchOptions", option)


def cmd_game_entry(a):
    # A Linux path, as Proton takes the exe in its command line; checked as text so the tests run on Windows too.
    if not posixpath.isabs(a.exe):
        raise SteamError("--exe must be an absolute Linux path, not %s" % a.exe)
    option = game_entry_option(posixpath.normpath(a.exe), a.args)
    changes = Changes()
    for user in steam_users(a.steam):
        path = os.path.join(user, "config", "localconfig.vdf")
        if not os.path.exists(path):
            continue  # This account never started a game here; Steam makes the file on its first start.
        localconfig = parse_text_vdf(read_text(path))
        set_launch_options(localconfig, a.appid, option)
        changes.write(path, format_text_vdf(localconfig), "launch options of %d" % a.appid)
    if not changes.writes:
        raise SteamError("no localconfig.vdf under %s/userdata; start the game from Steam once" % a.steam)
    changes.apply(a.dry_run)
    print("LAUNCH-OPTIONS %s" % option)


# ---- read-only ----

def cmd_locate(a):
    game = locate_game(a.steam, a.appid)
    if not game:
        print("app %d is not installed in any Steam library under %s" % (a.appid, a.steam), file=sys.stderr)
        return 3
    print("LIBRARY=%s\nINSTALLDIR=%s\nGAMEDIR=%s\nCOMPAT=%s" % (game.library, game.installdir, game.game_dir, game.compat))
    return 0


def cmd_list(a):
    for user in steam_users(a.steam):
        path = os.path.join(user, "config", "shortcuts.vdf")
        if not os.path.exists(path):
            print("user %s: no shortcuts" % os.path.basename(user))
            continue
        with open(path, "rb") as f:
            entries = read_binary_vdf(f.read())[0].get("shortcuts", {})
        for slot, e in entries.items():
            appid = e.get("appid", 0) & 0xFFFFFFFF
            print("user %s slot %s appid %d name %r exe %s options %r" % (os.path.basename(user), slot, appid,
                  e.get("AppName") or e.get("appname"), e.get("Exe") or e.get("exe"), e.get("LaunchOptions", "")))
    return 0


def parse_args(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = p.add_subparsers(dest="command", required=True)

    def command(name, help):
        c = sub.add_parser(name, help=help)
        c.add_argument("--steam", required=True, help="Steam root (the folder with steamapps and userdata)")
        return c

    c = command("locate", "print the library and prefix of the game")
    c.add_argument("--appid", type=int, default=SFXT_APPID)
    command("list", "print the non-Steam shortcuts (read only)")
    for name, help in (("shortcut", "add or update a non-Steam shortcut"), ("game-entry", "make the game's entry start the launcher")):
        c = command(name, help)
        c.add_argument("--exe", required=True, help="sfxt-ember-launcher.exe")
        c.add_argument("--dry-run", action="store_true", help="print the writes, change nothing")
        c.add_argument("--force", action="store_true", help="write even while Steam runs (tests only)")
        if name == "game-entry":
            c.add_argument("--appid", type=int, default=SFXT_APPID)
            c.add_argument("--args", default="", help="appended after the launcher, e.g. --game \"Z:/...\"")
            continue
        c.add_argument("--name", default=DEFAULT_NAME)
        c.add_argument("--launch-options", default="")
        c.add_argument("--compat", default=DEFAULT_COMPAT, help="Proton tool id; empty leaves Steam's default")
        c.add_argument("--wide", help="920x430 capsule")
        c.add_argument("--portrait", help="600x900 library tile")
        c.add_argument("--hero", help="1920x620 banner")
        c.add_argument("--logo", help="transparent PNG over the hero")
        c.add_argument("--logo-position", default="BottomLeft", choices=["BottomLeft", "CenterCenter", "UpperCenter"])
        c.add_argument("--logo-size", default="40,50", help="logo width,height in percent of the hero")
        c.add_argument("--icon", help="square PNG: list view, taskbar and the Deck's left bar")
        c.add_argument("--tag", action="append", default=[], help="collection; repeatable")
        c.add_argument("--hidden", action="store_true")
        c.add_argument("--no-overlay", action="store_true")
    return p.parse_args(argv)


def main(argv=None):
    a = parse_args(argv)
    try:
        if a.command == "locate":
            return cmd_locate(a)
        if a.command == "list":
            return cmd_list(a)
        if not a.dry_run and not a.force and steam_running():
            print("Steam is running; close it first, it rewrites its files on exit", file=sys.stderr)
            return 4
        (cmd_shortcut if a.command == "shortcut" else cmd_game_entry)(a)
        return 0
    except (SteamError, OSError) as e:
        print("steam-shortcut: %s" % e, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
