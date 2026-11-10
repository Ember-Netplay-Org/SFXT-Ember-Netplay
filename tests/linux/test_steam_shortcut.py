"""Unit tests for scripts/linux/steam-shortcut.py: the VDF models, the shortcut id, and each Steam file edit,
against the fake tree in tests/linux/fake-steam. Standard library only; runs on Windows and Linux."""
import contextlib
import importlib.util
import io
import os
import shutil
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
FAKE = HERE / "fake-steam"
spec = importlib.util.spec_from_file_location("steam_shortcut", HERE.parents[1] / "scripts/linux/steam-shortcut.py")
ss = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ss)


def fake_tree():
    """A copy of the fake Steam tree with libraryfolders.vdf filled in; returns (root, steam, library)."""
    root = Path(tempfile.mkdtemp(prefix="sfxt-fake-steam-"))
    shutil.copytree(FAKE, root, dirs_exist_ok=True)
    steam, library = root / "steam", root / "library"
    template = (steam / "steamapps/libraryfolders.vdf.in").read_text(encoding="utf-8")
    (steam / "steamapps/libraryfolders.vdf").write_text(
        template.replace("@STEAM@", str(steam)).replace("@LIBRARY@", str(library)), encoding="utf-8")
    return root, steam, library


class Sources(unittest.TestCase):
    def test_python_scripts_compile(self):
        # In memory, so no __pycache__ lands in the tree; the brand script is compiled, not run (it needs Pillow).
        for script in (HERE.parents[1] / "scripts/linux").glob("*.py"):
            compile(script.read_text(encoding="utf-8"), str(script), "exec")
        script = HERE.parents[1] / "scripts/brand/build-sfxt-brand.py"
        compile(script.read_text(encoding="utf-8"), str(script), "exec")

    def test_desktop_installer_downloads_both_scripts_from_the_release_repo(self):
        # The Deck's double-click installer: one [Desktop Entry] whose Exec fetches the two scripts that the release
        # publishes (scripts/github-release.ps1, nightly.yml) from install-linux.sh's own downloads repository.
        linux = HERE.parents[1] / "scripts/linux"
        lines = (linux / "install-sfxt-ember.desktop").read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], "[Desktop Entry]")
        entry = dict(line.split("=", 1) for line in lines[1:] if line)
        self.assertEqual((entry["Type"], entry["Terminal"]), ("Application", "true"))
        repo = next(l.split("=", 1)[1].split()[0] for l in (linux / "install-linux.sh").read_text(encoding="utf-8").splitlines()
                    if l.startswith("REPO="))
        for script in ("install-linux.sh", "steam-shortcut.py"):
            self.assertIn("https://github.com/%s/releases/download/nightly/%s" % (repo, script), entry["Exec"])
        self.assertIn("bash install-linux.sh", entry["Exec"])
        # Desktop Exec escaping: a bare % or $ would be expanded by the launcher, not passed to bash.
        self.assertNotIn("%", entry["Exec"])
        self.assertNotIn("$", entry["Exec"])


class BinaryVdf(unittest.TestCase):
    def test_round_trip(self):
        root = {"shortcuts": {"0": {"appid": -5, "AppName": "Ä game", "tags": {"0": "x"}, "IsHidden": 0}}}
        data = ss.write_binary_vdf(root)
        self.assertEqual(ss.read_binary_vdf(data)[0], root)
        self.assertEqual(ss.write_binary_vdf(ss.read_binary_vdf(data)[0]), data)

    def test_unknown_type_is_refused(self):
        with self.assertRaises(ss.SteamError):
            ss.read_binary_vdf(b"\x07key\0\x08")


class TextVdf(unittest.TestCase):
    def test_round_trip_keeps_repeats_escapes_and_order(self):
        text = (FAKE / "steam/userdata/12345678/config/localconfig.vdf").read_text(encoding="utf-8")
        tree = ss.parse_text_vdf(text)
        names = [v for k, v in tree.path("UserLocalConfigStore", "friends").pairs]
        self.assertEqual(names, ["deck", "deck2"])
        again = ss.parse_text_vdf(ss.format_text_vdf(tree))
        self.assertEqual(ss.format_text_vdf(again), ss.format_text_vdf(tree))
        config = ss.parse_text_vdf((FAKE / "steam/config/config.vdf").read_text(encoding="utf-8"))
        self.assertEqual(config.path("InstallConfigStore", "Software", "Valve", "Steam", "SentryFile"), "C:\\fake\\ssfn")
        self.assertIn('"C:\\\\fake\\\\ssfn"', ss.format_text_vdf(config))

    def test_lookup_ignores_case(self):
        tree = ss.parse_text_vdf('"A" { "Apps" { "1" "x" } }')
        self.assertEqual(tree.path("a", "apps", "1"), "x")

    def test_malformed_is_refused(self):
        for bad in ('"a" { "b" "c"', '"a" "b" }', '"a" { [$WIN32] }', '"a'):
            with self.assertRaises(ss.SteamError, msg=bad):
                ss.parse_text_vdf(bad)


class ShortcutId(unittest.TestCase):
    def test_pinned_value(self):
        # Pinned so a change to the Exe quoting or the name, which would orphan every installed entry's pictures
        # and Proton mapping, fails here. Steam's rule (as steamtinkerlaunch and SF4 Ember use it): crc32 of the
        # quoted Exe followed by the name, top bit set.
        appid = ss.shortcut_appid('"/home/deck/Games/SFxT-Ember/sfxt-ember-launcher.exe"', "SFxT Ember Netplay")
        self.assertEqual(appid, 0xCF080534)
        self.assertEqual(ss.as_signed32(appid), 0xCF080534 - (1 << 32))  # shortcuts.vdf stores it as int32


class Edits(unittest.TestCase):
    def setUp(self):
        self.root, self.steam, self.library = fake_tree()

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def test_locate_finds_the_second_library(self):
        game = ss.locate_game(str(self.steam), ss.SFXT_APPID)
        self.assertEqual(Path(game.game_dir), (self.library / "steamapps/common/Street Fighter X Tekken").resolve())
        self.assertEqual(Path(game.compat), (self.library / "steamapps/compatdata/209120").resolve())
        self.assertIsNone(ss.locate_game(str(self.steam), 1))

    def test_users_skip_the_anonymous_id(self):
        self.assertEqual([os.path.basename(u) for u in ss.steam_users(str(self.steam))], ["12345678"])

    def test_upsert_updates_in_place_and_keeps_play_time(self):
        root = {"shortcuts": {"0": {"AppName": "Other"}, "3": {"appname": "Mine", "exe": "old", "LastPlayTime": 7,
                                                               "tags": {"0": "Fav"}}}}
        slot = ss.upsert_shortcut(root, "Mine", {"AppName": "Mine", "Exe": "new", "tags": {}})
        self.assertEqual(slot, "3")
        entry = root["shortcuts"]["3"]
        self.assertEqual((entry["Exe"], entry["LastPlayTime"], entry["tags"]), ("new", 7, {"0": "Fav"}))
        self.assertNotIn("exe", entry)
        self.assertNotIn("appname", entry)
        self.assertEqual(ss.upsert_shortcut(root, "New", {"AppName": "New"}), "4")  # after the highest slot

    def test_compat_tool_replaces_an_earlier_mapping(self):
        config = ss.parse_text_vdf((self.steam / "config/config.vdf").read_text(encoding="utf-8"))
        ss.set_compat_tool(config, 2147483649, "proton_experimental")
        ss.set_compat_tool(config, 2147483649, "proton_9")
        mapping = config.path("InstallConfigStore", "Software", "Valve", "Steam", "CompatToolMapping")
        self.assertEqual([k for k, v in mapping.pairs], ["45760", "2147483649"])
        self.assertEqual(mapping.path("2147483649", "name"), "proton_9")
        self.assertEqual(mapping.path("45760", "name"), "proton_9")

    def test_launch_options_touch_only_the_game(self):
        path = self.steam / "userdata/12345678/config/localconfig.vdf"
        tree = ss.parse_text_vdf(path.read_text(encoding="utf-8"))
        option = ss.game_entry_option("/pfx/drive_c/SFxT-Ember/sfxt-ember-launcher.exe", '--game "Z:/g"')
        ss.set_launch_options(tree, ss.SFXT_APPID, option)
        apps = tree.path("UserLocalConfigStore", "Software", "Valve", "Steam", "apps")
        self.assertEqual(apps.path("209120", "LaunchOptions"), option)
        self.assertEqual(apps.path("209120", "LastPlayed"), "1730000000")
        self.assertEqual(apps.path("45760", "LaunchOptions"), "PROTON_LOG=1 %command%")
        self.assertEqual(option, "bash -c 'exec \"${@/*[Ss][Ff][Tt][Kk].[Ee][Xx][Ee]/"
                                 "/pfx/drive_c/SFxT-Ember/sfxt-ember-launcher.exe}\" --game \"Z:/g\"' -- %command%")

    def test_unsafe_paths_are_refused(self):
        for bad in ("/a'b/x.exe", "/a$b/x.exe", '/a"b/x.exe', "/a&b/x.exe"):
            with self.assertRaises(ss.SteamError, msg=bad):
                ss.game_entry_option(bad, "")

    def test_shortcut_command_writes_entry_pictures_and_proton(self):
        exe = self.root / "Ember/sfxt-ember-launcher.exe"
        brand = HERE.parents[1] / "assets/brand"
        args = ["shortcut", "--steam", str(self.steam), "--exe", str(exe), "--launch-options", "%command% x",
                "--icon", str(brand / "sfxt-ember-icon.png"), "--wide", str(brand / "sfxt-ember-wide.png"),
                "--logo", str(brand / "sfxt-ember-logo.png"), "--force"]
        self.assertEqual(ss.main(args), 0)
        self.assertEqual(ss.main(args), 0)  # Running it again updates; it does not add a second entry.
        user = self.steam / "userdata/12345678/config"
        entries = ss.read_binary_vdf((user / "shortcuts.vdf").read_bytes())[0]["shortcuts"]
        self.assertEqual(len(entries), 1)
        entry = entries["0"]
        appid = ss.shortcut_appid('"%s"' % os.path.abspath(exe), ss.DEFAULT_NAME)
        self.assertEqual(entry["appid"] & 0xFFFFFFFF, appid)
        self.assertEqual(entry["LaunchOptions"], "%command% x")
        grid = user / "grid"
        self.assertEqual(sorted(p.name for p in grid.iterdir()),
                         sorted(["%d.png" % appid, "%d_icon.png" % appid, "%d_logo.png" % appid, "%d.json" % appid]))
        self.assertEqual(entry["icon"], str(grid / ("%d_icon.png" % appid)))
        self.assertTrue((user / "shortcuts.vdf.bak").exists())
        config = ss.parse_text_vdf((self.steam / "config/config.vdf").read_text(encoding="utf-8"))
        self.assertEqual(config.path("InstallConfigStore", "Software", "Valve", "Steam", "CompatToolMapping",
                                     str(appid), "name"), "proton_experimental")

    def test_shortcut_prints_its_run_id(self):
        # steam://rungameid/<id>: the appid in the high half, the shortcut type 0x02 in the top byte of the low half.
        self.assertEqual(ss.shortcut_gameid(0x86BC5F99), 0x86BC5F9902000000)
        exe = self.root / "Ember/sfxt-ember-launcher.exe"
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(ss.main(["shortcut", "--steam", str(self.steam), "--exe", str(exe), "--dry-run"]), 0)
        appid = ss.shortcut_appid('"%s"' % os.path.abspath(exe), ss.DEFAULT_NAME)
        self.assertIn("SHORTCUT %d\nRUNGAMEID %d\n" % (appid, (appid << 32) | 0x02000000), out.getvalue())

    def test_apply_replaces_whole_files_and_removes_stale_pictures_last(self):
        vdf, stale = self.root / "shortcuts.vdf", self.root / "grid/1.jpg"
        vdf.write_bytes(b"old")
        stale.parent.mkdir()
        stale.write_bytes(b"stale")
        changes = ss.Changes()
        changes.remove(str(stale))
        changes.write(str(vdf), b"new", "test")
        changes.apply(dry_run=False)
        self.assertEqual((vdf.read_bytes(), (self.root / "shortcuts.vdf.bak").read_bytes()), (b"new", b"old"))
        self.assertFalse(stale.exists())
        self.assertEqual(list(self.root.rglob("*.tmp")), [])
        # A write that fails leaves the stale picture in place: nothing is removed before every write is done.
        stale.write_bytes(b"stale")
        (self.root / "not-a-folder").write_bytes(b"")
        changes = ss.Changes()
        changes.remove(str(stale))
        changes.write(str(vdf), b"newer", "test")
        changes.write(str(self.root / "not-a-folder/x.vdf"), b"x", "test")
        with self.assertRaises(OSError):
            changes.apply(dry_run=False)
        self.assertTrue(stale.exists())
        self.assertEqual(list(self.root.rglob("*.tmp")), [])

    def test_dry_run_writes_nothing(self):
        before = sorted(str(p) for p in self.root.rglob("*"))
        exe = self.root / "Ember/sfxt-ember-launcher.exe"
        self.assertEqual(ss.main(["shortcut", "--steam", str(self.steam), "--exe", str(exe), "--dry-run"]), 0)
        self.assertEqual(ss.main(["game-entry", "--steam", str(self.steam), "--exe", "/pfx/x.exe", "--dry-run"]), 0)
        self.assertEqual(sorted(str(p) for p in self.root.rglob("*")), before)


if __name__ == "__main__":
    unittest.main()
