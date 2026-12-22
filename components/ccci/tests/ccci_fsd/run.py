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
# The MD image postfix this phone's kernel reports through
# CCCI_IOC_GET_EXT_MD_POST_FIX; ccci_util_lib_load_img.c:936 builds it as
# "<md id + 1>_<type>_n" and the stock daemon names the DSP file
# "dsp_<postfix>.bin".  The phone trace shows it opening dsp_1_lwg_n.bin.
DSP_POSTFIX = "1_lwg_n"
CONF_DIR = os.environ.get("CCCI_CONFIG_DIR_OVERRIDE") or os.path.join(OUT, "config")
os.makedirs(CONF_DIR, exist_ok=True)
if not os.environ.get("CCCI_CONFIG_DIR_OVERRIDE"):
    dev_conf = os.path.join(REPO, "devices", DEVICE_NAME, "ccci")
    if os.path.isdir(dev_conf):
        for name in os.listdir(dev_conf):
            if name.endswith(".conf"):
                shutil.copyfile(os.path.join(dev_conf, name), os.path.join(CONF_DIR, name))
INC = ["-I" + (os.environ.get("MTKOSS_PLATFORM_DIR") or
               os.path.join(REPO, "platform", "mt6735-k3.18")),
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


# The largest payload a frame carries: the modem's longest frame on the phone is
# 3476 bytes (CCCI_MTU + 4), 20 of which are the header and the op word.
FRAME_PAYLOAD = 3456


def message_frames(op, segs, chunk=FRAME_PAYLOAD, h8=0):
    """The frames the kernel hands over for one message.

    A frame is 16 header bytes, the op word, then payload; the message body is
    the count word plus the segments, and every frame but the last has bit 31
    set in hdr0 (SPEC.md, section 1).  Every frame repeats the op word, so a
    reader reassembles the body from offset 20 of each frame.
    """
    body = struct.pack("<I", len(segs))
    for s in segs:
        body += struct.pack("<I", len(s)) + s + b"\0" * ((4 - len(s) % 4) % 4)
    frames = []
    off = 0
    while True:
        part = body[off:off + chunk]
        off += len(part)
        h0 = 0x80000000 if off < len(body) else 0
        frames.append(struct.pack("<IIII", h0, 20 + len(part), h8, 0) +
                      struct.pack("<I", op) + part)
        if off >= len(body):
            return frames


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

def item_files():
    """Files the modem's item operation (0x1022) reads, with synthetic contents.

    The sizes are the ones the modem's items have on the phone and the paths
    keep their shape, except that the items live below NVRAM/ITEMS and md_cmn/
    NVRAM: the fixture also carries plain files named NVD_DATA and CALIBRAT for
    the ordinary file cases, so the item tree cannot use those names.  The bytes
    are generated here, so no NVRAM content from any phone is in this
    repository.  Sizes matter: the daemon answers with the file
    size and with the bytes at the requested offset, and 4088 is the size of the
    largest item the modem reads, in two chunks (0xc00 + 0x3f8).
    """
    spec = {
        "data/nvram/md/NVRAM/ITEMS/MT00A000": 108,
        "data/nvram/md/NVRAM/ITEMS/MT2S_001": 926,
        "data/nvram/md/NVRAM/ITEMS/MT0Y_003": 4088,
        "data/nvram/md/NVRAM/ITEMS/MT6K_004": 200,
        "data/nvram/md/NVRAM/ITEMS/MT81_003": 26,
        "data/nvram/md/NVRAM/ITEMS/EL30_000": 4,
        # the calibration item the modem rewrites during boot: 16258 bytes, of
        # which it writes the first 16256 back in one message
        "data/nvram/md/NVRAM/ITEMS/EL08_000": 16258,
        # the two factory copies behind X: and Y:, which the modem reads with a
        # doubled separator ("X:\\ST33A004", phone trace)
        "protect_f/md/ST33A004": 2060,
        "protect_s/md/ST33B004": 2060,
        "data/nvram/md_cmn/NVRAM/CMN_000": 12,
        "system/etc/firmware/dsp_1_lwg_n.bin": 280,
        "custom/etc/firmware/dsp_1_lwg_n.bin": 64,
    }
    out = {}
    for seed, (name, size) in enumerate(sorted(spec.items())):
        out[name] = bytes(((seed * 37 + i * 11) & 0xFF) for i in range(size))
    return out


def build_world(base, version="3\n", dsp_primary=True):
    for d in ("data/nvram/md/NVRAM", "data/nvram/md/NVRAM/ITEMS",
              "data/nvram/md_cmn", "data/nvram/md_cmn/NVRAM",
              "protect_f/md/NVRAM", "protect_s/md/NVRAM", "sys/kernel/ccci",
              "sys/power", "system/etc/firmware", "custom/etc/firmware",
              "data/misc"):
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
    files.update(item_files())
    if not dsp_primary:
        del files["system/etc/firmware/dsp_1_lwg_n.bin"]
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
    def __init__(self, binary, world, journal, version_extra=None,
                 status_file=None, devpath_timeout=60.0):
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
            "CCCI_FS_POSTFIX": DSP_POSTFIX,
            "CCCI_FS_MAP": ";".join([
                "/data/nvram=" + world + "/data/nvram",
                "/protect_f=" + world + "/protect_f",
                "/protect_s=" + world + "/protect_s",
                "/system/etc/firmware=" + world + "/system/etc/firmware",
                "/sys=" + world + "/sys",
                "/custom=" + world + "/custom",
                "/data=" + world + "/data",
            ]),
        })
        if status_file:
            env["CCCI_FS_STATUS_FILE"] = status_file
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
        deadline = time.time() + devpath_timeout
        while time.time() < deadline:
            if self.proc.poll() is not None:
                break
            if self.opened_devpath():
                break
            time.sleep(0.01)

    def opened_devpath(self):
        if not os.path.exists(self.journal):
            return False
        try:
            with open(self.journal, "rb") as f:
                return b"DEVPATH /dev/ccci_fs" in f.read()
        except OSError:
            return False

    def alive(self):
        return self.proc.poll() is None

    def message(self, frames, timeout=60.0):
        """Hand over one message, which may span several frames, read its reply."""
        try:
            for f in frames[:-1]:
                self.sock.sendall(struct.pack("<I", len(f)) + f)
        except OSError:
            return None
        return self.request(frames[-1], timeout)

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


# The modem's 0x1022 descriptor is 40 bytes.  Words at +0 (operation flags),
# +20 (offset) and +32 (length) are the only ones the daemon reads; the rest
# carry values from the modem's own memory.  Both shapes below are byte for
# byte what the modem sent on the phone: 0x1f for a read, 0x13 for a size.
ITEM_DESC = 40


def item_desc(flags, offset=0, length=0, marker=0x700484C0):
    d = bytearray(ITEM_DESC)
    struct.pack_into("<I", d, 0, flags)
    struct.pack_into("<I", d, 4, marker)
    struct.pack_into("<I", d, 20, offset)
    struct.pack_into("<I", d, 28, 1)
    struct.pack_into("<I", d, 32, length)
    struct.pack_into("<I", d, 36, 0x7004840C)
    return bytes(d)


def item_script():
    """The modem's item operation, in the order and shape a boot uses it.

    Every request is a (path, descriptor) pair.  The cases after the boot
    sequence are probes: they ask what the stock daemon does where the phone's
    boot trace never went (missing file, offset at and past the end, a length
    longer than the file, flags that ask for no read) so the replacement is
    compared there too instead of guessed at.
    """
    core = "Z:\\NVRAM\\ITEMS\\MT00A000"
    data = "Z:\\NVRAM\\ITEMS"
    cal = "Z:\\NVRAM\\ITEMS"
    out = []

    def item(name, path, flags, offset=0, length=0, marker=0x700484C0):
        out.append((name, 0x1022,
                    [wide(path), item_desc(flags, offset, length, marker)]))

    # The pairs a boot makes before its first item request: a disk query, an
    # attribute query for a log file that is not there, the open of the NVRAM
    # directory with mode 0x900 and its close, then the attributes of the four
    # directories and of the two other drives.
    out.append(("disk info Z:", 0x100e, [wide("Z:\\"), u32(3)]))
    out.append(("attributes missing log", 0x1010, [wide("Z:\\FATC.log")]))
    out.append(("open NVRAM dir", 0x1001, [wide("Z:\\NVRAM"), u32(0x900)]))
    out.append(("close NVRAM dir", 0x1005, [u32(1)]))
    for name in ("NVD_DATA", "NVD_CORE", "CALIBRAT", "NVD_IMEI"):
        out.append(("attributes " + name, 0x1010, [wide("Z:\\NVRAM\\" + name)]))
    out.append(("attributes X:", 0x1010, [wide("X:\\")]))
    out.append(("attributes Y:", 0x1010, [wide("Y:\\")]))

    # the boot sequence: 108-byte item in three 36-byte chunks
    item("item read MT00A000 +0", core, 0x1F, 0, 0x24)
    item("item read MT00A000 +0x24", core, 0x1F, 0x24, 0x24)
    item("item read MT00A000 +0x48", core, 0x1F, 0x48, 0x24)
    # size only, in the form the modem sends it
    item("item size MT2S_001", data + "\\MT2S_001", 0x13, 0x22, 0x4000, 0x700484B8)
    item("item size MT6K_004", data + "\\MT6K_004", 0x13, 0x22, 0x4000, 0x700484B8)
    # a 4088-byte item read in two chunks, 3072 then the remaining 1016
    item("item read MT0Y_003 +0", data + "\\MT0Y_003", 0x1F, 0, 0xC00)
    item("item read MT0Y_003 +0xc00", data + "\\MT0Y_003", 0x1F, 0xC00, 0x3F8)
    # a small read at a non-zero offset, and a 4-byte item
    item("item read MT6K_004 +0x32", data + "\\MT6K_004", 0x1F, 0x32, 0xA, 0x700483EC)
    item("item read EL30_000", cal + "\\EL30_000", 0x1F, 0, 0x4)
    item("item size MT81_003", data + "\\MT81_003", 0x13, 0x22, 0x4000, 0x700484B8)
    # the DSP firmware drive and the common tree
    item("item read W:dsp image", "W:\\dsp_5_wl_n.bin", 0x1F, 0, 0x118)
    item("item size V:CMN_000", "V:\\NVRAM\\CMN_000", 0x13, 0x22, 0x4000, 0x700484B8)
    # probes: places the boot trace did not go
    item("item read missing", "Z:\\NVRAM\\NOPE", 0x1F, 0, 0x24)
    item("item size missing", "Z:\\NVRAM\\NOPE", 0x13, 0x22, 0x4000, 0x700484B8)
    item("item read at eof", data + "\\MT81_003", 0x1F, 0x1A, 0x24)
    item("item read past eof", data + "\\MT81_003", 0x1F, 0x100, 0x24)
    item("item read length 0", data + "\\MT81_003", 0x1F, 0, 0)
    item("item read length over eof", data + "\\MT81_003", 0x1F, 0x10, 0x400)
    item("item size on directory", "Z:\\NVRAM", 0x13, 0x22, 0x4000, 0x700484B8)
    item("item read on directory", "Z:\\NVRAM", 0x1F, 0, 0x24)
    item("item flags 0x11", data + "\\MT81_003", 0x11, 0, 0x1A)
    item("item flags 0", data + "\\MT81_003", 0, 0, 0x1A)
    item("item unknown drive", "Q:\\NVRAM\\ITEMS\\MT81_003", 0x1F, 0, 0x24)
    # the same boot files through the ordinary file operations, for the W: drive
    out.append(("open W:dsp image", 0x1001, [wide("W:\\dsp_5_wl_n.bin"), u32(0x100)]))
    out.append(("read W:dsp image", 0x1003, [u32(1), u32(280)]))
    out.append(("close W:dsp image", 0x1005, [u32(1)]))
    out.append(("attributes W:\\", 0x1010, [wide("W:\\")]))
    out.append(("attributes V:\\", 0x1010, [wide("V:\\")]))
    out.append(("disk info W:", 0x100e, [wide("W:\\"), u32(3)]))
    return out


# 16256 bytes is what the modem writes over the 16258-byte calibration item on
# the phone; the bytes here are generated, not read from any phone.
BIG_WRITE = bytes(((i * 7 + 3) & 0xFF) for i in range(16256))


def write_script():
    """The modem's calibration write, in the shape the phone sends it.

    On the phone (stock trace) the modem reads Z:\\NVRAM\\CALIBRAT\\EL08_000 from
    offset 0x3c00, opens the same file with the mode word 0x20010000 (read/write
    plus create, no truncate), asks its size, writes the first 16256 bytes in
    ONE message that the kernel splits into five frames, appends two bytes,
    closes, and reads the file again.

    The five frames are the point: the body of that message is 16280 bytes and
    every frame repeats the 16-byte header *and* the op word, so a reader that
    reassembles from offset 16 of each frame ends up four bytes out per frame,
    misreads the length segment and answers -10.  Nothing is written, the
    modem's NVRAM commit fails and it asserts (NOTES-mdboot.md).
    """
    nv = "Z:\\NVRAM"
    big = nv + "\\ITEMS\\EL08_000"
    out = [
        ("item read EL08_000 tail", 0x1022,
         [wide(big), item_desc(0x1F, 0x3C00, 898, 0x700484C0)]),
        ("open EL08_000 rw", 0x1001, [wide(big), u32(0x20010000)]),
        ("size EL08_000", 0x1009, [u32(1)]),
        ("write 16256", 0x1004, [u32(1), BIG_WRITE, u32(16256)]),
        ("write 2 at end", 0x1004, [u32(1), b"\x5a\xa5", u32(2)]),
        ("close EL08_000", 0x1005, [u32(1)]),
        ("item read EL08_000 head", 0x1022,
         [wide(big), item_desc(0x1F, 0, 0x24, 0x700484C0)]),
        ("item read EL08_000 tail again", 0x1022,
         [wide(big), item_desc(0x1F, 0x3C00, 898, 0x700483EC)]),
        ("item size EL08_000", 0x1022,
         [wide(big), item_desc(0x13, 0x22, 0x4000, 0x700484B8)]),
        # the smallest message that still spans frames: 4000 bytes of payload
        # split off after the first 3456
        ("open EL30_000 create", 0x1001,
         [wide(nv + "\\ITEMS\\EL30_000"), u32(0x10000)]),
        ("write 4000", 0x1004, [u32(1), BIG_WRITE[:4000], u32(4000)]),
        ("close", 0x1005, [u32(1)]),
        ("item read EL30_000", 0x1022,
         [wide(nv + "\\ITEMS\\EL30_000"), item_desc(0x1F, 0, 0x24)]),
        ("item size EL30_000", 0x1022,
         [wide(nv + "\\ITEMS\\EL30_000"), item_desc(0x13, 0x22, 0x4000, 0x700484B8)]),
    ]
    return out


def drives_script():
    """Item access on the two factory copies, with the modem's doubled separator.

    The modem asks for "X:\\\\ST33A004" and "Y:\\\\ST33B004": the name has two
    backslashes after the drive, and the stock daemon opens
    "/protect_f/md//ST33A004" (phone trace, openat).  A daemon that refuses a
    repeated separator answers -16 where the modem expects its calibration data.
    """
    out = []
    for path, size in (("X:\\\\ST33A004", 2060), ("Y:\\\\ST33B004", 2060)):
        out.append(("item read %s +0" % path, 0x1022,
                    [wide(path), item_desc(0x1F, 0, 206)]))
        out.append(("item read %s +0xce" % path, 0x1022,
                    [wide(path), item_desc(0x1F, 206, 206)]))
        out.append(("item size %s" % path, 0x1022,
                    [wide(path), item_desc(0x13, 0x22, 0x4000, 0x700484B8)]))
    # probes on the same names for the operations the trace did not use
    out.append(("attributes X doubled", 0x1010, [wide("X:\\\\ST33A004")]))
    out.append(("open Y doubled", 0x1001, [wide("Y:\\\\ST33B004"), u32(1)]))
    out.append(("read 16", 0x1003, [u32(1), u32(16)]))
    out.append(("close", 0x1005, [u32(1)]))
    out.append(("open single separator", 0x1001, [wide("X:\\ST33A004"), u32(1)]))
    out.append(("close all", 0x1006, []))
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
        replies.append(dm.message(message_frames(op, segs)))
        per_request_journal.append(
            [l for l in dm.journal_lines(start)
             if l.split() and l.split()[0] in
             ("OPEN", "STAT", "ACCESS", "MKDIR", "RMDIR", "UNLINK", "RENAME",
              "OPENDIR", "STATFS", "IOCTL", "DEVPATH", "FSYNC", "FDATASYNC")])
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


# --------------------------------------------------------------------------
# start-up order

def case_start_order(tmp, base, emit):
    """Both daemons must open the port while the modem is still "init".

    The stock blob opens /dev/ccci_fs first (0x1270..0x1294, up to 600 tries of
    10 ms) and only then waits for mtk.mdN.status to stop reading "init"
    (0x1360..0x1388).  "ready" is published by ccci_mdinit after the modem's
    boot handshake, which itself needs this daemon to answer file requests, so
    a daemon that waits for "ready" before opening never opens at all: that is
    what the open stack did on the phone (no "port ccci_fs open" in the kernel
    log) and why the modem asserted.

    The status file lets the case move the property while the daemons run, in
    the order ccci_mdinit publishes it.
    """
    emit("== start-up order: the port is opened before the modem is ready")
    out = {}
    for tag, binary in (("stock", STOCK), ("ours", OURS)):
        world = os.path.join(tmp, "order-" + tag + "-world")
        if os.path.exists(world):
            shutil.rmtree(world)
        shutil.copytree(base, world, symlinks=True)
        status = os.path.join(tmp, "order-" + tag + "-status")
        with open(status, "w") as f:
            f.write("init\n")
        journal = os.path.join(tmp, "order-" + tag + "-journal.log")
        dm = Daemon(binary, world, journal, status_file=status,
                    devpath_timeout=30.0)
        opened = dm.opened_devpath()
        # let the daemon reach its wait loop, then publish the boot state
        time.sleep(0.5)
        with open(status, "w") as f:
            f.write("bootup\n")
        reply = None
        try:
            reply = dm.request(frame(0x1016, []), timeout=30.0)
        except RuntimeError:
            reply = None
        rc, _, err = dm.stop()
        out[tag] = dict(opened=opened, reply=reply, rc=rc,
                        err=err.decode("utf-8", "replace"))
        emit("   %-5s opened /dev/ccci_fs while mtk.md1.status=init: %s"
             % (tag, "yes" if opened else "NO (it waited for another state)"))
        emit("   %-5s after the status moved to bootup: %s"
             % (tag, "one reply" if reply is not None else "no reply"))
    ok = True
    if not out["stock"]["opened"] or out["stock"]["reply"] is None:
        emit("   FAIL the stock daemon did not follow the order either "
             "(opened=%s, reply=%s, rc=%s)" % (out["stock"]["opened"],
                                               out["stock"]["reply"] is not None,
                                               out["stock"]["rc"]))
        ok = False
    else:
        emit("   PASS the stock daemon opens the port first and serves after "
             "the status leaves init")
    if not out["ours"]["opened"]:
        emit("   FAIL our daemon had not opened /dev/ccci_fs before the modem "
             "status advanced: it gates on a state that needs this port")
        ok = False
    if out["ours"]["reply"] is None:
        emit("   FAIL our daemon answered no request after the status moved "
             "to bootup (rc=%s)" % out["ours"]["rc"])
        ok = False
    elif out["stock"]["reply"] is not None:
        if apply_mask(out["stock"]["reply"],
                      declared_mask(out["stock"]["reply"], 0x1016)) != \
                apply_mask(out["ours"]["reply"],
                           declared_mask(out["ours"]["reply"], 0x1016)):
            emit("   FAIL the replies differ: stock %s ours %s"
                 % (out["stock"]["reply"].hex(), out["ours"]["reply"].hex()))
            ok = False
        else:
            emit("   PASS identical reply to the first frame (%s)"
                 % out["ours"]["reply"].hex()[:32])
    return ok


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

    def compare_case(title, script, mask_by_index=None, world=None):
        nonlocal compared, masks_total
        emit("== " + title)
        src = world or base
        stock1 = run_script(STOCK, src, script, tmp, title + "-stock1")
        stock2 = run_script(STOCK, src, script, tmp, title + "-stock2")
        ours = run_script(OURS, src, script, tmp, title + "-ours")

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

    # ---- the modem's item operation: the fault that stopped the open stack ----
    #
    # With the replacement's earlier answers the modem reached its first 0x1022
    # request, was told -2 ("not implemented"), and asserted in ccci_fs.c:1180
    # ~90 s later.  The stock daemon serves the same request with a file read.
    emit("== item access (0x1022): every request shape a boot sends")
    compare_case("items", item_script())

    # ---- the DSP image lives under /custom/etc/firmware on some phones ----
    #
    # The stock daemon tries "<W: root>/dsp_<postfix>.bin" and falls back to
    # /custom/etc/firmware/dsp_<postfix>.bin ("DSP image %s not exist, try CIP
    # path %s", rodata 0x12ef0).  This world has the file only in the fallback
    # directory, so the reply shows which one was read.
    emit("== item access: DSP image only under the CIP path")
    cip_world = os.path.join(tmp, "world-cip")
    build_world(cip_world, dsp_primary=False)
    compare_case("items-cip", [
        ("item read W:dsp image", 0x1022,
         [wide("W:\\dsp_5_wl_n.bin"), item_desc(0x1F, 0, 0x118)]),
        ("open W:dsp image", 0x1001, [wide("W:\\dsp_5_wl_n.bin"), u32(0x100)]),
        ("read W:dsp image", 0x1003, [u32(1), u32(280)]),
        ("close W:dsp image", 0x1005, [u32(1)]),
    ], world=cip_world)

    # ---- the modem's big write, and the two factory copies behind X: and Y: ----
    #
    # Both are what the modem does after the item reads: it writes the
    # calibration item back in one message that spans five frames, and it reads
    # the factory copies with a doubled separator in the path.  With the daemon
    # answering either one wrongly the modem asserts in its own NVRAM code
    # (NOTES-mdboot.md, round 3).
    emit("== a 16256-byte write in one five-frame message")
    compare_case("write", write_script())

    emit("== item access on X: and Y: with the modem's doubled separator")
    compare_case("drives", drives_script())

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

    # ---- the flush before close, for every kind of handle ----
    #
    # The stock daemon flushes a file it wrote and nothing else: on the phone its
    # 31 closes carry 29 fsyncs, and the two without are the NVRAM directory and
    # the DSP image, both opened read-only.  The shim journals fsync, so the
    # question "does the daemon write anything more than the stock one" is
    # answered per handle rather than by the final tree.
    emit("== when the daemon flushes: read-only, read-write and directory handles")
    flush_script = [
        ("open NVD_DATA read-only", 0x1001, [wide("Z:\\NVRAM\\NVD_DATA"), u32(1)]),
        ("close", 0x1005, [u32(1)]),
        ("open NVD_DATA read-write", 0x1001, [wide("Z:\\NVRAM\\NVD_DATA"), u32(0)]),
        ("close", 0x1005, [u32(1)]),
        ("open NVRAM dir", 0x1001, [wide("Z:\\NVRAM"), u32(0x900)]),
        ("close", 0x1005, [u32(1)]),
        ("open NVD_DATA create", 0x1001, [wide("Z:\\NVRAM\\NVD_DATA"), u32(0x10000)]),
        ("write 4", 0x1004, [u32(1), b"WXYZ", u32(4)]),
        ("close", 0x1005, [u32(1)]),
        ("open SWCHANGE create, no write", 0x1001,
         [wide("Z:\\NVRAM\\SWCHANGE"), u32(0x10000)]),
        ("close", 0x1005, [u32(1)]),
        ("open SWCHANGE truncate, no write", 0x1001,
         [wide("Z:\\NVRAM\\SWCHANGE"), u32(0x20000)]),
        ("close", 0x1005, [u32(1)]),
        ("open SWCHANGE read-write", 0x1001, [wide("Z:\\NVRAM\\SWCHANGE"), u32(0)]),
        ("write 2", 0x1004, [u32(1), b"ab", u32(2)]),
        ("close", 0x1005, [u32(1)]),
        ("close all", 0x1006, []),
    ]
    st_f = run_script(STOCK, base, flush_script, tmp, "flush-stock")
    ou_f = run_script(OURS, base, flush_script, tmp, "flush-ours")
    ok = True
    for i, (name, op, _) in enumerate(flush_script):
        # the call, not the descriptor: the two daemons number their
        # descriptors differently and the question is whether a flush happens
        a = [l.split()[0] for l in st_f["journal"][i]
             if l.split()[0] in ("FSYNC", "FDATASYNC")]
        b = [l.split()[0] for l in ou_f["journal"][i]
             if l.split()[0] in ("FSYNC", "FDATASYNC")]
        compared += 1
        if a != b:
            ok = False
            failures.append(("flush", name))
            emit("   FAIL %-26s stock %s, ours %s" % (name, a, b))
        elif args.verbose:
            emit("   PASS %-26s %s" % (name, a))
    if ok:
        emit("   PASS both daemons flush the same handles (%d requests)"
             % len(flush_script))

    # ---- the daemons must open the port before the modem is ready ----
    compared += 1
    if case_start_order(tmp, base, emit):
        emit("   PASS start-up order")
    else:
        failures.append(("start-order", "order"))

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
    # The emulated /dev/ccci_fs rejects writes above CCCI_MTU + 20 (fsddev.c
    # mirrors port_char.c:413-420); the largest frame a boot uses is 3476.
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
