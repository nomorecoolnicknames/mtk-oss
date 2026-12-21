#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Differential comparison for components/drvb: stock libmtk_drvb.so vs the
open replacement, run under run32 with the emulated-kernel shim.

Two independent proofs are applied to every case:

1. Differential: the stock blob and the open replacement must produce
   byte-identical output (return values, buffer contents, emulated
   file/property traffic, log lines) on the same synthetic inputs.

2. Model: for the cases where the expected result follows from the
   decoded algorithm (SPEC.md), an independent Python re-implementation
   of that algorithm must predict the open library's frame output and
   status.  This catches a bug that both libraries would share.

Usage:
   compare.py <outdir> <run32> <shim.so> <probe> <seq> <stock-lib> <open-lib>

Exits non-zero on any difference.  Known, documented divergences that
are deliberately NOT tested here (see SPEC.md/NOTES.md):
  - devinfo records shorter than the entries being read (the stock blob
    reads uninitialised stack there; the open one returns zeros),
  - cal_P (not fully decoded; stubbed in the open library),
  - NULL pointer arguments (the stock blob faults; the open one is
    guarded).
"""

import hashlib
import os
import struct
import subprocess
import sys

CMD_MASK = 0x54230043
MAGIC = 0x0094192c
TRANSFORM_C = 0x14864106
TRANSFORM_M = 0x31D5
WORD_BASE = 0xFFCB98AA

# The 260-byte challenge frame a stock framework process was observed
# building for sec_drv_base_check (captured with the spy shim during
# reverse engineering; header A0, command word, transform(A0), command
# word, SHA1(transform(A0)), command word, then caller fields).
REAL_FRAME = bytes.fromhex(
    "f2d90b3cd0fc993491ef026e0a903615c0111745"  # header A0
    "2c199400"                                  # cmd magic
    "60e9194f166a0952ab55d22c58037e2cc6c51dfb"  # transform(A0)
    "2c199400"                                  # cmd magic
    "9a1e6a3d262e9447393b42a63a0dbbc9c7570f31"  # SHA1(transform(A0))
    "2c199400"                                  # cmd magic
    "0802ffff983541001f000000000000000000000002000000"
) + bytes(260 - 96)

assert len(REAL_FRAME) == 260, "REAL_FRAME must be the 260-byte capture"

HEADERS = {
    "zeros": bytes(20),
    "pattern": bytes((i * 7 + 1) & 0xFF for i in range(20)),
    "realA0": REAL_FRAME[0:20],
}


# ---------------------------------------------------------------------
# Independent model of the decoded algorithm (SPEC.md)
# ---------------------------------------------------------------------

def u32le(b):
    return struct.unpack("<I", b)[0]


def p32(v):
    return struct.pack("<I", v & 0xFFFFFFFF)


def transform(header20):
    """mtk_drvb_respond_prepare success path: w = C + w * M (mod 2^32)."""
    out = b""
    for i in range(5):
        w = u32le(header20[i * 4:i * 4 + 4])
        out += p32(TRANSFORM_C + w * TRANSFORM_M)
    return out


def model_frame(frame24, status):
    """Predicted frame[0:24] after sec_drv_base_check / the respond chain.

    frame24: original frame bytes 0..23 (header 20 + cmd word).
    status:  model_status() result (None means the plain path applies).
    """
    cmd = u32le(frame24[20:24])
    if cmd & CMD_MASK:
        # plain path: SHA1 over the header, command word untouched
        return hashlib.sha1(frame24[0:20]).digest() + frame24[20:24]
    if status == 0:
        pre = transform(frame24[0:20]) + p32(WORD_BASE & ~cmd)
    else:
        hdr = bytearray(frame24[0:20])
        hdr[16:20] = p32(u32le(hdr[16:20]) + 1)
        pre = bytes(hdr) + frame24[20:24]
    # mtk_drvb_respond: SHA1(pre[0:20]) || pre[20:24]
    return hashlib.sha1(pre[0:20]).digest() + pre[20:24]


class World(object):
    """Synthetic kernel state for the model (mirrors a scenario file)."""

    def __init__(self, devinfo=True, count=48, entries=None, prop=None,
                 disp=None, external_hw_code=0, ptype=0, mask=0,
                 initialized=False, hw_cached=0):
        self.devinfo = devinfo          # node present
        self.count = count
        self.entries = entries or {}
        self.prop = prop                # None -> property default "0"
        self.disp = disp                # None -> /sys/disp/dbg4 absent
        self.external_hw_code = external_hw_code
        self.ptype = ptype              # platform_type (0 before init)
        self.mask = mask                # advchk_mask
        self.initialized = initialized  # drvb_ok marker
        self.hw_cached = hw_cached      # get_hw_code cache

    def entry(self, idx):
        """get_dev_info_data: (status, value)."""
        if not self.devinfo:
            return (0x1004, 0)
        if idx >= self.count:
            return (0x1011, 0)
        return (0, self.entries.get(idx, 0))

    def hw_code(self):
        if self.hw_cached:
            return (0, self.hw_cached)
        st, v = self.entry(20)
        if st:
            return (st, 0)
        self.hw_cached = v
        return (0, v)

    def basechk(self):
        st, hw = self.hw_code()
        if st:
            return st
        if self.external_hw_code and self.external_hw_code != hw:
            return 0x1000
        return 0 if (hw & 0xFFFF) in (0x0321, 0x0335, 0x0337) else 0x1000

    def init(self):
        if self.initialized:
            return 0
        st, e3 = self.entry(3)
        if st:
            return 0x100F
        self.ptype = 2 if (e3 & 0x400000) else 1
        st, e47 = self.entry(47)
        if st:
            return 0x100F
        self.mask = 0
        if self.ptype == 2 and ((e47 >> 28) & 7) == 1:
            self.mask |= 4
        rem = self.mask
        if self.ptype == 2:
            rem &= ~4          # disp_only_chk registered with mask 4
        if rem:
            return 0x1008
        self.initialized = True
        return 0

    def extchk(self, x):
        want = 2 if (x & 0x20000000) else 1
        return 0 if self.ptype == want else 0x2007

    def tablet(self):
        st, e47 = self.entry(47)
        if st:
            return 0x100F
        top = (e47 >> 24) & 0xFF
        return 0 if (top & ~2) in (0x94, 0xA4) else 0x200B

    def disp_chk(self):
        if self.disp is None:
            return 0x2002
        buf = bytearray(4096)
        buf[0] = 0x30
        data = self.disp[:4095]
        buf[0:len(data)] = data
        v0 = u32le(bytes(buf[0:4]))
        v8 = u32le(bytes(buf[8:12]))
        ok = (v0 <= 600 and v8 <= 1024) or (600 < v0 <= 1024 and v8 <= 600)
        return 0 if ok else 0x2000

    def advchk(self, sl):
        prop = self.prop if self.prop is not None else "0"
        r = self.extchk(sl & 0x20000000)
        if r:
            return r
        # platform_ddrchk() is a return-0 stub
        try:
            n = int(prop.strip())
        except ValueError:
            n = 0
        if n == 2 and self.ptype == 2:
            r = self.tablet()
            if r:
                return r
        sel = (self.mask & ~0xE0000000) & sl
        if sel & 4 and self.ptype == 2:
            r = self.disp_chk()
            if r:
                return r
        return 0


def model_status(arg0, world):
    """Predicted status word of sec_drv_base_check (special cmd path)."""
    if arg0 & 3 == 1:
        return "hang"
    status = world.basechk() if arg0 & 3 == 0 else 0
    if status == 0 and (arg0 >> 2) != 0:
        status = world.init()
        if status == 0:
            status = world.advchk(arg0 >> 2)
    if status != 0 and (arg0 >> 2) != 0 and status == 0x1010:
        status = 0
    return status


# ---------------------------------------------------------------------
# Scenario files (emulated kernel worlds)
# ---------------------------------------------------------------------

CPU_ONLINE = "file /sys/devices/system/cpu/online 302d330a\n"

# /sys/disp/dbg4 content that passes the disp_only_chk bounds:
# u32le at offset 0 = 100 (<= 600), u32le at offset 8 = 200 (<= 1024)
DISP_OK_HEX = "640000000000000000c80000"
# content that fails them: u32le at offset 0 = 0x03020100 (> 1024)
DISP_FAIL_HEX = "00010203"

SCENARIOS = {
    # entry 20 = 0x321 (accepted platform), entries 3/47 = 0, no property
    "good": CPU_ONLINE + "devinfo 48\nentry 20 0x321\n",
    # no devinfo node at all
    "nodev": CPU_ONLINE,
    # entry 20 = 0x1234 (check_platform rejects)
    "badhw": CPU_ONLINE + "devinfo 48\nentry 20 0x1234\n",
    # count 20: entry 20 and 47 are out of range
    "count20": CPU_ONLINE + "devinfo 20\n",
    # other accepted platform codes
    "hw335": CPU_ONLINE + "devinfo 48\nentry 20 0x335\n",
    "hw337": CPU_ONLINE + "devinfo 48\nentry 20 0x337\n",
    # platform_type 2, enhancement property 2, entry 47 top byte 0x10
    # (tablet check would fail, but extchk fails first for sl without
    # bit 0x20000000)
    "type2": (CPU_ONLINE + "devinfo 48\nentry 20 0x321\n"
              "entry 3 0x400000\nentry 47 0x10000000\n"
              "prop ro.mtk_hardware_enhance_ver=2\n"),
    # platform_type 2, tablet-passing entry 47, /sys/disp/dbg4 present
    # with values that pass the disp_only_chk bounds
    "type2disp": (CPU_ONLINE + "devinfo 48\nentry 20 0x321\n"
                  "entry 3 0x400000\nentry 47 0x94000000\n"
                  "prop ro.mtk_hardware_enhance_ver=2\n"
                  "file /sys/disp/dbg4 " + DISP_OK_HEX + "\n"),
    # same but the dbg4 values fail the disp_only_chk bounds
    "type2dispfail": (CPU_ONLINE + "devinfo 48\nentry 20 0x321\n"
                      "entry 3 0x400000\nentry 47 0x94000000\n"
                      "prop ro.mtk_hardware_enhance_ver=2\n"
                      "file /sys/disp/dbg4 " + DISP_FAIL_HEX + "\n"),
    # tablet_sw_chk direct-call worlds
    "tabletok": CPU_ONLINE + "devinfo 48\nentry 47 0x94000000\n",
    "tabletok2": CPU_ONLINE + "devinfo 48\nentry 47 0xa6000000\n",
    # disp_only_chk direct-call worlds
    "dispok": CPU_ONLINE + "file /sys/disp/dbg4 " + DISP_OK_HEX + "\n",
    "dispfail": CPU_ONLINE + "file /sys/disp/dbg4 " + DISP_FAIL_HEX + "\n",
    "dispempty": CPU_ONLINE + "file /sys/disp/dbg4 \n",
}

# Model worlds mirroring the scenarios above (for model assertions).
def world_for(name):
    w = World()
    if name == "nodev":
        w.devinfo = False
    elif name == "badhw":
        w.entries = {20: 0x1234}
    elif name == "count20":
        w.count = 20
    elif name == "hw335":
        w.entries = {20: 0x335}
    elif name == "hw337":
        w.entries = {20: 0x337}
    elif name == "type2":
        w.entries = {20: 0x321, 3: 0x400000, 47: 0x10000000}
        w.prop = "2"
    elif name in ("type2disp", "type2dispfail"):
        w.entries = {20: 0x321, 3: 0x400000, 47: 0x94000000}
        w.prop = "2"
        w.disp = (bytes.fromhex(DISP_OK_HEX)
                  if name == "type2disp" else bytes.fromhex(DISP_FAIL_HEX))
    elif name == "tabletok":
        w.entries = {47: 0x94000000}
    elif name == "tabletok2":
        w.entries = {47: 0xA6000000}
    elif name == "dispok":
        w.disp = bytes.fromhex(DISP_OK_HEX)
    elif name == "dispfail":
        w.disp = bytes.fromhex(DISP_FAIL_HEX)
    elif name == "dispempty":
        w.disp = b""
    elif name == "good":
        w.entries = {20: 0x321}
    return w


# ---------------------------------------------------------------------
# Test case construction
# ---------------------------------------------------------------------

def frame_hex(header, cmd, total=260, tail=b""):
    f = bytearray(total)
    f[0:20] = header
    f[20:24] = p32(cmd)
    f[24:24 + len(tail)] = tail
    return bytes(f).hex()


class Case(object):
    def __init__(self, name, prog, args, scen, model=None, hang=False,
                 drop_ret=False):
        self.name = name
        self.prog = prog            # 'probe' or 'seq'
        self.args = args            # args after the lib path
        self.scen = scen
        self.model = model          # callable(output_lines) -> error or None
        self.hang = hang
        self.drop_ret = drop_ret    # stock return value is nondeterministic


CASES = []


def add(name, prog, args, scen, model=None, hang=False, drop_ret=False):
    CASES.append(Case(name, prog, args, scen, model, hang, drop_ret))


def basecheck_model(arg0, header, cmd, scen, orig_hex=None):
    """Model assertion for a sec_drv_base_check probe case.

    orig_hex: full original frame buffer as hex (defaults to a fresh
    260-byte frame built from header+cmd); bytes 24.. must stay
    untouched."""
    if orig_hex is None:
        orig_hex = frame_hex(header, cmd)

    def check(lines):
        world = world_for(scen)
        status = model_status(arg0, world)
        if status == "hang":
            return None  # handled by the hang runner
        frame24 = header + p32(cmd)
        expected = model_frame(frame24, status).hex()
        got = None
        for ln in lines:
            if ln.startswith("PROBE buf1="):
                got = ln[len("PROBE buf1="):]
                break
        if got is None:
            return "no buf1 dump in output"
        if got[:48] != expected:
            return ("model mismatch: expected frame[0:24]=%s got %s "
                    "(status=0x%x)" % (expected, got[:48], status))
        # bytes 24.. must be untouched
        if got[48:] != orig_hex[48:]:
            return "model mismatch: frame[24:] modified"
        return None
    return check


def build_cases():
    # --- sec_drv_base_check matrix -----------------------------------
    # full matrix on the benign world
    for arg0 in (0x3FFFFFFC, 0, 2, 3, 4, 6, 7):
        for cmd, cmdname in ((MAGIC, "magic"), (0, "zero"), (1, "plain1"),
                             (0x12345678, "plain2")):
            for hname, header in HEADERS.items():
                add("base_check a0=0x%x cmd=%s hdr=%s good" % (arg0, cmdname, hname),
                    "probe",
                    ["sec_drv_base_check", hex(arg0),
                     "buf:260:" + frame_hex(header, cmd), "0", "0"],
                    "good",
                    model=basecheck_model(arg0, header, cmd, "good"))
    # scenario sweep with the pattern header
    header = HEADERS["pattern"]
    for scen in ("nodev", "badhw", "count20", "hw335", "hw337", "type2",
                 "type2disp", "type2dispfail"):
        for arg0 in (0x3FFFFFFC, 0, 2, 6):
            for cmd, cmdname in ((MAGIC, "magic"), (1, "plain1")):
                add("base_check a0=0x%x cmd=%s %s" % (arg0, cmdname, scen),
                    "probe",
                    ["sec_drv_base_check", hex(arg0),
                     "buf:260:" + frame_hex(header, cmd), "0", "0"],
                    scen,
                    model=basecheck_model(arg0, header, cmd, scen))
    # deep chain: sl with bit 0x20000000 and bit 2 set reaches
    # disp_only_chk through platform_advchk (arg0 = sl << 2, a0&3 == 0)
    for scen in ("type2disp", "type2dispfail", "type2"):
        arg0 = 0x80000010   # a0>>2 = 0x20000004
        add("base_check deep-chain a0=0x80000010 %s" % scen,
            "probe",
            ["sec_drv_base_check", hex(arg0),
             "buf:260:" + frame_hex(header, MAGIC), "0", "0"],
            scen,
            model=basecheck_model(arg0, header, MAGIC, scen))
    # the captured real frame, benign world
    add("base_check real-frame good", "probe",
        ["sec_drv_base_check", "0x3ffffffc",
         "buf:260:" + REAL_FRAME.hex(), "0", "0"],
        "good",
        model=basecheck_model(0x3FFFFFFC, REAL_FRAME[0:20], MAGIC, "good",
                              orig_hex=REAL_FRAME.hex()))
    add("base_check real-frame nodev", "probe",
        ["sec_drv_base_check", "0x3ffffffc",
         "buf:260:" + REAL_FRAME.hex(), "0", "0"],
        "nodev",
        model=basecheck_model(0x3FFFFFFC, REAL_FRAME[0:20], MAGIC, "nodev",
                              orig_hex=REAL_FRAME.hex()))
    # unused-argument invariance: a2/a3 must not matter
    add("base_check a2/a3 varied", "probe",
        ["sec_drv_base_check", "0x3ffffffc",
         "buf:260:" + frame_hex(header, MAGIC), "0xdeadbeef", "0x12345678"],
        "good",
        model=basecheck_model(0x3FFFFFFC, header, MAGIC, "good"))
    # hang: a0&3 == 1 with a special command word spins forever in stock
    for arg0 in (1, 5, 0x3FFFFFFD):
        add("base_check hang a0=0x%x" % arg0, "probe",
            ["sec_drv_base_check", hex(arg0),
             "buf:260:" + frame_hex(header, MAGIC), "0", "0"],
            "good", hang=True)

    # --- sec_drv_info_update ------------------------------------------
    ihdr = HEADERS["pattern"]
    for a0, a0name in ((0, "store"), (1, "extinput")):
        for cmd, cmdname in ((MAGIC, "magic"), (1, "plain1")):
            add("info_update a0=%d cmd=%s" % (a0, cmdname), "probe",
                ["sec_drv_info_update", hex(a0), "buf:4:21030000", "0",
                 "buf:64:" + frame_hex(ihdr, cmd, total=64)],
                "good")
    # model: info_update runs respond_prepare(0) + respond on the frame
    def info_model(lines):
        expected = model_frame(ihdr + p32(MAGIC), 0).hex()
        for ln in lines:
            if ln.startswith("PROBE buf3="):
                got = ln[len("PROBE buf3="):]
                if got[:48] != expected:
                    return "info_update model mismatch: %s != %s" % (got[:48], expected)
                return None
        return "no buf3 dump"
    add("info_update model magic", "probe",
        ["sec_drv_info_update", "0", "buf:4:21030000", "0",
         "buf:64:" + frame_hex(ihdr, MAGIC, total=64)],
        "good", model=info_model)

    # --- get_dev_info_data / get_hw_code -------------------------------
    for scen in ("good", "nodev", "count20", "badhw"):
        for idx in (0, 3, 20, 47, 48, 100):
            add("get_dev_info_data(%d) %s" % (idx, scen), "probe",
                ["get_dev_info_data", hex(idx), "buf:4", "0", "0"], scen)
        add("get_hw_code %s" % scen, "probe",
            ["get_hw_code", "buf:4", "0", "0"], scen)

    # --- minor exports, direct calls -----------------------------------
    for hw in (0x321, 0x335, 0x337, 0x1234, 0x10000321, 0, 0xFFFFFFFF):
        add("check_platform(0x%x)" % hw, "probe",
            ["check_platform", hex(hw), "0", "0", "0"], "good")
    for x in (0, 0x20000000, 0xFFFFFFFF):
        add("platform_extchk(0x%x) fresh" % x, "probe",
            ["platform_extchk", hex(x), "0", "0", "0"], "good")
    for fn in ("platform_ddrchk", "drvb_mf1", "dump_babyp",
               "camera_disp_chk", "sample_sp", "sample_tb"):
        add("%s()" % fn, "probe", [fn, "0", "0", "0", "0"], "good")
    add("drvb_ext_input(1,2,3)", "probe",
        ["drvb_ext_input", "1", "2", "3", "0"], "good")
    for scen in ("good", "nodev", "tabletok", "tabletok2", "type2"):
        add("tablet_sw_chk %s" % scen, "probe",
            ["tablet_sw_chk", "0", "0", "0", "0"], scen)
    for scen in ("good", "dispok", "dispfail", "dispempty"):
        add("disp_only_chk %s" % scen, "probe",
            ["disp_only_chk", "0", "0", "0", "0"], scen)
    # get_ul / set_ul (big-endian helpers)
    add("get_ul off=0", "probe",
        ["get_ul", "buf:16:0102030405060708090a0b0c0d0e0f10", "0", "0", "0"],
        "good")
    add("get_ul off=4", "probe",
        ["get_ul", "buf:16:0102030405060708090a0b0c0d0e0f10", "4", "0", "0"],
        "good")
    add("get_ul off=12", "probe",
        ["get_ul", "buf:16:0102030405060708090a0b0c0d0e0f10", "12", "0", "0"],
        "good")
    add("set_ul", "probe",
        ["set_ul", "0xa1b2c3d4", "buf:16:0102030405060708090a0b0c0d0e0f10",
         "4", "0"], "good")
    # cal_S (rotate left) / cal_A2 (rotate right 2)
    for v, n in ((0x12345678, 0), (0x12345678, 1), (0x12345678, 4),
                 (0x12345678, 31), (0x12345678, 32), (0xDEADBEEF, 8),
                 (0x80000000, 1)):
        add("cal_S(0x%x,%d)" % (v, n), "probe",
            ["cal_S", hex(v), hex(n), "0", "0"], "good")
    for v in (0x12345678, 0x80000001, 3, 0):
        add("cal_A2(0x%x)" % v, "probe",
            ["cal_A2", hex(v), "0", "0", "0"], "good")
    # one-shot sha1 against stock and against hashlib; the stock blob's
    # return value is its stack canary (nondeterministic per process),
    # so only the digest output is compared for these cases
    for data, ln in ((b"", 0), (b"a", 1), (b"abc", 3),
                     (bytes(range(20)), 20), (bytes(range(55)), 55),
                     (bytes(range(56)), 56), (bytes(range(64)), 64),
                     (bytes(range(100)), 100)):
        def sha_model(lines, data=data):
            expected = hashlib.sha1(data).hexdigest()
            for l in lines:
                if l.startswith("PROBE buf2="):
                    got = l[len("PROBE buf2="):][:40]
                    if got != expected:
                        return "sha1 model mismatch: %s != %s" % (got, expected)
                    return None
            return "no buf2 dump"
        add("sha1 len=%d" % ln, "probe",
            ["sha1", "buf:128:" + data.hex(), hex(ln), "buf:20", "0"],
            "good", model=sha_model, drop_ret=True)

    # --- multi-call sequences ------------------------------------------
    add("seq1 stored-hw match", "seq", ["1", "321"], "good")
    add("seq1 stored-hw mismatch", "seq", ["1", "999"], "good")
    add("seq1 stored-hw mismatch nodev", "seq", ["1", "999"], "nodev")
    add("seq2 init+advchk good", "seq", ["2"], "good")
    add("seq2 init+advchk type2", "seq", ["2"], "type2")
    add("seq2 init+advchk type2 sl=0x2fffffff", "seq", ["2", "2fffffff"],
        "type2")
    add("seq2 init+advchk type2disp sl=0x20000004", "seq",
        ["2", "20000004"], "type2disp")
    add("seq2 init+advchk type2dispfail sl=0x20000004", "seq",
        ["2", "20000004"], "type2dispfail")
    add("seq3 two base_checks good", "seq", ["3"], "good")
    add("seq3 two base_checks type2disp", "seq", ["3"], "type2disp")
    add("seq4 hw cache good", "seq", ["4"], "good")
    add("seq4 hw cache nodev", "seq", ["4"], "nodev")
    add("seq4 hw cache count20", "seq", ["4"], "count20")

    def hash_chain_model(lines):
        expected = hashlib.sha1(b"abc").hexdigest()
        got = {}
        for l in lines:
            if l.startswith("SEQ hash_chain="):
                got["chain"] = l.split("=", 1)[1]
            if l.startswith("SEQ sha1_oneshot="):
                got["oneshot"] = l.split("=", 1)[1]
        if got.get("chain") != expected or got.get("oneshot") != expected:
            return "hash chain model mismatch: %r != %s" % (got, expected)
        return None
    add("seq5 hash chain", "seq", ["5"], "good", model=hash_chain_model)


# ---------------------------------------------------------------------
# Runner
# ---------------------------------------------------------------------

def run_case(runset, lib, scen_path, case, timeout):
    cmd = runset + ["-E", "LD_PRELOAD=" + SHIM,
                    "-E", "DRVB_SCEN=" + scen_path,
                    PROG[case.prog], lib] + case.args
    # own process group so a hang case can be killed with its children
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, start_new_session=True)
    try:
        out, _ = p.communicate(timeout=timeout)
        return out.decode("utf-8", "replace"), False
    except subprocess.TimeoutExpired:
        try:
            os.killpg(p.pid, 9)
        except ProcessLookupError:
            pass
        out, _ = p.communicate()
        return out.decode("utf-8", "replace"), True


def normalize(out, libpath, drop_ret=False):
    """Drop nondeterministic lines: real (non-emulated) opens done by the
    dlopen machinery differ between the two library paths; everything
    the library itself does goes through emulated nodes, properties or
    the log and is kept.  With drop_ret, the probe's return-value line
    is dropped too (used where the stock blob returns its stack
    canary)."""
    lines = []
    for ln in out.splitlines():
        if ln.startswith("SHIM open(") and "(emulated)" not in ln \
                and "(not emulated)" not in ln:
            continue
        if drop_ret and ln.startswith("PROBE ret="):
            continue
        lines.append(ln.replace(libpath, "<LIB>"))
    return lines


def main():
    global SHIM, PROG
    outdir, run32, shim, probe, seq, stock, openlib = sys.argv[1:8]
    SHIM = shim
    PROG = {"probe": probe, "seq": seq}

    scen_dir = os.path.join(outdir, "scen")
    os.makedirs(scen_dir, exist_ok=True)
    scen_paths = {}
    for name, content in SCENARIOS.items():
        p = os.path.join(scen_dir, name + ".scn")
        with open(p, "w") as f:
            f.write(content)
        scen_paths[name] = p

    build_cases()

    failures = 0
    checked = 0
    for case in CASES:
        scen_path = scen_paths[case.scen]
        timeout = 5 if case.hang else 30
        out_s, hang_s = run_case([run32], stock, scen_path, case, timeout)
        out_o, hang_o = run_case([run32], openlib, scen_path, case, timeout)
        checked += 1

        if case.hang:
            if hang_s and hang_o:
                print("PASS (both hang)  %s" % case.name)
                continue
            print("FAIL %s: hang mismatch stock=%s open=%s"
                  % (case.name, hang_s, hang_o))
            failures += 1
            continue
        if hang_s or hang_o:
            print("FAIL %s: unexpected hang stock=%s open=%s"
                  % (case.name, hang_s, hang_o))
            failures += 1
            continue

        ls = normalize(out_s, stock, case.drop_ret)
        lo = normalize(out_o, openlib, case.drop_ret)
        if ls != lo:
            failures += 1
            print("FAIL %s: output differs" % case.name)
            for i, (a, b) in enumerate(zip(ls, lo)):
                if a != b:
                    print("  stock: %s" % a)
                    print("  open:  %s" % b)
                    break
            if len(ls) != len(lo):
                print("  line counts: stock=%d open=%d" % (len(ls), len(lo)))
            continue
        if case.model:
            err = case.model(lo)
            if err:
                failures += 1
                print("FAIL %s: %s" % (case.name, err))
                continue
        print("PASS %s" % case.name)

    print("----")
    print("%d cases, %d failures" % (checked, failures))
    if failures:
        print("note: cal_P, short devinfo reads and NULL arguments are"
              " documented divergences and deliberately not tested")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
