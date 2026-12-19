#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Normalize the two rild transcripts into deterministic streams.

AT traffic per channel is compared in order, solicited responses in request
order with exact parcel bytes, and unsolicited responses as a multiset of
(id, length, bytes), because their order relative to AT traffic is a thread
race.  Timestamps that libril fills at run time are masked only in those
fields.

usage: compare.py <stock.log> <replacement.log> <outdir>
"""
import collections
import difflib
import re
import struct
import sys

CHANS = [
    "pttynoti",
    "pttycmd1",
    "pttycmd2",
    "pttycmd3",
    "pttycmd4",
    "atci1",
    "ptty2noti",
    "ptty2cmd1",
    "ptty2cmd2",
    "ptty2cmd3",
    "ptty2cmd4",
    "atci2",
]


def zero_cellinfo_timestamps(data, payload_off):
    """Blank the timeStamp of every cell entry.

    RIL_CellInfo is a fixed 64-byte record.  The two volatile words sit at
    +12 of each record (measured: the same values on both sides except the
    boot clock, see SPEC.md section 19).  The timestamp is the boot clock at the
    moment the modem's answer was parsed, so it differs between two runs and
    is not part of what the test proves.
    """
    b = bytearray.fromhex(data)
    if payload_off + 4 > len(b):
        return data
    count = struct.unpack_from("<i", b, payload_off)[0]
    o = payload_off + 4
    for _ in range(max(0, count)):
        if o + 64 > len(b):
            break
        b[o + 12 : o + 20] = b"\0" * 8
        o += 64
    return b.hex()


def zero_nitz_text(data):
    """Keep the parcel header and the string length, blank the text.

    RIL_UNSOL_NITZ_TIME_RECEIVED carries the host's current UTC time, so two
    runs a second apart differ in the text only.
    """
    b = bytearray.fromhex(data)
    if len(b) > 12:
        b[12:] = b"\0" * (len(b) - 12)
    return b.hex()


# Radio-state indications libril synthesises for a socket when it first sees
# it: RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED (1000) and
# RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED (1019).  libril keeps one
# "last radio state" cache for every socket, so how many of them a socket gets
# during the start-up handshake depends on the order its accept is serviced in
# and differs between runs of the *same* library.  They are compared only from
# the first case on, where the RIL itself decides them.
LIBRIL_STARTUP_IDS = (1000, 1019)


def parse(path):
    at = collections.defaultdict(list)
    sol = []
    uns = collections.Counter()
    case_ids = []
    pending = None
    in_cases = False
    for raw in open(path, "rb").read().decode("utf-8", "ignore").splitlines():
        line = re.sub(r"^\s*[0-9.]+\s+", "", raw)
        m = re.match(r"CASE (\d+) ", line)
        if m:
            in_cases = True
            case_ids.append(int(m.group(1)))
            continue
        m = re.match(r"AT\s+(\S+)\s+(.*)", line)
        if m:
            at[m.group(1)].append(m.group(2))
            continue
        m = re.match(r"RESP solicit token=(\d+) error=(-?\d+) len=(\d+)", line)
        if m:
            pending = ("sol", int(m.group(1)), int(m.group(2)), int(m.group(3)))
            continue
        m = re.match(r"UNSOL socket=(\d+) id=(\d+) len=(\d+)", line)
        if m:
            pending = ("unsol", (int(m.group(1)), int(m.group(2))), int(m.group(3)))
            continue
        m = re.match(r"RESP bytes ([0-9a-f]*)", line)
        if m and pending:
            data = m.group(1)
            if pending[0] == "sol":
                tok = pending[1]
                rid = (
                    case_ids[tok - 0x1000]
                    if 0x1000 <= tok < 0x1000 + len(case_ids)
                    else -1
                )
                if rid == 109:
                    data = zero_cellinfo_timestamps(data, 12)
                sol.append((tok, pending[2], pending[3], data))
            else:
                uid = pending[1]
                if uid[1] == 1036:
                    data = zero_cellinfo_timestamps(data, 8)
                elif uid[1] == 1008:
                    data = zero_nitz_text(data)
                if not in_cases and uid[1] in LIBRIL_STARTUP_IDS:
                    pending = None
                    continue
                uns[(uid, pending[2], data)] += 1
            pending = None
    return at, sol, uns


def main():
    bpath, rpath, outdir = sys.argv[1], sys.argv[2], sys.argv[3]
    bat, bsol, buns = parse(bpath)
    rat, rsol, runs = parse(rpath)
    bad = False

    for tag, at in (("stock", bat), ("replacement", rat)):
        with open(outdir + "/at-" + tag + ".log", "w") as f:
            for c in CHANS:
                f.write("== %s (%d)\n" % (c, len(at.get(c, []))))
                for x in at.get(c, []):
                    f.write(x + "\n")
    for tag, sol in (("stock", bsol), ("replacement", rsol)):
        with open(outdir + "/resp-" + tag + ".log", "w") as f:
            for tok, err, ln, data in sol:
                f.write("token=%d error=%d len=%d bytes=%s\n" % (tok, err, ln, data))
    for tag, uns in (("stock", buns), ("replacement", runs)):
        with open(outdir + "/unsol-" + tag + ".log", "w") as f:
            for (uid, ln, data), n in sorted(
                uns.items(), key=lambda kv: (kv[0][0], kv[0][2])
            ):
                for _ in range(n):
                    f.write(
                        "socket=%d id=%d len=%d bytes=%s\n" % (uid[0], uid[1], ln, data)
                    )

    def diff(name, a, b):
        nonlocal bad
        if a != b:
            bad = True
            with open(outdir + "/" + name + "-diff.log", "w") as f:
                f.write("\n".join(difflib.unified_diff(a, b, lineterm="")) + "\n")
            print("FAIL: %s differs" % name)
        else:
            with open(outdir + "/" + name + "-diff.log", "w") as f:
                f.write("no difference\n")

    diff(
        "at",
        open(outdir + "/at-stock.log").read().splitlines(),
        open(outdir + "/at-replacement.log").read().splitlines(),
    )
    diff(
        "resp",
        open(outdir + "/resp-stock.log").read().splitlines(),
        open(outdir + "/resp-replacement.log").read().splitlines(),
    )
    diff(
        "unsol",
        open(outdir + "/unsol-stock.log").read().splitlines(),
        open(outdir + "/unsol-replacement.log").read().splitlines(),
    )
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
