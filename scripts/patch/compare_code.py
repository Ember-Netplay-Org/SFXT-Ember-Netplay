"""Is the gameplay code of two SFTK.exe builds the same? (docs/design/patch/VERSIONS.md)

Usage: python compare_code.py <a.exe> <a_rtti.json> <b.exe> <b_rtti.json> [--list N]

Pairs every virtual function of the two builds by RTTI class (mangled name + subobject
offset) and vftable slot, cuts each function at its MSVC int3 padding, masks every
relocated dword and rel32 branch/call displacement (addresses differ between links), and
compares the rest byte for byte: opcodes, registers, stack offsets, field offsets and
immediate constants (frame data, damage scaling, timers) must all match. Prints the
identical/different counts per namespace and the differing functions of the battle code.
Read-only; the exes must be unpacked (Steam: Steamless output). rtti.json comes from
tools/rtti.py of the RE workspace.
"""
import json
import re
import struct
import sys
from collections import defaultdict

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

CS = Cs(CS_ARCH_X86, CS_MODE_32)


class Pe:
    def __init__(self, path):
        self.d = d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        ns, osz = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
        self.base = struct.unpack_from('<I', d, pe + 52)[0]
        self.secs = []
        for i in range(ns):
            n, vs, va, rs, ro = struct.unpack_from('<8sIIII', d, pe + 24 + osz + i * 40)
            self.secs.append((n.rstrip(b'\0').decode(), va, vs, ro, rs))
        reloc_rva, reloc_size = struct.unpack_from('<II', d, pe + 24 + 96 + 5 * 8)
        self.relocs = set()
        if reloc_rva:
            off = self.off(self.base + reloc_rva)
            end = off + reloc_size
            while off < end:
                page, size = struct.unpack_from('<II', d, off)
                if not size:
                    break
                for i in range(8, size, 2):
                    e = struct.unpack_from('<H', d, off + i)[0]
                    if e >> 12 == 3:
                        self.relocs.add(self.base + page + (e & 0xFFF))
                off += size
        self.text = next(s for s in self.secs if s[0] == '.text')

    def off(self, va):
        rva = va - self.base
        for _, sva, vs, ro, rs in self.secs:
            if sva <= rva < sva + max(vs, rs):
                return ro + rva - sva
        return None

    def is_code(self, va):
        _, sva, vs, _, _ = self.text
        return sva <= va - self.base < sva + vs

    def body(self, va, limit=0x4000):
        """The function's masked bytes, up to the int3 padding after a ret/jmp."""
        o = self.off(va)
        code = self.d[o:o + limit]
        out = []
        last = None
        tables = set()  # switch tables (jmp [r*4+T], movzx r, byte [r+T]) follow the code: stop there
        for ins in CS.disasm(code, va):
            if tables and ins.address >= min(tables):
                break
            if '[' in ins.op_str and ('*4 +' in ins.op_str or 'byte ptr [e' in ins.op_str):
                try:
                    t = int(ins.op_str.rsplit('+', 1)[1].strip(' ]'), 16)
                    if va < t < va + limit:
                        tables.add(t)
                except (ValueError, IndexError):
                    pass
            b = list(ins.bytes)
            for i in range(ins.size):
                if ins.address + i in self.relocs:
                    b[i:i + 4] = [None] * 4
            if ins.mnemonic == 'call' or ins.mnemonic.startswith('j'):
                if ins.bytes[0] in (0xE8, 0xE9) or (ins.bytes[0] == 0x0F and ins.size == 6):
                    b[-4:] = [None] * 4
            if ins.mnemonic == 'int3' and last in ('ret', 'jmp', 'int3'):
                break
            out.extend(b)
            last = ins.mnemonic
            # A function whose end falls on the 16-byte boundary has no padding: the next starts here.
            if last in ('ret', 'jmp') and (ins.address + ins.size - va) % 16 == 0 and not (ins.address + ins.size) % 16:
                nxt = self.d[o + ins.address + ins.size - va:o + ins.address + ins.size - va + 3]
                if nxt[:1] in (b'\x55', b'\x56', b'\x53', b'\x57', b'\x8b', b'\x83', b'\x6a', b'\x51') or nxt[:3] == b'\x8b\xff\x55':
                    break
        return out


def elsewhere(body, text):
    """The masked body occurs somewhere in the other build's .text (identical COMDAT folding
    picked another copy for the vftable slot)."""
    pattern = b''.join(b'.' if x is None else re.escape(bytes([x])) for x in body)
    return re.search(pattern, text, re.DOTALL) is not None


def namespace(cls):
    parts = cls.split('::')
    if parts[:2] == ['XG', 'SFTK'] and len(parts) > 2:
        return 'XG::SFTK::' + parts[2]
    return parts[0] if len(parts) > 1 else '(global)'


def main():
    a, ar, b, br = sys.argv[1:5]
    listing = int(sys.argv[sys.argv.index('--list') + 1]) if '--list' in sys.argv else 20
    pa, pb = Pe(a), Pe(b)
    ra = {(r['mangled'], r['offset']): r for r in json.load(open(ar))}
    rb = {(r['mangled'], r['offset']): r for r in json.load(open(br))}
    pairs = {}
    owner = {}
    for key, r in ra.items():
        o = rb.get(key)
        if not o or len(o['funcs']) != len(r['funcs']):
            continue
        for fa, fb in zip(r['funcs'], o['funcs']):
            if pa.is_code(fa) and pb.is_code(fb):
                pairs.setdefault(fa, fb)
                owner.setdefault(fa, r['class'])
    stats = defaultdict(lambda: [0, 0, 0])  # identical, same code elsewhere (linker folding), different
    diffs = defaultdict(list)
    text_b = pb.d[pb.text[3]:pb.text[3] + pb.text[4]]
    for fa, fb in pairs.items():
        body_a = pa.body(fa)
        kind = 0 if body_a == pb.body(fb) else 1 if elsewhere(body_a, text_b) else 2
        ns = namespace(owner[fa])
        stats[ns][kind] += 1
        if kind == 2:
            diffs[ns].append((owner[fa], fa, fb))
    only_a = len(set(ra) - set(rb))
    only_b = len(set(rb) - set(ra))
    total = [sum(v[i] for v in stats.values()) for i in range(3)]
    print(f'classes paired {len(set(ra) & set(rb))}, only in a {only_a}, only in b {only_b}')
    print(f'virtual functions paired {len(pairs)}: identical {total[0]}, same code elsewhere {total[1]}, different {total[2]}')
    for ns in sorted(stats, key=lambda n: -sum(stats[n])):
        s = stats[ns]
        if s[2] or sum(s) >= 50:
            print(f'  {ns:40} identical {s[0]:6} elsewhere {s[1]:4} different {s[2]:4}')
    for ns in sorted(diffs):
        if 'Battle' in ns or listing >= 1000:
            print(f'-- different in {ns}:')
            for cls, fa, fb in diffs[ns][:listing]:
                print(f'   {cls} a {fa:#x} b {fb:#x}')
    print('-- classes only in a:', sorted(r['class'] for k, r in ra.items() if k not in rb)[:40])
    print('-- classes only in b:', sorted(r['class'] for k, r in rb.items() if k not in ra)[:40])


if __name__ == '__main__':
    main()
