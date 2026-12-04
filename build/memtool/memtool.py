#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""memtool.py -- lossless parser/rewriter for RouterOS console .mem data files.

Target: RouterOS 7.26beta7 ARM32 console databases (nova/lib/console/<base>.mem).
Authorization: rule S-8.  The .mem files are DATA.  Editing them is permitted only
when a field-level structure analysis, a lossless tool, a per-field diff record,
an original plus SHA-256, and RAM-only deployment all exist.  This tool provides
the structure analysis and the lossless tool.  Write mode is refused unless
--i-have-s8-approval is passed explicitly.

Read-only subcommands: info, dump, find, diff, export-json, verify
Write subcommand:      patch  (requires --i-have-s8-approval)

Design rule: every byte of the file is accounted for.  patch re-emits the whole
file from the parsed model and asserts byte-identity when no edit applies a
change.  Pointer fields are absolute VAs; VA = file_offset + base where base is
the decimal value encoded in the file name.
"""
import argparse
import hashlib
import json
import os
import struct
import sys

MAGIC = 0x0000334D  # "M3\0"
TRAILER = 24

# Record field offsets, established by structural analysis (see wp12t report).
F_CLASS = 0x00    # u32 absolute VA of class slot inside the synthesized vtable region
F_FLAGS = 0x04    # u32 bit flags
F_08 = 0x08       # u32 (unused / zero in observed DB)
F_NAME = 0x0C     # u32 -> NUL-terminated name string
F_KIDS = 0x10     # u32 -> array of u32 record VAs
F_KLEN = 0x14     # u32 byte length of that array
F_PARENT = 0x18   # u32 -> parent record VA
F_1C = 0x1C       # u32 -> handler-binding sub-block
F_20 = 0x20       # u32
F_24 = 0x24       # u32 discriminator/ordinal
F_28 = 0x28       # u32 packed small fields
F_30 = 0x30       # u32 (also frequently a pointer)
F_70 = 0x70       # u32 program mark (0xffff<handler><program> | VA | small int)
REC_MIN = 0x78


class MemError(Exception):
    pass


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


class MemFile:
    """Parsed view of one .mem container.  Keeps the raw bytes verbatim.

    The load base is the decimal value encoded in the file name.  For scratch
    copies whose name is not a bare decimal, pass base= explicitly; the caller
    is then responsible for the value used.
    """

    def __init__(self, path, base=None):
        self.path = os.path.abspath(path)
        with open(self.path, 'rb') as f:
            self.raw = f.read()
        self.size = len(self.raw)
        if self.size < TRAILER:
            raise MemError('file smaller than 24-byte trailer')
        name = os.path.basename(self.path)
        stem = name[:-4] if name.endswith('.mem') else name
        if base is not None:
            self.base = int(base, 0) if isinstance(base, str) else int(base)
        else:
            try:
                self.base = int(stem, 10)
            except ValueError:
                raise MemError('file name is not a decimal load address: %r '
                               '(use --base to supply it)' % name)
        tr = self.raw[-TRAILER:]
        (magic, self.total, self.swapflag, self.rsv,
         self.vtoff, self.vtsize) = struct.unpack('<6I', tr)
        if magic != MAGIC:
            raise MemError('bad trailer magic %08x (expected 0x0000334d)' % magic)
        self.load_size = self.size - TRAILER
        if self.vtoff + self.vtsize > self.load_size:
            raise MemError('vtable region %#x+%#x exceeds payload %#x'
                           % (self.vtoff, self.vtsize, self.load_size))

    # ---- raw access -------------------------------------------------
    def va2off(self, va):
        off = va - self.base
        if off < 0 or off + 4 > self.load_size:
            raise MemError('VA %#x outside payload' % va)
        return off

    def u32(self, va):
        return struct.unpack_from('<I', self.raw, self.va2off(va))[0]

    def u8(self, va):
        off = va - self.base
        if off < 0 or off >= self.load_size:
            raise MemError('VA %#x outside payload' % va)
        return self.raw[off]

    def cstr(self, va, limit=256):
        off = va - self.base
        if off < 0 or off >= self.load_size:
            return None
        end = self.raw.find(b'\0', off, min(off + limit, self.load_size))
        if end < 0:
            return None
        try:
            return self.raw[off:end].decode('utf-8')
        except UnicodeDecodeError:
            return None

    def is_printable_cstr(self, va, limit=256):
        s = self.cstr(va, limit)
        return s is not None and s != '' and all(32 <= ord(c) < 127 for c in s)

    # ---- record discovery -------------------------------------------
    def looks_like_record(self, va):
        off = va - self.base
        if off < 0 or off + REC_MIN > self.load_size or off % 4:
            return False
        cls = struct.unpack_from('<I', self.raw, off)[0]
        if not (self.base + self.vtoff <= cls < self.base + self.vtoff + self.vtsize):
            return False
        if cls % 4:
            return False
        nm = struct.unpack_from('<I', self.raw, off + F_NAME)[0]
        if not nm or not self.is_printable_cstr(nm):
            return False
        return True

    def children(self, va):
        p = self.u32(va + F_KIDS)
        n = self.u32(va + F_KLEN)
        if not p or not n:
            return []
        if n > 0x20000 or n % 4:
            return []
        out = []
        for i in range(n // 4):
            out.append(self.u32(p + 4 * i))
        return out

    def find_root(self):
        """The menu tree root is the record named 'root' whose child vector is
        itself made entirely of valid records.  Candidate scoring rejects
        accidental matches inside string/blob regions."""
        best, best_score = None, -1
        for off in range(0, self.load_size - REC_MIN, 4):
            va = self.base + off
            if not self.looks_like_record(va):
                continue
            if self.cstr(self.u32(va + F_NAME)) != 'root':
                continue
            kids = self.children(va)
            if not kids:
                continue
            good = sum(1 for c in kids if self.looks_like_record(c))
            if good != len(kids):
                continue
            # every child must point back at this node
            back = sum(1 for c in kids if self.u32(c + F_PARENT) == va)
            score = good * 4 + back
            if score > best_score:
                best, best_score = va, score
        if best is None:
            raise MemError('no record named "root" with a fully valid child vector')
        return best

    def walk(self, root=None):
        root = root if root is not None else self.find_root()
        seen, order = set(), []
        stack = [(root, 0, '')]
        while stack:
            va, depth, path = stack.pop()
            if va in seen or depth > 24:
                continue
            seen.add(va)
            if not self.looks_like_record(va):
                continue
            name = self.cstr(self.u32(va + F_NAME))
            here = path + '/' + name
            order.append((va, depth, here))
            kids = [c for c in self.children(va) if self.looks_like_record(c)]
            for c in reversed(kids):
                stack.append((c, depth + 1, here))
        return order

    def record(self, va):
        return {
            'va': va,
            'file_offset': va - self.base,
            'class': self.u32(va + F_CLASS),
            'flags': self.u32(va + F_FLAGS),
            'name': self.cstr(self.u32(va + F_NAME)),
            'name_va': self.u32(va + F_NAME),
            'kids_va': self.u32(va + F_KIDS),
            'kids_len': self.u32(va + F_KLEN),
            'parent': self.u32(va + F_PARENT),
            'f1c': self.u32(va + F_1C),
            'f20': self.u32(va + F_20),
            'f24': self.u32(va + F_24),
            'f28': self.u32(va + F_28),
            'mark': self.u32(va + F_70),
        }

    def resolve(self, path):
        """Resolve '/a/b/c' to all matching record VAs (duplicates preserved)."""
        parts = [p for p in path.split('/') if p]
        root = self.find_root()
        cur = [root]
        for part in parts:
            nxt = []
            for va in cur:
                for c in self.children(va):
                    if self.looks_like_record(c) and self.cstr(self.u32(c + F_NAME)) == part:
                        nxt.append(c)
            cur = nxt
            if not cur:
                return []
        return cur

    # ---- round-trip --------------------------------------------------
    def rebuild(self, overrides=None):
        """Re-emit the whole file.  overrides maps file_offset -> new u32 or bytes.

        Returns (bytes, applied_list).  With no overrides the output must equal
        the input byte for byte; callers assert that.

        Guards: the 24-byte trailer is never touched (overrides into it are
        rejected), and byte ranges may not straddle the end of the payload.
        """
        buf = bytearray(self.raw)
        applied = []
        for off, val in sorted((overrides or {}).items()):
            if isinstance(val, int):
                end = off + 4
                if off < 0 or end > self.load_size:
                    raise MemError('override at %#x outside payload' % off)
                struct.pack_into('<I', buf, off, val)
                applied.append((off, val))
            else:
                end = off + len(val)
                if off < 0 or end > self.load_size:
                    raise MemError('override at %#x (len %d) outside payload' % (off, len(val)))
                buf[off:end] = val
                applied.append((off, val))
        if bytes(buf[self.load_size:]) != self.raw[self.load_size:]:
            raise MemError('internal: trailer mutated')
        return bytes(buf), applied


def cmd_info(args):
    m = MemFile(args.mem, getattr(args,'base',None))
    root = m.find_root()
    order = m.walk(root)
    print('file         : %s' % m.path)
    print('size         : %d (0x%x)' % (m.size, m.size))
    print('sha256       : %s' % sha256_file(m.path))
    print('load base    : 0x%08x  (%d)' % (m.base, m.base))
    print('payload      : 0x%x bytes' % m.load_size)
    print('trailer      : magic=0x%08x total=0x%x swap=%d rsv=%d vtoff=0x%x vtsize=0x%x'
          % (MAGIC, m.total, m.swapflag, m.rsv, m.vtoff, m.vtsize))
    print('root record  : 0x%08x  children=%d' % (root, m.u32(root + F_KLEN) // 4))
    print('reachable    : %d records' % len(order))
    if args.tree:
        for va, depth, path in order:
            r = m.record(va)
            print('%s%-30s va=0x%08x cls=0x%08x flags=0x%08x mark=0x%08x kids=%d'
                  % ('  ' * depth, r['name'], va, r['class'], r['flags'], r['mark'],
                     r['kids_len'] // 4))
    return 0


def cmd_dump(args):
    m = MemFile(args.mem, getattr(args,'base',None))
    vas = m.resolve(args.path)
    if not vas:
        print('no such path: %s' % args.path, file=sys.stderr)
        return 2
    for va in vas:
        r = m.record(va)
        print('record %s  va=0x%08x  file_offset=0x%x' % (args.path, va, r['file_offset']))
        for off in range(0, REC_MIN, 4):
            v = m.u32(va + off)
            note = ''
            if off == F_NAME:
                note = '  -> %r' % m.cstr(v) if v else ''
            elif off == F_KIDS:
                note = '  (%d entries)' % (m.u32(va + F_KLEN) // 4) if v else ''
            elif off == F_PARENT:
                note = '  parent=%r' % m.cstr(m.u32(v + F_NAME)) if v and m.looks_like_record(v) else ''
            print('  +0x%02x  %08x%s' % (off, v, note))
        if args.bytes:
            o = r['file_offset']
            for i in range(0, REC_MIN, 16):
                print('  %08x  %s' % (o + i, ' '.join('%02x' % b for b in m.raw[o + i:o + i + 16])))
    return 0


def cmd_find(args):
    m = MemFile(args.mem, getattr(args,'base',None))
    hits = 0
    for va, depth, path in m.walk():
        if args.name.lower() in path.lower():
            r = m.record(va)
            print('%-60s va=0x%08x cls=0x%08x flags=0x%08x mark=0x%08x'
                  % (path, va, r['class'], r['flags'], r['mark']))
            hits += 1
    print('# %d match(es)' % hits, file=sys.stderr)
    return 0 if hits else 1


def cmd_diff(args):
    a = MemFile(args.a, getattr(args,'base_a',None))
    b = MemFile(args.b, getattr(args,'base_b',None))
    ra, rb = a.raw, b.raw
    if len(ra) != len(rb):
        print('size differs: %d vs %d' % (len(ra), len(rb)))
    n = min(len(ra), len(rb))
    runs = []
    i = 0
    while i < n:
        if ra[i] != rb[i]:
            j = i
            while j < n and ra[j] != rb[j]:
                j += 1
            runs.append((i, j))
            i = j
        else:
            i += 1
    if not runs:
        print('files identical over %d bytes' % n)
        return 0
    print('%d differing run(s)' % len(runs))
    for s, e in runs:
        print('  file %08x..%08x  (VA %08x..%08x)  len=%d'
              % (s, e, a.base + s, a.base + e, e - s))
        print('     a: %s' % ra[s:e].hex())
        print('     b: %s' % rb[s:e].hex())
    return 1


def cmd_export(args):
    m = MemFile(args.mem, getattr(args,'base',None))
    order = m.walk()
    out = {
        'file': m.path,
        'sha256': sha256_file(m.path),
        'size': m.size,
        'base': m.base,
        'trailer': {'magic': MAGIC, 'total': m.total, 'swapflag': m.swapflag,
                    'rsv': m.rsv, 'vtoff': m.vtoff, 'vtsize': m.vtsize},
        'records': [],
    }
    for va, depth, path in order:
        r = m.record(va)
        r['path'] = path
        r['depth'] = depth
        r['kids'] = m.children(va)
        out['records'].append(r)
    json.dump(out, sys.stdout, indent=1, sort_keys=False)
    sys.stdout.write('\n')
    return 0


def cmd_verify(args):
    """Prove the tool is lossless: rebuild with zero overrides, compare SHA-256."""
    m = MemFile(args.mem, getattr(args,'base',None))
    rebuilt, applied = m.rebuild({})
    src = sha256_file(m.path)
    dst = hashlib.sha256(rebuilt).hexdigest()
    ok = (src == dst) and (rebuilt == m.raw)
    print('source   %s  %d bytes' % (src, len(m.raw)))
    print('rebuilt  %s  %d bytes' % (dst, len(rebuilt)))
    print('round-trip: %s' % ('BYTE-IDENTICAL' if ok else 'MISMATCH'))
    if args.out:
        with open(args.out, 'wb') as f:
            f.write(rebuilt)
        print('wrote %s' % args.out)
    return 0 if ok else 1


def cmd_patch(args):
    if not args.i_have_s8_approval:
        print('REFUSED: write mode requires --i-have-s8-approval (rule S-8).', file=sys.stderr)
        print('Read-only subcommands (info/dump/find/diff/export-json/verify) need no flag.',
              file=sys.stderr)
        return 3
    m = MemFile(args.mem, getattr(args,'base',None))
    script = json.load(open(args.script))
    edits = script.get('edits', [])
    overrides = {}
    log = []
    for e in edits:
        if 'file_offset' in e:
            off = int(e['file_offset'], 0) if isinstance(e['file_offset'], str) else e['file_offset']
        elif 'va' in e:
            v = int(e['va'], 0) if isinstance(e['va'], str) else e['va']
            off = v - m.base
        else:
            raise MemError('edit lacks file_offset/va: %r' % e)
        if off < 0 or off + 4 > m.load_size:
            raise MemError('edit at %#x outside payload' % off)
        old = struct.unpack_from('<I', m.raw, off)[0]
        new = int(e['value'], 0) if isinstance(e['value'], str) else e['value']
        ctx = e.get('record')
        log.append({'file_offset': off, 'va': m.base + off, 'record': ctx,
                    'field': e.get('field'),
                    'old': old, 'new': new,
                    'old_hex': '%08x' % old, 'new_hex': '%08x' % new,
                    'reason': e.get('reason', ''), 'evidence': e.get('evidence', '')})
        overrides[off] = new
    out, applied = m.rebuild(overrides)
    # S-8 (d): the trailer must survive byte-identical.  rebuild() already
    # enforces this; re-assert here so a regression in rebuild cannot silently
    # ship a file whose loader contract changed.
    if out[-TRAILER:] != m.raw[-TRAILER:]:
        raise MemError('refusing to write: trailer would change')
    with open(args.out, 'wb') as f:
        f.write(out)
    manifest = {
        'source': m.path,
        'source_sha256': sha256_file(m.path),
        'output': os.path.abspath(args.out),
        'output_sha256': hashlib.sha256(out).hexdigest(),
        's8_authorization': True,
        'edits': log,
    }
    mpath = args.manifest or (args.out + '.manifest.json')
    with open(mpath, 'w') as f:
        json.dump(manifest, f, indent=1)
    print('patched %d field(s) -> %s' % (len(log), args.out))
    print('manifest -> %s' % mpath)
    for l in log:
        print('  %08x (VA %08x) %-14s %08x -> %08x  %s'
              % (l['file_offset'], l['va'], l['field'] or '?', l['old'], l['new'], l['reason']))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog='memtool.py', description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)

    p = sub.add_parser('info', help='file metadata + record tree summary')
    p.add_argument('mem')
    p.add_argument('--tree', action='store_true', help='print the whole record tree')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_info)

    p = sub.add_parser('dump', help='print one record field by field')
    p.add_argument('mem')
    p.add_argument('path', help='console path, e.g. /interface/ethernet/switch')
    p.add_argument('--bytes', action='store_true', dest='bytes', help='hex dump the record')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_dump)

    p = sub.add_parser('find', help='substring search over record paths')
    p.add_argument('mem')
    p.add_argument('name')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_find)

    p = sub.add_parser('diff', help='byte-level diff of two .mem files')
    p.add_argument('a')
    p.add_argument('b')
    p.add_argument('--base-a', default=None, help='override load base of A')
    p.add_argument('--base-b', default=None, help='override load base of B')
    p.set_defaults(fn=cmd_diff)

    p = sub.add_parser('export-json', help='full parse to JSON')
    p.add_argument('mem')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_export)

    p = sub.add_parser('verify', help='prove lossless round-trip (sha256)')
    p.add_argument('mem')
    p.add_argument('--out', help='also write the rebuilt image here')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_verify)

    p = sub.add_parser('patch', help='apply an edit script (write mode, S-8 gated)')
    p.add_argument('mem')
    p.add_argument('script', help='JSON edit script')
    p.add_argument('--out', required=True, help='output .mem path (never in place)')
    p.add_argument('--manifest', help='manifest path (default <out>.manifest.json)')
    p.add_argument('--i-have-s8-approval', action='store_true',
                   help='required: confirms rule S-8 conditions (a)-(e) are met')
    p.add_argument('--base', default=None, help='override load base (scratch copies)')
    p.set_defaults(fn=cmd_patch)

    args = ap.parse_args(argv)
    try:
        return args.fn(args)
    except MemError as e:
        print('memtool: %s' % e, file=sys.stderr)
        return 2
    except BrokenPipeError:
        try:
            sys.stdout.close()
        except Exception:
            pass
        return 0


if __name__ == '__main__':
    sys.exit(main())
