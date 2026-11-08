#!/usr/bin/env python3
"""Ember SFxT Patch for SteamOS / Linux (and any OS with Python 3.8+): the same manifest, delta format and
overlay as SfxtPatch.exe (src/sfxt/patch), for players who would rather not run a Windows tool under Proton.
Standard library only. Never writes into the game folder except for the opt-in exe-patch / exe-restore.

  python3 sfxt_patch.py detect  [--game DIR] [--overlay DIR] [--full] [--json]
  python3 sfxt_patch.py build   [--game DIR] [--overlay DIR] [--reference DIR] [--with-media]
  python3 sfxt_patch.py verify  [--game DIR] [--overlay DIR]
  python3 sfxt_patch.py exe-patch | exe-restore [--game DIR]
  python3 sfxt_patch.py apply-delta BASE DELTA OUT

--game defaults to the Steam library's "Street Fighter X Tekken" (~/.local/share/Steam, ~/.steam/steam,
SD cards); --overlay to patch/overlay beside this script, the folder the Ember sidecar serves under Proton
(Z:\\home\\deck\\...). Linux file names are case-sensitive, the game's are not: every game path is looked up
case-insensitively.
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MAGIC = b'EDL1'


def key(path):
    k = path.replace('/', '\\').lower()
    while k.startswith('.\\'):
        k = k[2:]
    return k.lstrip('\\')


class Folder:
    """A folder whose files are found case-insensitively (the game's paths are Windows paths)."""

    def __init__(self, root):
        self.root = root
        self._dirs = {}

    def find(self, rel):
        parts = [p for p in rel.replace('\\', '/').split('/') if p and p != '.']
        cur = self.root
        for part in parts:
            exact = os.path.join(cur, part)
            if os.path.exists(exact):
                cur = exact
                continue
            listing = self._dirs.get(cur)
            if listing is None:
                try:
                    listing = {n.lower(): n for n in os.listdir(cur)}
                except OSError:
                    listing = {}
                self._dirs[cur] = listing
            name = listing.get(part.lower())
            if name is None:
                return None
            cur = os.path.join(cur, name)
        return cur if os.path.isfile(cur) else None

    def path(self, rel):
        """Where rel is or would be written (the overlay is ours: its names follow the manifest)."""
        return os.path.join(self.root, *[p for p in rel.replace('\\', '/').split('/') if p])


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def apply_delta(base, delta):
    """EDL1: magic, u64 base size, base sha256, u64 target size, target sha256, ops (1 copy u64 off u32 len,
    2 add u32 len bytes, 0 end). Both hashes are checked."""
    if delta[:4] != MAGIC:
        raise ValueError('not an Ember delta')
    base_size, = struct.unpack_from('<Q', delta, 4)
    base_sha = delta[12:44].hex()
    target_size, = struct.unpack_from('<Q', delta, 44)
    target_sha = delta[52:84].hex()
    if len(base) != base_size or hashlib.sha256(base).hexdigest() != base_sha:
        raise ValueError('the base is not the file this delta was made for')
    out = bytearray()
    at = 84
    while True:
        op = delta[at]
        at += 1
        if op == 0:
            break
        if op == 1:
            off, n = struct.unpack_from('<QI', delta, at)
            at += 12
            if off + n > len(base):
                raise ValueError('bad copy op')
            out += base[off:off + n]
        elif op == 2:
            n, = struct.unpack_from('<I', delta, at)
            at += 4
            out += delta[at:at + n]
            at += n
        else:
            raise ValueError('unknown delta op')
        if len(out) > target_size:
            raise ValueError('delta overruns its target')
    if len(out) != target_size or hashlib.sha256(out).hexdigest() != target_sha:
        raise ValueError("the result is not the delta's target")
    return bytes(out)


def load_manifest(package):
    with open(os.path.join(package, 'manifest.json'), encoding='utf-8') as f:
        m = json.load(f)
    if m.get('format') != 1:
        raise ValueError('unknown manifest format')
    return m


def state_hash(f, s):
    if s == 'target':
        return f['sha256']
    if s == 'absent' or s is None:
        return 'absent'
    return s['sha256']


def matches(path, f, quick):
    if not path or not os.path.isfile(path) or os.path.getsize(path) != f['size']:
        return False
    if quick and f.get('class') != 'gameplay':
        if not any(isinstance(s, dict) and s.get('size') == f['size'] for s in f.get('states', {}).values()):
            return True
    return sha256_file(path) == f['sha256']


def read_overlay_index(overlay):
    try:
        with open(os.path.join(overlay, 'overlay.txt'), encoding='utf-8-sig') as fh:
            return [l.rstrip('\r\n ') for l in fh if l.strip() and not l.startswith('#')]
    except OSError:
        return []


def write_overlay_index(overlay, m, paths):
    os.makedirs(overlay, exist_ok=True)
    tmp = os.path.join(overlay, 'overlay.txt.tmp')
    with open(tmp, 'w', encoding='utf-8', newline='\n') as fh:
        fh.write('# Ember SFxT Patch overlay: %s %s. One path per line, relative to the game folder.\n' % (m['id'], m['version']))
        for p in paths:
            fh.write(p + '\n')
    os.replace(tmp, os.path.join(overlay, 'overlay.txt'))


def inside(folder, path):
    a, b = os.path.normcase(os.path.realpath(folder)), os.path.normcase(os.path.realpath(path))
    return b == a or b.startswith(a.rstrip(os.sep) + os.sep)


def detect(game, overlay, m, quick):
    g = Folder(game)
    exe = g.find('SFTK.exe')
    exe_sha = sha256_file(exe) if exe else ''
    known = next((e for e in m['executables'] if e['sha256'] == exe_sha), None)
    served = {key(p) for p in read_overlay_index(overlay)} if overlay else set()
    ov = Folder(overlay) if overlay else None
    sources = [s['id'] for s in m['sources'] if s['id'] != m['target']]
    scores = {s: 0 for s in sources}
    lined = game_target = gp = gp_lined = 0
    failing = []
    for f in m['files']:
        path = g.find(f['path'])
        state = 'absent'
        if path:
            size = os.path.getsize(path)
            same = {f['sha256']} if size == f['size'] else set()
            same |= {s['sha256'] for s in f.get('states', {}).values() if isinstance(s, dict) and s.get('size') == size}
            if quick and f.get('class') != 'gameplay' and len(same) == 1:
                state = next(iter(same))
            elif quick and not same:
                state = 'size:%d' % size
            else:
                state = sha256_file(path)
        for s in sources:
            scores[s] += state_hash(f, f.get('states', {}).get(s)) == state
        ok = state == f['sha256']
        game_target += ok
        if not ok and key(f['path']) in served:
            ok = matches(ov.find(f['path']), f, quick)
        lined += ok
        if f.get('class') == 'gameplay':
            gp += 1
            gp_lined += ok
        if not ok and f.get('class') != 'media':
            failing.append(f['path'])
    n = len(m['files'])
    best = max(scores.items(), key=lambda kv: kv[1]) if scores else None
    if game_target == n:
        data = m['target']
    elif best and best[1] == n:
        data = best[0]
    elif best:
        data = 'unknown (closest %s: %d/%d)' % (best[0], best[1], n)
    else:
        data = 'unknown'
    return {'exe': exe_sha, 'exeName': known['name'] if known else 'unknown', 'build': (known or {}).get('build') or '',
            'supported': bool(known and known.get('supported')), 'data': data, 'patch': '%s %s' % (m['id'], m['version']),
            'files': n, 'linedUp': lined, 'gameplayFiles': gp, 'gameplayLinedUp': gp_lined, 'scores': scores, 'failing': failing,
            'ok': not failing}


def copy_verified(src, dest, sha):
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + '.tmp'
    shutil.copyfile(src, tmp)
    if sha256_file(tmp) != sha:
        os.remove(tmp)
        return False
    os.replace(tmp, dest)
    return True


def build(game, overlay, reference, package, m, skip_media, log):
    if not overlay or inside(game, overlay) or inside(overlay, game) or (reference and inside(reference, overlay)):
        log('refused: the overlay must be a folder of its own, outside the game and reference folders')
        return None
    g, ov = Folder(game), Folder(overlay)
    ref = Folder(reference) if reference else None
    r = dict(have=0, kept=0, copied=0, patched=0, fromReference=0, missing=0)
    missing, served = [], []
    for f in m['files']:
        if skip_media and f.get('class') == 'media':
            continue
        dest = ov.path(f['path'])
        if matches(g.find(f['path']), f, True):
            r['have'] += 1
            if os.path.isfile(dest):
                os.remove(dest)
            continue
        if matches(dest, f, False):
            r['kept'] += 1
            served.append(f['path'])
            continue
        done = False
        for c in f.get('copy', []):
            src = g.find(c['path'])
            if src and os.path.getsize(src) == f['size'] and copy_verified(src, dest, f['sha256']):
                r['copied'] += 1
                done = True
                break
        d = f.get('delta')
        if not done and d:
            base = g.find(d.get('basePath') or f['path'])
            if base and sha256_file(base) == d['base'] and os.path.isfile(os.path.join(package, d['file'])):
                try:
                    with open(base, 'rb') as b, open(os.path.join(package, d['file']), 'rb') as dl:
                        out = apply_delta(b.read(), dl.read())
                    os.makedirs(os.path.dirname(dest), exist_ok=True)
                    with open(dest + '.tmp', 'wb') as o:
                        o.write(out)
                    os.replace(dest + '.tmp', dest)
                    r['patched'] += 1
                    done = True
                except ValueError as e:
                    log('%s: delta not applied: %s' % (f['path'], e))
        if not done and ref:
            src = ref.find(f['path'])
            if src and os.path.getsize(src) == f['size'] and copy_verified(src, dest, f['sha256']):
                r['fromReference'] += 1
                done = True
        if done:
            served.append(f['path'])
        else:
            r['missing'] += 1
            missing.append(f['path'])
            if os.path.isfile(dest):
                os.remove(dest)
    write_overlay_index(overlay, m, served)
    r['missingPaths'] = missing
    return r


def exe_patch(game, package, m, log):
    g = Folder(game)
    exe = g.find('SFTK.exe')
    if not exe:
        log('no SFTK.exe')
        return False
    sha = sha256_file(exe)
    p = None
    for e in m.get('exePatches', []):
        if e['to'] == sha:
            log('SFTK.exe is already %s: nothing to do' % sha[:8])
            return True
        if e['from'] == sha:
            p = e
    if not p:
        log('SFTK.exe %s has no exe patch in this manifest' % sha[:8])
        return False
    with open(exe, 'rb') as b, open(os.path.join(package, p['delta']), 'rb') as d:
        out = apply_delta(b.read(), d.read())
    backup = os.path.join(os.path.dirname(exe), 'SFTK.exe.ember-backup')
    if os.path.exists(backup):
        if sha256_file(backup) != p['from']:
            log('SFTK.exe.ember-backup exists and is not the original: not touching it')
            return False
    elif not copy_verified(exe, backup, p['from']):
        log('could not write SFTK.exe.ember-backup: SFTK.exe left as it was')
        return False
    with open(exe + '.tmp', 'wb') as o:
        o.write(out)
    os.replace(exe + '.tmp', exe)
    if sha256_file(exe) != p['to']:
        copy_verified(backup, exe, p['from'])
        log('could not write SFTK.exe: put the original back')
        return False
    log('SFTK.exe %s -> %s (%s); the original is SFTK.exe.ember-backup' % (p['from'][:8], p['to'][:8], p['purpose']))
    return True


def exe_restore(game, m, log):
    g = Folder(game)
    exe, backup = g.find('SFTK.exe'), g.find('SFTK.exe.ember-backup')
    if not backup:
        log('no SFTK.exe.ember-backup: nothing to restore')
        return False
    original, current = sha256_file(backup), sha256_file(exe) if exe else ''
    p = next((e for e in m.get('exePatches', []) if e['from'] == original), None)
    if not p:
        log('SFTK.exe.ember-backup is not an exe this manifest patches: not restoring')
        return False
    if current not in (p['to'], p['from']):
        log('SFTK.exe changed since it was patched (%s): not overwriting it' % current[:8])
        return False
    if not copy_verified(backup, exe or os.path.join(game, 'SFTK.exe'), p['from']):
        log('could not restore SFTK.exe')
        return False
    os.remove(backup)
    log('SFTK.exe restored to %s' % p['from'][:8])
    return True


def steam_game():
    """The Steam library folder holding the game (app 209120) on Linux, or None."""
    homes = [os.path.expanduser(p) for p in ('~/.local/share/Steam', '~/.steam/steam', '~/.steam/root')]
    libraries = list(homes)
    for h in homes:
        try:
            with open(os.path.join(h, 'steamapps', 'libraryfolders.vdf'), encoding='utf-8', errors='replace') as f:
                text = f.read()
        except OSError:
            continue
        quoted = text.split('"')[1::2]
        libraries += [quoted[i + 1].replace('\\\\', '\\') for i, q in enumerate(quoted[:-1]) if q == 'path']
    for lib in libraries:
        folder = Folder(os.path.join(lib, 'steamapps', 'common'))
        exe = folder.find('Street Fighter X Tekken/SFTK.exe')
        if exe:
            return os.path.dirname(exe)
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(description='Ember SFxT Patch (SteamOS / Linux)')
    ap.add_argument('command', choices=['detect', 'build', 'verify', 'exe-patch', 'exe-restore', 'apply-delta'])
    ap.add_argument('args', nargs='*')
    ap.add_argument('--game')
    ap.add_argument('--overlay')
    ap.add_argument('--package', default=os.path.join(HERE, 'patch'))
    ap.add_argument('--reference')
    ap.add_argument('--with-media', action='store_true')
    ap.add_argument('--full', action='store_true')
    ap.add_argument('--json', action='store_true')
    a = ap.parse_args(argv)
    if a.command == 'apply-delta':
        base, delta, out = a.args
        with open(base, 'rb') as b, open(delta, 'rb') as d:
            data = apply_delta(b.read(), d.read())
        with open(out, 'wb') as o:
            o.write(data)
        print('%s: %d bytes' % (out, len(data)))
        return 0
    game = a.game or (HERE if os.path.isfile(os.path.join(HERE, 'SFTK.exe')) else steam_game())
    if not game or not Folder(game).find('SFTK.exe'):
        print('no SFTK.exe: pass --game <the game folder>')
        return 2
    overlay = a.overlay or os.path.join(a.package, 'overlay')
    m = load_manifest(a.package)
    if a.command == 'exe-patch':
        return 0 if exe_patch(game, a.package, m, print) else 1
    if a.command == 'exe-restore':
        return 0 if exe_restore(game, m, print) else 1
    if a.command == 'build':
        ref_file = os.path.join(a.package, 'reference.txt')
        reference = a.reference
        if reference:
            with open(ref_file, 'w', encoding='utf-8') as f:
                f.write(reference + '\n')
        elif os.path.isfile(ref_file):
            reference = open(ref_file, encoding='utf-8').read().strip()
        r = build(game, overlay, reference, a.package, m, not a.with_media, print)
        if r is None:
            return 1
        print('overlay %s: game has %d, kept %d, copied %d, patched %d, from reference %d, missing %d' % (
            overlay, r['have'], r['kept'], r['copied'], r['patched'], r['fromReference'], r['missing']))
        for p in r['missingPaths'][:20]:
            print('  missing ' + p)
    d = detect(game, overlay, m, not (a.full or a.command == 'verify'))
    if a.json:
        print(json.dumps(d))
    else:
        print('game     ' + game)
        print('SFTK.exe %s %s%s%s' % (d['exe'][:16], d['exeName'], ' [%s build]' % d['build'] if d['build'] else '',
                                     '' if d['supported'] else ' (not supported by Ember)'))
        print('data     ' + d['data'])
        print('patch    %s: %d/%d files lined up (gameplay %d/%d)%s' % (d['patch'], d['linedUp'], d['files'], d['gameplayLinedUp'],
                                                                       d['gameplayFiles'], ', ready' if d['ok'] else ''))
        for p in d['failing'][:10]:
            print('  differs ' + p)
        if len(d['failing']) > 10:
            print('  ... %d more' % (len(d['failing']) - 10))
    return 0 if d['ok'] and d['supported'] else 1


if __name__ == '__main__':
    sys.exit(main())
