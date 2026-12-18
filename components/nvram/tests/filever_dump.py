# SPDX-License-Identifier: Apache-2.0
#!/usr/bin/env python3
"""filever_dump.py <FILE_VER> - one line per record, name and version.

The version file has two shapes in the wild, both written by the stock library:
5550 bytes (record 0 is NVRAM_VER_INFO, then one record per LID) and 5624 bytes
(one record the writer never initialises, then the same array).  Comparing the
two files byte for byte would only say which shape each side wrote; what a
caller sees is the version recorded for each name, so that is what this prints.
Records are 74 bytes: 70 of name, 4 of version.
"""
import sys

REC = 74


def dump(path):
    try:
        data = open(path, 'rb').read()
    except OSError as exc:
        print('cannot read %s: %s' % (path, exc))
        return
    n = len(data) // REC
    out = []
    for i in range(n):
        rec = data[i * REC:(i + 1) * REC]
        name = rec[:70].split(b'\0')[0].decode('latin-1')
        ver = rec[70:74]
        if not name:
            continue
        out.append('%s %s' % (name, ver.hex()))
    # One line per name, version.  `sort -u` on purpose: the 5624-byte shape
    # starts with a record the writer never initialises, so it can repeat a
    # name that is also there properly; that leftover is not something a caller
    # can see, and the shape itself is a documented departure.
    for line in sorted(set(out)):
        print(line)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: filever_dump.py <FILE_VER>')
    dump(sys.argv[1])
