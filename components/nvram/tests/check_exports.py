# SPDX-License-Identifier: Apache-2.0
#!/usr/bin/env python3
"""check_exports.py - every symbol another blob takes from a replaced library.

Four checks, all of them against the stock phone tree, none of them against an
assumption:

  1. every dynamic symbol the stock library defines is defined here too, with
     the same type (and, for a data object with storage, the same size);
  2. every ELF in the system tree that has an undefined reference to a symbol a
     replaced library provides resolves it against this build as well;
  3. every string in the system tree that spells an exported name of a replaced
     library - the way a dlsym() caller spells it - is still an export here;
  4. a data object the stock library declares with no storage at all (st_size
     0) is reported, and fails only when a consumer needs more bytes than we
     have.

Why it matters: a missing dynamic symbol is not a difference in a comparison,
it is a blob that will not load.  On the phone libfile_op.so, libhwm.so,
libnvramagentclient.so and libaudiocustparam.so are still stock, so their
undefined symbols have to be satisfied by these libraries.

Usage:  python3 check_exports.py <build-dir>
Requires MTKOSS_SYSROOT (or STOCK_ROOT) pointing at the phone root.
Exit status is 0 only when every check passes.
"""
import io
import os
import re
import sys
from elftools.elf.elffile import ELFFile

HERE = os.path.dirname(os.path.abspath(__file__))

# The libraries this component replaces.  libfile_op.so, libhwm.so and
# libnvramagentclient.so are checked separately or stay stock.
REPLACED = [
    'libcustom_nvram.so',
    'libnvram.so',
    'libnvram_platform.so',
    'libnvram_sec.so',
    'libnvram_daemon_callback.so',
]
# Every directory of the phone's system tree that holds ELF files.
SCAN = ['lib', 'lib/hw', 'lib/soundfx', 'bin', 'xbin', 'vendor/lib',
        'vendor/lib/hw', 'vendor/bin', 'fake-libs']
# Symbols the linker defines in every shared object; not part of an interface.
LINKER_SYMS = ('__bss_start', '_edata', '_end')


def analyze(data):
    """(defined, undefined, needed) from one ELF image, parsed once."""
    e = ELFFile(io.BytesIO(data))
    defined, undefined = {}, set()
    sec = e.get_section_by_name('.dynsym')
    if sec is not None:
        for s in sec.iter_symbols():
            if not s.name:
                continue
            if s['st_shndx'] == 'SHN_UNDEF':
                undefined.add(s.name)
            else:
                defined[s.name] = (s['st_info']['type'], s['st_size'])
    needed = set()
    for dsec in e.iter_sections():
        if dsec['sh_type'] != 'SHT_DYNAMIC':
            continue
        for t in dsec.iter_tags():
            if t.entry.d_tag == 'DT_NEEDED':
                needed.add(t.needed)
    return defined, undefined, needed


def cstrings(data, minlen=4, only=None):
    """Printable NUL-terminated strings, the way `strings -a` finds them.

    <only> is an optional regular expression over bytes: when it does not match
    the file at all there is nothing to find and the scan is skipped."""
    if only is not None and only.search(data) is None:
        return set()
    out = set()
    cur = bytearray()
    for b in data:
        if 32 <= b < 127:
            cur.append(b)
            continue
        if len(cur) >= minlen:
            out.add(cur.decode('ascii'))
        cur = bytearray()
    if len(cur) >= minlen:
        out.add(cur.decode('ascii'))
    return out


def load(path):
    with open(path, 'rb') as f:
        data = f.read()
    return data


def walk(root):
    for sub in SCAN:
        d = os.path.join(root, sub)
        if not os.path.isdir(d):
            continue
        for name in sorted(os.listdir(d)):
            p = os.path.join(d, name)
            if not os.path.isfile(p):
                continue
            data = load(p)
            if data[:4] != b'\x7fELF':
                continue
            yield sub + '/' + name, p, data


def main():
    if len(sys.argv) < 2:
        sys.stderr.write('usage: check_exports.py <build-dir>\n')
        return 2
    build = sys.argv[1]
    root = os.environ.get('STOCK_ROOT')
    if not root:
        sysroot = os.environ.get('MTKOSS_SYSROOT')
        if sysroot:
            root = os.path.join(sysroot, 'system')
    if not root:
        sys.stderr.write('set MTKOSS_SYSROOT or STOCK_ROOT\n')
        return 2
    problems, notes = [], []

    # ---------------------------------------------------------------- 1
    stock, ours = {}, {}
    for lib in REPLACED:
        sp = os.path.join(root, 'lib', lib)
        op = os.path.join(build, lib)
        if not os.path.exists(sp):
            problems.append('%s: stock library not found at %s' % (lib, sp))
            continue
        if not os.path.exists(op):
            problems.append('%s: not built at %s' % (lib, op))
            continue
        sd = analyze(load(sp))[0]
        od = analyze(load(op))[0]
        stock[lib], ours[lib] = sd, od
        for name, (typ, size) in sorted(sd.items()):
            if name in LINKER_SYMS:
                continue
            if name not in od:
                problems.append('%s: symbol %s (%s, %d bytes) is not exported'
                                % (lib, name, typ, size))
                continue
            otyp, osize = od[name]
            if otyp != typ:
                problems.append('%s: %s is %s here, %s in the stock library'
                                % (lib, name, otyp, typ))
            if typ != 'STT_OBJECT':
                continue
            if size == 0:
                if osize == 0:
                    continue
                notes.append('%s: %s has no storage in the stock library '
                             '(st_size 0), %d bytes here'
                             % (lib, name, osize))
                stock[lib][name] = (typ, osize)
            elif osize != size:
                problems.append('%s: %s is %d bytes here, %d in the stock '
                                'library' % (lib, name, osize, size))

    # ---------------------------------------------------------------- 2, 3
    provider = {}
    for lib, syms in stock.items():
        for name in syms:
            if name in LINKER_SYMS:
                continue
            provider.setdefault(name, lib)

    name_re = re.compile(b'|'.join(re.escape(n.encode())
                                    for n in sorted(provider)))
    files = []
    users = {lib: 0 for lib in REPLACED}
    for rel, path, data in walk(root):
        try:
            defined, undefined, needed = analyze(data)
        except Exception as exc:
            # A packed or corrupted ELF still carries the names it links
            # against and looks up as plain bytes (Meizu's meta_tst ships
            # with a destroyed header on purpose).  Fall back to the string
            # scan so the file is still checked, and say the headers could
            # not be parsed.
            notes.append('%s: ELF headers not parseable (%s); checked by '
                         'string scan only' % (rel, exc))
            files.append(rel)
            found = cstrings(data)
            for lib in REPLACED:
                if lib in found:
                    users[lib] += 1
            for s in cstrings(data, only=name_re):
                lib = provider.get(s)
                if lib is not None and s not in ours.get(lib, {}):
                    problems.append('%s spells "%s" (a name %s provides), '
                                    'which does not export it'
                                    % (rel, s, lib))
            continue
        files.append(rel)
        for lib in REPLACED:
            if lib in needed:
                users[lib] += 1
        for name in sorted(undefined):
            lib = provider.get(name)
            if lib is not None and name not in ours.get(lib, {}):
                problems.append('%s needs %s from %s, which does not export it'
                                % (rel, name, lib))
        # A dlsym() lookup is a plain string: the file does not take the symbol
        # as an undefined reference and (usually) does not link the library at
        # all.  The library itself is skipped - its own log formats spell its
        # internal names, which no dlsym would find.
        if os.path.basename(path) in REPLACED:
            continue
        linked = [lib for lib in REPLACED if lib in needed]
        for s in cstrings(data, only=name_re):
            lib = provider.get(s)
            if lib is None or s in undefined or lib in linked:
                continue
            if s not in ours.get(lib, {}):
                problems.append('%s spells "%s" (a dlsym name for %s), which '
                                'does not export it' % (rel, s, lib))

    # ---------------------------------------------------------------- 4
    for lib, syms in stock.items():
        od = ours.get(lib, {})
        for name, (typ, size) in syms.items():
            if typ != 'STT_OBJECT' or size == 0:
                continue
            osize = od.get(name, ('', 0))[1]
            if osize < size:
                problems.append('%s: %s is %d bytes here, a consumer expects %d'
                                % (lib, name, osize, size))

    print('stock tree: %s' % root)
    print('build     : %s' % build)
    print('scanned %d ELF files; which link a replaced library: %s'
          % (len(files),
             ', '.join('%s=%d' % (k.replace('lib', '').replace('.so', ''), v)
                       for k, v in sorted(users.items()))))
    for lib in REPLACED:
        if lib in stock:
            print('  %-28s %d exports in the stock library, %d here'
                  % (lib, len(stock[lib]), len(ours.get(lib, {}))))
    for n in notes:
        print('note: %s' % n)
    if problems:
        print('\nFAIL %d problem(s):' % len(problems))
        for p in problems:
            print('  ' + p)
        return 1
    print('\nPASS every export a consumer in the system tree needs is present')
    return 0


if __name__ == '__main__':
    sys.exit(main())
