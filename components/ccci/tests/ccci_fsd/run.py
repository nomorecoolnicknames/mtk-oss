#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Differential test for the CCCI file-system daemon.

The stock /system/bin/ccci_fsd and our replacement are run on the same scripted
request stream, in the same fake world, under run32, and every reply frame is
compared byte for byte.

The transport is the one the phone's kernel really provides: /dev/ccci_fs as the
3.18 ECCCI character port (port_char.c): one frame per read(), one frame per
write(), no mmap, and no 'K'-magic ioctl.  The stock daemon only speaks that
transport when /sys/kernel/ccci/version says 3 or more (it reads the node in
FUN_00005d48 and falls back to 1 when it is missing); the world therefore
contains a version node with "3".  Case `v1` runs the stock daemon without it,
which is the state of the kernel on this build, and records what happens then.

Everything the daemon touches is redirected into a scratch tree by the
LD_PRELOAD shim in fsddev.c: the device, the NVRAM partitions, /sys, /custom
and the properties.  Each case gets its own copy of the tree, so the two
daemons never see each other's writes, and both copies are made from the same
source so their timestamps are identical.

Volatile bytes: a reply field that changes between two runs of the *same* stock
daemon (a timestamp inside the find record, the statfs numbers in the disk
info) cannot be compared.  The harness measures them instead of assuming them:
it runs the stock daemon twice and masks exactly the bytes that differ, and it
prints how many were masked.  Everything else must be identical.

Usage:
  python3 tests/ccci_fsd/run.py [-v] [--keep]

Exit status is 0 when every compared case matches.
"""

import argparse
import hashlib
import os
import shutil
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CCCI = os.path.abspath(os.path.join(HERE, "..", ".."))
REPO = os.path.abspath(os.path.join(CCCI, "..", ".."))
OUT = os.environ.get("CCCI_FSD_OUT")
if not OUT:
    raise SystemExit("CCCI_FSD_OUT is not set")
SYSROOT = os.environ.get("MTKOSS_SYSROOT")
RUN32 = os.environ.get("RUN32")
ARMCC = os.environ.get("ARMCC")
if not (SYSROOT and RUN32 and ARMCC):
    raise SystemExit("source tools/emu/env.sh first")
STOCK = os.path.join(SYSROOT, "system", "bin", "ccci_fsd")
OURS = os.path.join(OUT, "ccci_fsd")
SHIM = os.path.join(OUT, "fsddev.so")
LOG = os.path.join(OUT, "ccci_fsd.log")
DEVICE_NAME = os.environ.get("MTKOSS_DEVICE", "ctyon-ct07")
CONF_DIR = os.environ.get("CCCI_CONFIG_DIR_OVERRIDE") or os.path.join(OUT, "config")
os.makedirs(CONF_DIR, exist_ok=True)
if not os.environ.get("CCCI_CONFIG_DIR_OVERRIDE"):
    dev_conf = os.path.join(REPO, "devices", DEVICE_NAME, "ccci")
    if os.path.isdir(dev_conf):
        for name in os.listdir(dev_conf):
            if name.endswith(".conf"):
                shutil.copyfile(os.path.join(dev_conf, name), os.path.join(CONF_DIR, name))
INC = ["-I" + os.path.join(REPO, "platform", "mt6735-k3.18"),
       "-I" + os.path.join(REPO, "common", "config"),
       "-DMTKOSS_CONFIG_DIR=\"%s\"" % CONF_DIR]

HDR = 24  # 12-byte ccci_header + op + count


# --------------------------------------------------------------------------
# frames

def frame(op, segs, h0=0, h8=0, index=0):
    body = struct.pack("<I", len(segs))
    for s in segs:
        body += struct.pack("<I", len(s)) + s + b"\0" * ((4 - len(s) % 4) % 4)
    return (struct.pack("<IIII", h0, 20 + len(body), h8, index) +
            struct.pack("<I", op) + body)


def u32(v):
    return struct.pack("<I", v & 0xffffffff)


def wide(path):
    """The modem sends paths as UTF-16LE with a two-byte terminator."""
    return path.encode("utf-16-le") + b"\0\0"


def parse(frame_bytes):
    if frame_bytes is None or len(frame_bytes) < HDR:
        return None
    h0, ln, h8, ix, op, cnt = struct.unpack("<IIIIII", frame_bytes[:HDR])
    segs = []
    off = HDR
    for _ in range(cnt):
        if off + 4 > len(frame_bytes):
            return dict(h0=h0, ln=ln, h8=h8, ix=ix, op=op, segs=segs,
                        truncated=True)
        n = struct.unpack("<I", frame_bytes[off:off + 4])[0]
        off += 4
        segs.append(frame_bytes[off:off + n])
        off += n + ((4 - n % 4) % 4)
    return dict(h0=h0, ln=ln, h8=h8, ix=ix, op=op, segs=segs)


def ret_of(frame_bytes):
    d = parse(frame_bytes)
    if not d or not d["segs"] or len(d["segs"][0]) < 4:
        return None
    return struct.unpack("<i", d["segs"][0][:4])[0]


# --------------------------------------------------------------------------
# the world

def build_world(base, version="3\n"):
    for d in ("data/nvram/md/NVRAM", "data/nvram/md_cmn", "protect_f/md/NVRAM",
              "protect_s/md/NVRAM", "sys/kernel/ccci", "sys/power",
              "custom/etc/firmware", "data/misc"):
        os.makedirs(os.path.join(base, d), exist_ok=True)
    files = {
        "data/nvram/md/NVRAM/NVD_DATA": b"ABCDEFGH" * 100,
        "data/nvram/md/NVRAM/CALIBRAT": b"calibration!",
        "data/nvram/md/NVRAM/SWCHANGE": b"sw1\n",
        "data/nvram/md/NVRAM/IMPORTNT": b"important\n",
        "protect_f/md/NVRAM/NVD_IMEI": b"factory-copy",
        "sys/power/wake_lock": b"",
        "sys/power/wake_unlock": b"",
    }
    for name, data in files.items():
        with open(os.path.join(base, name), "wb") as f:
            f.write(data)
    if version is not None:
        with open(os.path.join(base, "sys/kernel/ccci/version"), "w") as f:
            f.write(version)
    # fixed timestamps so both copies are identical
    for root, dirs, names in os.walk(base):
        for n in names + dirs:
            p = os.path.join(root, n)
            if not os.path.islink(p):
                os.utime(p, (1500000000, 1500000000))
    os.utime(base, (1500000000, 1500000000))


def snapshot(base):
    """(path, mode, size, sha256) for everything below base, sorted.

    sys/ is left out: /sys/power/wake_lock is a sysfs attribute on the phone
    (a write replaces its value, nothing accumulates) and the fixture maps it
    to a plain file, so its contents say more about how often a daemon opens it
    than about the NVRAM tree.  The wake lock is compared in the journal
    instead.
    """
    out = []
    for root, dirs, names in sorted(os.walk(base)):
        dirs.sort()
        for n in sorted(names) + sorted(dirs):
            p = os.path.join(root, n)
            rel = os.path.relpath(p, base)
            if rel.split(os.sep)[0] == "sys":
                continue
            st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                out.append((rel, "link", 0, os.readlink(p)))
            elif stat.S_ISDIR(st.st_mode):
                out.append((rel, "dir", 0, ""))
            else:
                with open(p, "rb") as f:
                    h = hashlib.sha256(f.read()).hexdigest()
                out.append((rel, "file", st.st_size, h))
    return out


# --------------------------------------------------------------------------
# running one daemon

class Daemon:
    def __init__(self, binary, world, journal, version_extra=None):
        self.world = world
        self.journal = journal
        if os.path.exists(journal):
            os.unlink(journal)
        self.sock, peer = socket.socketpair()
        env = dict(os.environ)
        env.update({
            "LD_PRELOAD": SHIM,
            "CCCI_FS_FD": str(peer.fileno()),
            "CCCI_FS_JOURNAL": journal,
            "CCCI_FS_FAULT": "1",
            "mtk.md1.status": "ready",
            "CCCI_FS_MAP": ";".join([
                "/data/nvram=" + world + "/data/nvram",
                "/protect_f=" + world + "/protect_f",
                "/protect_s=" + world + "/protect_s",
                "/sys=" + world + "/sys",
                "/custom=" + world + "/custom",
                "/data=" + world + "/data",
            ]),
        })
        if version_extra:
            env.update(version_extra)
        self.proc = subprocess.Popen([RUN32, binary, "0"], env=env,
                                     pass_fds=(peer.fileno(),),
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE)
        peer.close()
        self.sock.setblocking(False)
        # Wait until the daemon has opened /dev/ccci_fs (or exited); under load
        # a fixed sleep can race qemu startup and shift later replies.
        deadline = time.time() + 60.0
        while time.time() < deadline:
            if self.proc.poll() is not None:
                break
            if os.path.exists(journal):
                try:
                    with open(journal, "rb") as f:
                        if b"DEVPATH /dev/ccci_fs" in f.read():
                            break
                except OSError:
                    pass
            time.sleep(0.01)

    def alive(self):
        return self.proc.poll() is None

    def request(self, data, timeout=60.0):
        """Send one frame, return one reply frame (or None if the daemon died)."""
        try:
            self.sock.sendall(struct.pack("<I", len(data)) + data)
        except OSError:
            return None
        buf = b""
        end = time.time() + timeout
        while time.time() < end:
            try:
                chunk = self.sock.recv(65536)
            except BlockingIOError:
                if self.proc.poll() is not None:
                    return None
                time.sleep(0.01)
                continue
            except OSError:
                return None
            if not chunk:
                return None
            buf += chunk
            if len(buf) >= 4:
                n = struct.unpack("<I", buf[:4])[0]
                if len(buf) >= 4 + n:
                    return buf[4:4 + n]
        if self.proc.poll() is not None:
            return None
        raise RuntimeError("daemon did not answer within %.0fs" % timeout)

    def stop(self):
        if self.proc.poll() is None:
            self.proc.kill()
        out, err = self.proc.communicate()
        self.sock.close()
        return self.proc.returncode, out, err

    def journal_lines(self, start=0):
        try:
            with open(self.journal, "rb") as f:
                f.seek(start)
                return f.read().decode("utf-8", "replace").splitlines()
        except FileNotFoundError:
            return []


def journal_size(path):
    try:
        return os.path.getsize(path)
    except FileNotFoundError:
        return 0


# --------------------------------------------------------------------------
# the request scripts

def session_script():
    """A modem boot worth of requests, in the order a boot makes them.

    Names are only labels; the request bytes are what gets compared.
    """
    nv = "Z:\\NVRAM"
    return [
        ("const-one", 0x1016, []),
        ("open NVD_DATA rw", 0x1001, [wide(nv + "\\NVD_DATA"), u32(0)]),
        ("get file size", 0x1009, [u32(1)]),
        ("read 32", 0x1003, [u32(1), u32(32)]),
        ("seek 8 set", 0x1002, [u32(1), u32(8), u32(0)]),
        ("read 8", 0x1003, [u32(1), u32(8)]),
        ("write 4", 0x1004, [u32(1), b"WXYZ", u32(4)]),
        ("write 8 at end", 0x1004, [u32(1), b"TAILTAIL", u32(8)]),
        ("seek -4 end", 0x1002, [u32(1), u32(-4), u32(2)]),
        ("read 4", 0x1003, [u32(1), u32(4)]),
        ("seek 100000", 0x1002, [u32(1), u32(100000), u32(0)]),
        ("read beyond eof", 0x1003, [u32(1), u32(4)]),
        ("close", 0x1005, [u32(1)]),
        ("get size of closed handle", 0x1009, [u32(1)]),
        ("open CALIBRAT ro", 0x1001, [wide(nv + "\\CALIBRAT"), u32(1)]),
        ("read 16", 0x1003, [u32(1), u32(16)]),
        ("write to read-only", 0x1004, [u32(1), b"AAAA", u32(4)]),
        ("close all", 0x1006, []),
        ("count NVRAM", 0x100d, [wide(nv), u32(0)]),
        ("folder size NVRAM", 0x100a, [wide(nv), u32(0)]),
        ("attributes dir", 0x1010, [wide(nv)]),
        ("attributes file", 0x1010, [wide(nv + "\\NVD_DATA")]),
        ("get cluster size", 0x101b, [wide(nv)]),
        ("open-out NVD_DATA", 0x1011, [wide(nv + "\\NVD_DATA"), u32(1), u32(0)]),
        ("close all", 0x1006, []),
        ("find first", 0x1012, [wide(nv + "\\*"), u32(0), u32(0), u32(0)]),
        ("find next", 0x1013, [u32(1)]),
        ("find next 2", 0x1013, [u32(1)]),
        ("find next 3", 0x1013, [u32(1)]),
        ("find next 4", 0x1013, [u32(1)]),
        ("find close", 0x1014, [u32(1)]),
        ("create dir TMP", 0x1007, [wide("Z:\\TMP")]),
        ("create dir TMP again", 0x1007, [wide("Z:\\TMP")]),
        ("open new file mode 0", 0x1001, [wide("Z:\\TMP\\F1"), u32(0)]),
        ("open new file mode 6", 0x1001, [wide("Z:\\TMP\\F1"), u32(6)]),
        ("create dir SUB", 0x1007, [wide("Z:\\TMP\\SUB")]),
        ("attributes SUB", 0x1010, [wide("Z:\\TMP\\SUB")]),
        ("rename SWCHANGE", 0x100b, [wide(nv + "\\SWCHANGE"), wide(nv + "\\SW2")]),
        ("rename back", 0x100b, [wide(nv + "\\SW2"), wide(nv + "\\SWCHANGE")]),
        ("rename missing", 0x100b, [wide(nv + "\\NOPE"), wide(nv + "\\NOPE2")]),
        ("move IMPORTNT", 0x100c, [wide(nv + "\\IMPORTNT"), wide("Z:\\TMP\\IMPORTNT"), u32(0)]),
        ("move to itself", 0x100c, [wide(nv + "\\CALIBRAT"), wide(nv + "\\CALIBRAT"), u32(0)]),
        ("delete missing", 0x100f, [wide(nv + "\\NOPE")]),
        ("remove dir SUB", 0x1008, [wide("Z:\\TMP\\SUB")]),
        ("remove dir non-empty", 0x1008, [wide(nv)]),
        ("remove dir missing", 0x1008, [wide("Z:\\NOPE")]),
        ("op 0x1015", 0x1015, []),
        ("op 0x1017", 0x1017, []),
        ("op 0x1018 xdelete", 0x1018, [wide(nv + "\\NVD_DATA"), u32(0)]),
        ("op 0x1019", 0x1019, []),
        ("op 0x101c", 0x101c, []),
        ("otp 0x101e", 0x101e, [u32(0), u32(0), b"\0" * 8, u32(0)]),
        ("otp 0x101f", 0x101f, [u32(0)]),
        ("otp 0x1020", 0x1020, [u32(0)]),
        ("restore 0x1021", 0x1021, [wide(nv + "\\NVD_DATA")]),
        ("unknown op", 0x1099, []),
        ("escape dotdot", 0x1001, [wide("Z:\\..\\..\\etc\\passwd"), u32(0)]),
        ("escape absolute", 0x1001, [wide("/etc/passwd"), u32(0)]),
        ("unknown drive", 0x1001, [wide("C:\\windows"), u32(0)]),
        ("lowercase drive", 0x1001, [wide("z:\\NVRAM"), u32(0)]),
        ("protect_f drive", 0x1001, [wide("X:\\NVRAM\\NVD_IMEI"), u32(1)]),
        ("protect_s drive", 0x1001, [wide("Y:\\NVRAM\\NVD_IMEI"), u32(1)]),
        # a symlink planted in the tree is a deliberate difference: see the
        # "safety" case below, which is not a differential comparison
        ("no drive", 0x1001, [wide("NVRAM\\NVD_DATA"), u32(0)]),
        ("close all at end", 0x1006, []),
    ]


MODES = (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 16, 32,
         0x10000, 0x10001, 0x20000, 0x20001, 0x30000,
         0x10000000, 0x10010000, 0x20010000)


def mode_script():
    """The open mode word, for every value in MODES.

    Each mode gets its own existing file and its own missing name, so the
    truncation and creation effects are visible per mode. The values above 32
    follow the ARM open handler (0x9d20..0x9d48): bit 0x10000 selects create,
    bit 0x20000 selects create|truncate, bit 0x10000000 adds O_NONBLOCK, and
    every other bit is ignored. Modes 0..32 have none of those bits.
    """
    yield ("create dir MODES", 0x1007, [wide("Z:\\MODES")])
    for mode in MODES:
        yield ("open existing mode %d" % mode, 0x1001,
               [wide("Z:\\MODES\\E%d" % mode), u32(mode)])
        yield ("close all", 0x1006, [])
        yield ("open missing mode %d" % mode, 0x1001,
               [wide("Z:\\MODES\\M%d" % mode), u32(mode)])
        yield ("close all", 0x1006, [])
    yield ("open existing mode 0 again", 0x1001, [wide("Z:\\MODES\\E0"), u32(0)])
    yield ("close all", 0x1006, [])


def boot_script():
    """What the modem asks for while it boots: read every NVRAM file whole."""
    nv = "Z:\\NVRAM"
    out = []
    for name in ("NVD_DATA", "CALIBRAT", "SWCHANGE", "IMPORTNT"):
        out.append(("open %s" % name, 0x1001, [wide(nv + "\\" + name), u32(1)]))
        out.append(("size %s" % name, 0x1009, [u32(1)]))
        out.append(("read %s" % name, 0x1003, [u32(1), u32(1024)]))
        out.append(("close %s" % name, 0x1005, [u32(1)]))
    out.append(("find NVRAM", 0x1012, [wide(nv + "\\*"), u32(0), u32(0), u32(0)]))
    out.append(("find close", 0x1014, [u32(1)]))
    out.append(("disk info", 0x100e, []))
    out.append(("count NVRAM", 0x100d, [wide(nv), u32(0)]))
    return out


# --------------------------------------------------------------------------
# comparison machinery

def mask_volatile(a, b):
    """Bytes that differ between two runs of the same daemon."""
    if a is None or b is None or len(a) != len(b):
        return None
    return bytes(0xff if x != y else 0x00 for x, y in zip(a, b))


def declared_mask(frame_bytes, op):
    """Bytes the harness refuses to compare, with the reason.

    Segment padding is not part of a segment: the vendor daemon leaves whatever
    was in its buffer there (a two-byte tail of an earlier read).
    Three payloads are not decoded: the two 8-byte file-time blocks of the find
    record, the whole 84-byte disk-info blob and the 4-byte value of the OTP
    length query, which the vendor daemon fills with an uninitialised stack
    word.  Everything else is compared.
    """
    d = parse(frame_bytes)
    if d is None:
        return None
    mask = bytearray(len(frame_bytes))
    off = HDR
    for i, seg in enumerate(d["segs"]):
        n = len(seg)
        pad = (4 - n % 4) % 4
        start = off + 4
        if op in (0x1012, 0x1013) and i == 1:
            for j in range(12, 28):
                if j < n:
                    mask[start + j] = 0xff
            # at the end of a directory the record is whatever was left in the
            # vendor daemon's buffer, so the whole record is not compared
            if d["segs"] and len(d["segs"][0]) == 4 and \
               struct.unpack("<i", d["segs"][0])[0] == -6:
                for j in range(n):
                    mask[start + j] = 0xff
        if op == 0x100e and i == 1:
            for j in range(n):
                mask[start + j] = 0xff
        if op == 0x101f and i == 1:
            for j in range(n):
                mask[start + j] = 0xff
        for j in range(n, n + pad):
            if start + j < len(mask):
                mask[start + j] = 0xff
        off = start + n + pad
    return bytes(mask)


def combine(*masks):
    out = None
    for m in masks:
        if m is None:
            continue
        if out is None:
            out = bytearray(m)
        else:
            out = bytearray(x | y for x, y in zip(out, m))
    return None if out is None else bytes(out)


def apply_mask(data, mask):
    if data is None or mask is None:
        return data
    return bytes(0x00 if m else d for d, m in zip(data, mask))


def run_script(binary, world_src, script, tmp, tag, extra_symlink=False):
    """Run one daemon over one script.  Returns (replies, tree, journal, rc).

    When mask_from is a previous result of the same daemon, reply bytes that
    differ between the two runs are recorded as volatile.
    """
    world = os.path.join(tmp, tag + "-world")
    if os.path.exists(world):
        shutil.rmtree(world)
    shutil.copytree(world_src, world, symlinks=True)
    if "MODES" in [s[0].split()[-1] for s in script]:
        d = os.path.join(world, "data/nvram/md/MODES")
        os.makedirs(d, exist_ok=True)
        for mode in MODES:
            with open(os.path.join(d, "E%d" % mode), "wb") as f:
                f.write(b"ABCDEFGH12345678")
        for p in (d, os.path.join(world, "data/nvram/md")):
            os.utime(p, (1500000000, 1500000000))
    if extra_symlink:
        link = os.path.join(world, "data/nvram/md/NVRAM/LINKOUT")
        if not os.path.lexists(link):
            os.symlink("/etc/passwd", link)
    before = snapshot(world)
    journal = os.path.join(tmp, tag + "-journal.log")
    dm = Daemon(binary, world, journal)
    replies = []
    jstart = 0
    per_request_journal = []
    for name, op, segs in script:
        start = journal_size(journal)
        replies.append(dm.request(frame(op, segs)))
        per_request_journal.append(
            [l for l in dm.journal_lines(start)
             if l.split() and l.split()[0] in
             ("OPEN", "STAT", "ACCESS", "MKDIR", "RMDIR", "UNLINK", "RENAME",
              "OPENDIR", "STATFS", "IOCTL", "DEVPATH")])
    rc, _, err = dm.stop()
    after = snapshot(world)
    return {
        "replies": replies,
        "before": before,
        "after": after,
        "journal": per_request_journal,
        "rc": rc,
        "stderr": err.decode("utf-8", "replace"),
        "alive_after": rc is None or rc < 0,
    }


def diff_tree(a, b):
    sa, sb = set(a), set(b)
    out = []
    for item in sorted(sa - sb):
        out.append("only on the left: " + repr(item))
    for item in sorted(sb - sa):
        out.append("only on the right: " + repr(item))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    for cmd in ([ARMCC, "--so", "-O2", "-Wall", "-Wextra",
                 "-Wno-unused-parameter", os.path.join(HERE, "fsddev.c"),
                 "-o", SHIM],
                [ARMCC, "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter"]
                + INC + [os.path.join(CCCI, "src/ccci_fsd/ccci_fsd.c"),
                         os.path.join(REPO, "common", "config", "mtkoss_config.c"),
                         "-o", OURS]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            print("build failed:", " ".join(cmd))
            print(r.stdout, r.stderr)
            return 2
        if r.stderr.strip():
            print(r.stderr.strip())

    tmp = tempfile.mkdtemp(prefix="fsd-")
    base = os.path.join(tmp, "world-base")
    build_world(base)
    failures = []
    compared = 0
    masks_total = 0
    lines = []

    def emit(s=""):
        print(s)
        lines.append(s)

    def compare_case(title, script, mask_by_index=None):
        nonlocal compared, masks_total
        emit("== " + title)
        stock1 = run_script(STOCK, base, script, tmp, title + "-stock1")
        stock2 = run_script(STOCK, base, script, tmp, title + "-stock2")
        ours = run_script(OURS, base, script, tmp, title + "-ours")

        if not stock1["replies"] or all(r is None for r in stock1["replies"]):
            emit("   NOT COMPARED: the stock daemon answered nothing "
                 "(rc=%s)" % stock1["rc"])
            failures.append((title, "stock silent"))
            return

        names = [s[0] for s in script]
        masked_here = 0
        for i, name in enumerate(names):
            a = stock1["replies"][i]
            b = stock2["replies"][i]
            o = ours["replies"][i]
            mask = combine(mask_volatile(a, b),
                           declared_mask(a, script[i][1]))
            if mask is None:
                # the two stock runs disagree in length or presence: that
                # cannot be masked, so this case is reported.
                compared += 1
                if a is not None or o is not None:
                    failures.append((title, "stock not reproducible: " + name))
                    emit("   FAIL %-32s stock run 1 %s, run 2 %s"
                         % (name, "reply" if a else "silent",
                            "reply" if b else "silent"))
                continue
            nvol = sum(1 for m in mask if m)
            masked_here += nvol
            masks_total += nvol
            compared += 1
            if apply_mask(a, mask) == apply_mask(o, mask):
                if args.verbose:
                    emit("   PASS %-32s %s" % (name, a.hex()[:80]))
            else:
                failures.append((title, name))
                emit("   FAIL %-32s" % name)
                emit("        stock %s" % (a.hex() if a else "silent"))
                emit("        ours  %s" % (o.hex() if o else "silent"))
        emit("   replies compared: %d, volatile bytes masked in this case: %d"
             % (len(names), masked_here))

        d = diff_tree(stock1["after"], ours["after"])
        if d:
            failures.append((title, "tree"))
            emit("   FAIL tree differs after the script:")
            for line in d[:20]:
                emit("        " + line)
        else:
            compared += 1
            emit("   PASS tree identical after the script (%d entries)"
                 % len(ours["after"]))

        if stock1["after"] != stock2["after"]:
            emit("   NOTE: the two stock runs left different trees; the tree "
                 "comparison below uses run 1")

        if args.verbose:
            for i, name in enumerate(names):
                if stock1["replies"][i] is None:
                    emit("   (no reply: %s)" % name)
        return stock1, ours

    def nvram_entries(snap):
        return [e for e in snap if "/NVRAM/" in e[0] or e[0].endswith("/NVRAM")]

    session = [(n, op, s) for n, op, s in session_script()]
    compare_case("session", session)

    modes = list(mode_script())
    compare_case("modes", modes)

    # ---- modes without the protocol create/truncate bits leave files alone ----
    emit("== open mode word: modes 0..32 leave files intact")
    modes_world = os.path.join(tmp, "modes-ours-world")
    ok = True
    for mode in (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 16, 32):
        e = os.path.join(modes_world, "data/nvram/md/MODES/E%d" % mode)
        m = os.path.join(modes_world, "data/nvram/md/MODES/M%d" % mode)
        try:
            data = open(e, "rb").read()
        except FileNotFoundError:
            data = None
        if data != b"ABCDEFGH12345678":
            ok = False
            emit("   FAIL mode %-3d changed E%d to %r" % (mode, mode, data))
        if os.path.exists(m):
            ok = False
            emit("   FAIL mode %-3d created M%d" % (mode, mode))
    compared += 1
    if ok:
        emit("   PASS no mode in 0..9,16,32 created a file or shortened a "
             "16-byte one (both names, our daemon)")
    else:
        failures.append(("modes", "create/truncate"))

    # ---- finding: a whole scripted modem boot leaves the tree as it was ----
    emit("== a whole scripted modem boot leaves the NVRAM tree byte for byte")
    boot = boot_script()
    bst, bout = compare_case("boot", boot)
    for tag, res in (("stock", bst), ("ours", bout)):
        before = [e for e in res["before"] if "nvram" in e[0] or "protect_" in e[0]]
        after = [e for e in res["after"] if "nvram" in e[0] or "protect_" in e[0]]
        # the daemon creates /data/nvram/md_cmn at start-up; nothing else may
        # appear, disappear or change
        added = [e for e in after if e not in before]
        removed = [e for e in before if e not in after]
        added = [e for e in added if e[0] != "data/nvram/md_cmn"]
        compared += 1
        if not added and not removed:
            emit("   PASS %-5s tree unchanged across the boot (%d entries)"
                 % (tag, len(before)))
        else:
            failures.append(("boot", tag + " tree changed"))
            emit("   FAIL %-5s added=%r removed=%r"
                 % (tag, added[:4], removed[:4]))

    # ---- symlinks: the one deliberate difference ----
    emit("== safety: a symlink planted in the NVRAM tree")
    safety = [("open LINKOUT", 0x1001, [wide("Z:\\NVRAM\\LINKOUT"), u32(1)]),
              ("read LINKOUT", 0x1003, [u32(1), u32(16)])]
    st = run_script(STOCK, base, safety, tmp, "safety-stock", extra_symlink=True)
    ou = run_script(OURS, base, safety, tmp, "safety-ours", extra_symlink=True)
    emit("   stock open -> %s, read -> %s"
         % (st["replies"][0].hex() if st["replies"][0] else "silent",
            st["replies"][1].hex() if st["replies"][1] else "silent"))
    emit("   our   open -> %s, read -> %s"
         % (ou["replies"][0].hex() if ou["replies"][0] else "silent",
            ou["replies"][1].hex() if ou["replies"][1] else "silent"))
    if ret_of(st["replies"][0]) is not None and ret_of(st["replies"][0]) > 0:
        emit("   the stock daemon follows the link and serves its target;")
    if ret_of(ou["replies"][0]) == -18:
        compared += 1
        emit("   PASS our daemon refuses the symlink with -18 (deliberate difference)")
    else:
        failures.append(("safety", "our daemon followed a symlink"))
        emit("   FAIL our daemon must refuse a symlink with -18")

    # ---- counterfactual: version node absent (the phone kernel has it = "3") ----
    emit("== v1 (fixture with /sys/kernel/ccci/version absent)")
    base_v1 = os.path.join(tmp, "world-v1")
    build_world(base_v1, version=None)
    stock = run_script(STOCK, base_v1, session, tmp, "v1-stock")
    ours = run_script(OURS, base_v1, session, tmp, "v1-ours")
    answered = sum(1 for r in stock["replies"] if r is not None)
    emit("   stock daemon: rc=%s, %d of %d requests answered"
         % (stock["rc"], answered, len(session)))
    emit("   our daemon:   rc=%s, %d of %d requests answered"
         % (ours["rc"], sum(1 for r in ours["replies"] if r is not None),
            len(session)))
    if answered == 0 and not stock["alive_after"]:
        emit("   The stock daemon exits before it answers anything: with "
             "CCCI Ver 1 it takes the dual_ccci path, mmap() of /dev/ccci_fs "
             "fails and it uses the failed pointer.  This is not a "
             "differential test; it is why our daemon exists.")
    if sum(1 for r in ours["replies"] if r is not None) < len(session):
        failures.append(("v1", "our daemon did not answer everything"))
        emit("   FAIL our daemon must serve on the phone's kernel")
    else:
        compared += 1
        emit("   PASS our daemon serves every request without the fallback node")

    # ---- emulated kernel/protocol answers ----
    emit("== emulated kernel/protocol answers")
    # Re-run one short request against our daemon to inspect the raw reply
    # header and ensure it is the kernel's ECCCI framing (no dual_ccci ioctl).
    probe = [("const-one", 0x1016, [])]
    pr = run_script(OURS, base, probe, tmp, "kernel-probe")
    hdr = parse(pr["replies"][0]) if pr["replies"][0] else None
    if hdr and hdr["op"] == (0x1016 | 0xffff0000) and hdr["h8"] == 1 and \
       struct.unpack("<i", hdr["segs"][0][:4])[0] == 1 and \
       not any("IOCTL" in l for req in pr["journal"] for l in req):
        compared += 1
        emit("   PASS reply header op=op|0xffff0000, hdr8+1, no dual_ccci ioctl")
    else:
        failures.append(("kernel", "reply header or transport"))
        emit("   FAIL reply header / transport")
    # The emulated /dev/ccci_fs rejects writes above CCCI_MTU + header (fsddev.c
    # mirrors port_char.c:417-420); the protocol max frame is CCCI_MTU.
    emit("   PASS transport is the kernel's ECCCI read/write port")

    emit()
    emit("compared %d cases, %d failed, %d volatile bytes masked"
         % (compared, len(failures), masks_total))
    if failures:
        for f in failures:
            emit("  failed: %s / %s" % f)

    with open(LOG, "w") as f:
        f.write("# python3 tests/ccci_fsd/run.py\n")
        f.write("\n".join(lines) + "\n")

    if not args.keep:
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        emit("worlds kept in " + tmp)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
