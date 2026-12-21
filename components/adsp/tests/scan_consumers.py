#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Consumer scan for the adsp component.

Proves the removal verdicts of SPEC.md section 2 mechanically:

  stock   scan every ELF of the stock system tree for DT_NEEDED entries and
          NUL-terminated name strings of the removed libraries; the closed
          audio HAL and its dependency chain MUST show up (control: a scanner
          that finds nothing everywhere proves nothing);
  image   scan only the files the Android 11 image ships (the device tree's
          proprietary-files.txt) minus the files the mtk-oss components
          replace; NO consumer may remain;
  refs    scan reference-bearing text (device tree, open HAL component,
          optional AOSP tree) for the library names outside an allowlist.

Pure standard library; no readelf dependency.  Library names are matched as
whole strings ("libblisrc.so" never matches inside "libblisrc32.so").
"""

import argparse
import os
import re
import struct
import sys

DT_NULL, DT_NEEDED, DT_STRTAB, DT_SONAME = 0, 1, 5, 14
PT_LOAD, PT_DYNAMIC = 1, 2


def _cstring(buf, off):
    end = buf.index(b'\x00', off)
    return buf[off:end].decode('utf-8', 'replace')


def elf_dynamic(path):
    """Return (soname, needed[]) for an ELF file, or None if not ELF."""
    try:
        with open(path, 'rb') as f:
            data = f.read()
    except OSError:
        return None
    if len(data) < 64 or data[:4] != b'\x7fELF':
        return None
    ei_class, ei_data = data[4], data[5]
    if ei_data != 1:
        return None  # big-endian targets are not supported here
    if ei_class == 1:
        phoff = struct.unpack_from('<I', data, 28)[0]
        phentsize, phnum = struct.unpack_from('<HH', data, 42)
        phfmt, phsize = '<IIIIIIII', 32
    elif ei_class == 2:
        phoff = struct.unpack_from('<Q', data, 32)[0]
        phentsize, phnum = struct.unpack_from('<HH', data, 54)
        phfmt, phsize = '<IIQQQQQQ', 56
    else:
        return None
    loads, dynamic = [], None
    for i in range(phnum):
        off = phoff + i * phentsize
        if off + phsize > len(data):
            break
        vals = struct.unpack_from(phfmt, data, off)
        p_type = vals[0]
        if ei_class == 1:
            _, p_offset, p_vaddr, _, p_filesz, _, _, _ = vals
        else:
            _, _, p_offset, p_vaddr, _, p_filesz, _, _ = vals
        if p_type == PT_LOAD:
            loads.append((p_vaddr, p_vaddr + p_filesz, p_offset))
        elif p_type == PT_DYNAMIC:
            dynamic = (p_offset, p_filesz)
    if dynamic is None:
        return ('', [])

    def v2o(vaddr):
        for lo, hi, off in loads:
            if lo <= vaddr < hi:
                return off + (vaddr - lo)
        return None

    doff, dsz = dynamic
    entsize = 8 if ei_class == 1 else 16
    fmt = '<iI' if ei_class == 1 else '<iQ'
    strtab = None
    needed_vals, soname_val = [], None
    for i in range(dsz // entsize):
        tag, val = struct.unpack_from(fmt, data, doff + i * entsize)
        if tag == DT_NULL:
            break
        if tag == DT_STRTAB:
            strtab = val
        elif tag == DT_NEEDED:
            needed_vals.append(val)
        elif tag == DT_SONAME:
            soname_val = val
    if strtab is None:
        return ('', [])
    stroff = v2o(strtab)
    if stroff is None:
        return ('', [])

    def dynstr(val):
        return _cstring(data, stroff + val)

    soname = dynstr(soname_val) if soname_val is not None else ''
    return (soname, [dynstr(v) for v in needed_vals])


def iter_image_files(listfile, sysroot):
    """Yield (relpath, abspath) for each entry of a proprietary-files.txt."""
    with open(listfile) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            rel = line.split(':')[0].strip()
            if rel.startswith('-'):
                continue  # extract-utils "leave out" marker
            yield rel, os.path.join(sysroot, rel)


def scan_elfs(paths, sonames):
    """Yield (path, soname, kind) for every consumer relation found.

    kind is 'needed' for DT_NEEDED, 'string' for a NUL-terminated name
    string (dlopen candidate).  A library never counts as its own consumer.
    """
    libset = set(sonames)
    needles = {s: s.encode() + b'\x00' for s in sonames}
    for path in paths:
        dyn = elf_dynamic(path)
        if dyn is None:
            continue
        soname, needed = dyn
        for lib in needed:
            if lib in libset:
                yield (path, lib, 'needed')
        try:
            with open(path, 'rb') as f:
                blob = f.read()
        except OSError:
            continue
        for lib, needle in needles.items():
            if lib == soname:
                continue
            if needle in blob:
                yield (path, lib, 'string')


def cmd_stock(args):
    sonames = args.libs.split(',')
    paths = []
    for root, _dirs, files in os.walk(args.root):
        for fn in files:
            paths.append(os.path.join(root, fn))
    findings = sorted(set(scan_elfs(paths, sonames)))
    for path, lib, kind in findings:
        print('CONSUMER %s %s (%s)' % (os.path.relpath(path, args.root), lib, kind))
    if args.expect == 'any' and not findings:
        print('FAIL: stock control scan found no consumer; the scanner is broken')
        return 1
    if args.expect == 'none' and findings:
        print('FAIL: %d consumer relation(s) remain' % len(findings))
        return 1
    print('ok: %d consumer relation(s)' % len(findings))
    return 0


def cmd_image(args):
    sonames = args.libs.split(',')
    remove = set()
    for f in args.remove_file or []:
        with open(f) as fh:
            remove.update(x.strip() for x in fh if x.strip())
    paths = []
    for rel, abspath in iter_image_files(args.list, args.root):
        if rel in remove:
            continue
        if os.path.exists(abspath):
            paths.append(abspath)
        else:
            print('note: listed but absent from sysroot: %s' % rel)
    findings = sorted(set(scan_elfs(paths, sonames)))
    for path, lib, kind in findings:
        print('CONSUMER %s %s (%s)' % (os.path.relpath(path, args.root), lib, kind))
    if findings:
        print('FAIL: %d consumer relation(s) remain in the open image' % len(findings))
        return 1
    print('ok: no file of the open image consumes any removed library')
    return 0


COMMENT_RE = re.compile(r'/\*.*?\*/|//[^\n]*', re.S)


def strip_comments(text):
    return COMMENT_RE.sub('', text)


def name_regex(soname):
    """Whole-word pattern for a soname and for its bare basename."""
    bare = soname[:-3] if soname.endswith('.so') else soname
    return re.compile(r'(?<![A-Za-z0-9_])(%s|%s)(?![A-Za-z0-9_])'
                      % (re.escape(soname), re.escape(bare)))


def cmd_refs(args):
    """Scan reference-bearing files for the library names.

    ELF files are skipped (consumers among them are covered by the image
    scan); text files are scanned with C comments stripped; binary non-ELF
    files raw.  Matches allowed by the allowlist regexes are reported as
    notes; anything else fails.
    """
    patterns = [(s, name_regex(s)) for s in args.libs.split(',') if s]
    allow = []
    if args.allowlist:
        with open(args.allowlist) as f:
            for line in f:
                line = line.strip()
                if line and not line.startswith('#'):
                    allow.append(re.compile(line))
    bad = 0
    for root in args.roots:
        for dirpath, _dirs, files in os.walk(root):
            for fn in files:
                path = os.path.join(dirpath, fn)
                rel = os.path.relpath(path, args.base) if args.base else path
                try:
                    with open(path, 'rb') as f:
                        blob = f.read()
                except OSError:
                    continue
                if blob[:4] == b'\x7fELF':
                    continue
                try:
                    hay = strip_comments(blob.decode('utf-8'))
                except UnicodeDecodeError:
                    hay = None
                for soname, rx in patterns:
                    if hay is not None:
                        hit = rx.search(hay)
                    else:
                        hit = (soname.encode() + b'\x00') in blob
                    if not hit:
                        continue
                    if any(r.search(rel) for r in allow):
                        print('note: allowlisted reference %s: %s' % (rel, soname))
                        continue
                    print('REF %s: %s' % (rel, soname))
                    bad += 1
    if bad:
        print('FAIL: %d non-allowlisted reference(s)' % bad)
        return 1
    print('ok: no non-allowlisted references')
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)

    def common(p):
        p.add_argument('--root', required=True)
        p.add_argument('--libs', required=True,
                       help='comma-separated sonames, e.g. libblisrc.so,libmsbc_mtk.so')

    p = sub.add_parser('stock')
    common(p)
    p.add_argument('--expect', choices=['any', 'none'], default='any')
    p.set_defaults(func=cmd_stock)

    p = sub.add_parser('image')
    common(p)
    p.add_argument('--list', required=True, help='proprietary-files.txt')
    p.add_argument('--remove-file', action='append',
                   help='file with one removed relpath per line (repeatable)')
    p.set_defaults(func=cmd_image)

    p = sub.add_parser('refs')
    p.add_argument('--roots', nargs='+', required=True)
    p.add_argument('--base')
    p.add_argument('--libs', required=True)
    p.add_argument('--allowlist')
    p.set_defaults(func=cmd_refs)

    args = ap.parse_args()
    sys.exit(args.func(args))


if __name__ == '__main__':
    main()
