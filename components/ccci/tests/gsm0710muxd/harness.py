#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Differential test: stock /system/bin/gsm0710muxd vs src/gsm0710muxd.

The harness creates a pty pair, runs one binary with the pty slave standing in
for /dev/ttyC0, plays the modem on the master side and plays rild on the ptys
the daemon creates. The same scripted scenario is run against the stock binary
and against our binary and the observable results are compared:

  * exit status,
  * every byte written to the modem, split into AT lines and 27.010 frames,
  * the frames in order (DLC, control byte, information field),
  * the data delivered to the rild side and back,
  * the ptys created, with their symlink targets,
  * the device operations recorded by the LD_PRELOAD shim (open/chown/chmod/
    unlink/symlink), with the pts numbers normalised,
  * the properties read and set.

Usage:
    python3 tests/gsm0710muxd/harness.py            # run, print PASS/FAIL
    python3 tests/gsm0710muxd/harness.py --log FILE # also write the full log

Nothing here runs on the phone: the binaries run under qemu-arm (run32) against
the phone's system tree.
"""

import argparse
import hashlib
import os
import pty
import re
import select
import shutil
import signal
import subprocess
import sys
import time
import tty

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gsm0710 as g  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
CCCI = os.path.abspath(os.path.join(HERE, "..", ".."))
REPO = os.path.abspath(os.path.join(CCCI, "..", ".."))
SRC = os.path.join(CCCI, "src", "gsm0710muxd")
OUT = os.environ.get("CCCI_MUXD_OUT")
if not OUT:
    raise SystemExit("CCCI_MUXD_OUT is not set")
RUN32 = os.environ.get("RUN32")
ARMCC = os.environ.get("ARMCC")
SYSROOT = os.environ.get("MTKOSS_SYSROOT")
if not (RUN32 and ARMCC and SYSROOT):
    raise SystemExit("source tools/emu/env.sh first")
STOCK = os.path.join(SYSROOT, "system", "bin", "gsm0710muxd")
DEVICE_NAME = os.environ.get("MTKOSS_DEVICE", "ctyon-ct07")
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

RADIO = os.path.join(OUT, "radio")
TRACE = os.path.join(OUT, "shim-trace.txt")
CCCI_VERSION = os.path.join(OUT, "ccci-version.txt")

# How much modem data the unread-reader case offers, and how long the long
# transfer is. Both are byte budgets: the run is bounded by bytes delivered,
# never by a wall-clock guess at the daemon's speed.
STUCK_BYTES = 512 * 1024
LOG_TAIL_BYTES = 256 * 1024
LONG_BYTES = int(os.environ.get("MUXD_LONG_BYTES") or 4 << 20)

# The byte at stream position i is i & 0xff: content, order and length are all
# checkable from the delivered stream alone.
def expected_stream(n):
    return bytes(i & 0xff for i in range(n))


def long_frames(nbytes, dlci=5, chunk=128):
    """The 27.010 frames that carry expected_stream(nbytes) on one DLC."""
    out = bytearray()
    pos = 0
    while pos < nbytes:
        k = min(chunk, nbytes - pos)
        out += g.uih(dlci, bytes((pos + i) & 0xff for i in range(k)))
        pos += k
    return bytes(out)
STDOUT = os.path.join(OUT, "daemon.stdout")
STDERR = os.path.join(OUT, "daemon.stderr")

# the rc line: -s /dev/ttyC0 -f 512 -n 8 -m basic
ARGS = ["-s", "/dev/ttyC0", "-f", "512", "-n", "8", "-m", "basic"]

EXPECTED_PTYS = {
    "pttycmd4": 1, "pttynoti": 2, "pttycmd1": 3, "pttycmd2": 4,
    "pttycmd3": 5, "atci1": 26, "ptty2cmd4": 6, "ptty2noti": 7,
    "ptty2cmd1": 8, "ptty2cmd2": 9, "ptty2cmd3": 10, "atci2": 27,
}


def build():
    os.makedirs(OUT, exist_ok=True)
    shim = os.path.join(OUT, "shim.so")
    logshim = os.path.join(OUT, "logshim.so")
    binary = os.path.join(OUT, "gsm0710muxd")
    subprocess.run([ARMCC, "--so", os.path.join(HERE, "shim.c"), "-o", shim],
                   check=True)
    subprocess.run([ARMCC, "--so", os.path.join(HERE, "logshim.c"), "-o",
                    logshim], check=True)
    objects = []
    for name in sorted(os.listdir(SRC)):
        if not name.endswith(".c"):
            continue
        obj = os.path.join(OUT, name[:-2] + ".o")
        subprocess.run([ARMCC, "-c", "-O2", "-std=c99", "-Wall", "-Wextra",
                        "-Wno-unused-parameter", "-Wno-sign-compare"]
                       + INC + ["-o", obj, os.path.join(SRC, name)], check=True)
        objects.append(obj)
    cfg_obj = os.path.join(OUT, "mtkoss_config.o")
    subprocess.run([ARMCC, "-c", "-O2", "-std=c99", "-Wall", "-Wextra",
                    "-Wno-unused-parameter", "-Wno-sign-compare"]
                   + INC + ["-o", cfg_obj,
                            os.path.join(REPO, "common", "config", "mtkoss_config.c")],
                   check=True)
    objects.append(cfg_obj)
    subprocess.run([ARMCC, "-o", binary] + objects + ["-llog"], check=True)
    return {"shim": shim, "logshim": logshim, "binary": binary}


class Rig:
    """One run of one binary against the scripted scenario."""

    def __init__(self, binary, builds, use_logshim=False):
        self.binary = binary
        self.builds = builds
        self.use_logshim = use_logshim
        self.master = None
        self.slave = None
        self.proc = None
        self.parser = g.Parser()
        self.raw_from_daemon = b""      # bytes the daemon wrote to the modem
        self.raw_to_daemon = b""        # bytes we wrote to the daemon
        self.at_lines = []
        self.frames = []
        self.at_buf = b""
        self.phase = "at"
        self.notes = {}
        self.rild_fd = -1
        self.extra = {}
        self.extra_got = bytearray()
        self.stuck = {}
        self.stuck_got = bytearray()
        self.rild_got = b""
        self.log = []

    # -- setup ---------------------------------------------------------
    def start(self):
        shutil.rmtree(RADIO, ignore_errors=True)
        os.makedirs(RADIO, exist_ok=True)
        if os.path.exists(TRACE):
            os.unlink(TRACE)
        with open(CCCI_VERSION, "wb") as fh:
            fh.write(b"3\n")

        self.master, self.slave = pty.openpty()
        tty.setraw(self.master)
        tty.setraw(self.slave)
        slave_path = os.ttyname(self.slave)

        preload = self.builds["shim"]
        if self.use_logshim:
            preload += " " + self.builds["logshim"]
        env = ["-E", "LD_PRELOAD=" + preload,
               "-E", "SHIM_CCCI_VERSION=" + CCCI_VERSION,
               "-E", "SHIM_TTYC0=" + slave_path,
               "-E", "SHIM_RADIO=" + RADIO,
               "-E", "SHIM_TRACE=" + TRACE]
        argv = [RUN32] + env + [self.binary] + ARGS
        # The daemon's stdout and stderr go to files, not to pipes: the log
        # shim writes one line per frame, and a pipe nobody drains fills after
        # 64 KB and then blocks the daemon inside write(2). That turns any long
        # transfer into a "the daemon stopped" that is the rig's fault.
        self.out = open(STDOUT, "wb")
        self.err = open(STDERR, "wb")
        # own session: the run must be able to take the whole tree down, and a
        # killed harness must not leave a daemon behind that keeps writing to
        # the output files
        self.proc = subprocess.Popen(argv, stdout=self.out, stderr=self.err,
                                     start_new_session=True)
        os.set_blocking(self.master, False)

    def send(self, data):
        os.write(self.master, data)
        self.raw_to_daemon += data

    def feed(self, fd, data, seconds=3.0):
        """Write as much of `data` as the daemon takes, bounded in time."""
        os.set_blocking(fd, False)
        written = 0
        end = time.time() + seconds
        while written < len(data) and time.time() < end:
            try:
                written += os.write(fd, data[written:written + 8192])
            except BlockingIOError:
                self.pump(0.05)
        os.set_blocking(fd, True)
        return written

    # -- event pump ----------------------------------------------------
    def pump(self, seconds):
        deadline = time.time() + seconds
        while time.time() < deadline:
            r, _, _ = select.select([self.master], [], [], 0.01)
            if r:
                try:
                    data = os.read(self.master, 8192)
                except OSError:
                    break
                if not data:
                    break
                self.on_modem_data(data)
            if self.proc.poll() is not None:
                break
            if self.extra:
                self.read_extra()
            if self.rild_fd >= 0:
                r, _, _ = select.select([self.rild_fd], [], [], 0)
                if r:
                    try:
                        self.rild_got += os.read(self.rild_fd, 8192)
                    except OSError:
                        pass

    def on_modem_data(self, data):
        self.raw_from_daemon += data
        if self.phase == "at" and b"\xf9" in data:
            self.phase = "mux"
        if self.phase == "at":
            self.at_buf += data
            while b"\r" in self.at_buf:
                i = self.at_buf.index(b"\r")
                line = self.at_buf[:i]
                self.at_buf = self.at_buf[i + 1:]
                if line.startswith(b"AT"):
                    self.at_lines.append(line)
                    self.send(b"\r\nOK\r\n")
            return
        for frame in self.parser.feed(data):
            self.frames.append(frame)
            if (frame["ctrl"] & ~g.PF) == g.SABM:
                self.send(g.ua(frame["dlci"]))

    # -- the scenario --------------------------------------------------
    def open_extra(self, name, dlci):
        """Open another /dev/radio channel and collect what the mux delivers."""
        fd = os.open(os.path.join(RADIO, name), os.O_RDWR | os.O_NOCTTY)
        tty.setraw(fd)
        self.extra[dlci] = fd

    def open_stuck(self, name, dlci):
        """Open a /dev/radio channel whose reader never reads."""
        fd = os.open(os.path.join(RADIO, name), os.O_RDWR | os.O_NOCTTY)
        tty.setraw(fd)
        self.stuck[dlci] = fd

    def drain_stuck(self, dlci, seconds):
        """From now on the application reads that channel: collect the bytes."""
        fd = self.stuck[dlci]
        got = bytearray()
        end = time.time() + seconds
        while time.time() < end:
            r, _, _ = select.select([self.master, fd], [], [], 0.02)
            if self.master in r:
                try:
                    data = os.read(self.master, 65536)
                except OSError:
                    data = b""
                if data:
                    self.on_modem_data(data)
            if fd in r:
                try:
                    data = os.read(fd, 65536)
                except OSError:
                    data = b""
                if not data:
                    break
                got += data
        self.stuck_got += got
        return bytes(got)

    def read_extra(self):
        for fd in self.extra.values():
            r, _, _ = select.select([fd], [], [], 0)
            if r:
                try:
                    self.extra_got += os.read(fd, 65536)
                except OSError:
                    pass

    def open_rild(self, name):
        path = os.path.join(RADIO, name)
        self.rild_fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.rild_fd)

    # -- the modem's side of the bring-up ------------------------------
    def wait_for_modem_open(self, seconds=15.0):
        """Wait until the daemon has opened the modem port (shim trace)."""
        end = time.time() + seconds
        while time.time() < end:
            if os.path.exists(TRACE):
                with open(TRACE, encoding="latin-1") as fh:
                    for line in fh:
                        if "open /dev/ttyC0 ->" in line:
                            return True
            if self.proc.poll() is not None:
                return False
            time.sleep(0.02)
        return False

    def announce_modem(self, seconds=10.0):
        """Play the modem's boot announcement until the mux answers.

        The daemon opens the port and flushes it (tcflush), so an announcement
        written before that is thrown away and the daemon waits for it for
        ever. A fixed sleep cannot cover both binaries: it either loses the
        race or is longer than the whole bring-up. The trigger is the shim's
        record of the open, and the announcement is repeated only if no frame
        came back.
        """
        if not self.wait_for_modem_open():
            return False
        time.sleep(0.2)
        for _ in range(3):
            self.send(b"\r\n+EIND: 128\r\n")
            end = time.time() + 2.0
            while time.time() < end:
                self.pump(0.1)
                if b"\xf9" in self.raw_from_daemon:
                    return True
            if self.proc.poll() is not None:
                return False
        return False

    def run_scenario(self):
        self.start()

        # 1. modem announces it is up, and the daemon starts the mux
        self.notes["announced"] = self.announce_modem()
        self.pump(1.5)
        self.notes["at_lines"] = [line.decode("latin-1")
                                  for line in self.at_lines]

        # 2. the mux is up once the 12 channels have been answered
        self.pump(1.0)
        names = sorted(os.listdir(RADIO)) if os.path.isdir(RADIO) else []
        self.notes["pty_names"] = names
        self.notes["ptys"] = self.pty_links()
        sabms = [(f["dlci"], f["ctrl"]) for f in self.frames
                 if (f["ctrl"] & ~g.PF) == g.SABM]
        self.notes["sabms"] = sabms

        # 3. rild opens a channel and sends an AT command
        self.open_rild("pttycmd1")
        time.sleep(0.3)
        before = len(self.frames)
        os.write(self.rild_fd, b"AT+CGMI\r")
        self.pump(1.0)
        sent = [f for f in self.frames[before:]
                if (f["ctrl"] & ~g.PF) in (g.UIH, g.UI) and f["dlci"] != 0]
        self.notes["rild_to_modem"] = [(f["dlci"], f["data"].hex())
                                       for f in sent]

        # 4. the modem answers on the same channel
        self.send(g.uih(3, b"\r\nCTYON\r\nOK\r\n"))
        self.pump(1.0)
        self.notes["modem_to_rild"] = self.rild_got.hex()

        # 4b. a frame with a broken FCS must be dropped and must not stop the
        #     parser: the next good frame still has to arrive
        bad = bytearray(g.uih(3, b"BADFRAME\r"))
        bad[-2] ^= 0xFF
        self.send(bytes(bad))
        self.pump(0.4)
        self.send(g.uih(3, b"GOOD\r"))
        self.pump(0.8)
        self.notes["after_bad_fcs"] = self.rild_got.hex()

        # 4b2. the three control commands the blob has no action for - PSC
        #      (0x21), FCON (0x41) and 0x81 - are still answered: its dispatch
        #      sends them to the echo epilogue at 0x9010, which clears the C/R
        #      bit and writes the information field back on DLC 0 with control
        #      0xef. A modem that sends FCON after AT+CMUX waits for that.
        before = len(self.frames)
        for cmd in (0x21, 0x41, 0x81):
            self.send(g.frame(0, g.UIH | g.PF, bytes([cmd | 0x02, 0x03])))
        self.pump(0.8)
        self.notes["cmd_echo"] = [
            f["data"].hex() for f in self.frames[before:]
            if f["dlci"] == 0 and f["ctrl"] == 0xef]

        # 4c. a write larger than the 512-byte frame limit must be split
        before = len(self.frames)
        big = bytes([0x41 + (i % 26) for i in range(600)])
        os.write(self.rild_fd, big)
        self.pump(1.2)
        self.notes["big_write"] = [f["len"] for f in self.frames[before:]
                                   if f["dlci"] == 3 and
                                   (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]

        # 4d. a second channel (DLC 5, /dev/radio/pttycmd3) is opened, and the
        #     modem stream is delivered in random 1..9 byte pieces - what a
        #     serial line does to the daemon's read(). At the same time DLC 4
        #     (/dev/radio/pttycmd2) sits in flow control, so the daemon has to
        #     drop DLC 4's traffic and keep DLC 3 and DLC 5 moving.
        self.open_extra("pttycmd2", 4)
        self.open_extra("pttycmd3", 5)
        self.send(g.msc(4, True))
        self.pump(0.5)
        os.write(self.extra[4], b"AT+FLOWCTRL\r")
        before = len(self.frames)
        self.pump(1.0)
        self.notes["fc4_held"] = [
            f["data"].hex() for f in self.frames[before:]
            if f["dlci"] == 4 and (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]

        import random
        rnd = random.Random(0xC7)
        before5 = len(self.extra_got)
        payload = bytes([0x40 + (i % 24) for i in range(2048)])
        stream = b"".join(g.uih(5, payload[i:i + 128])
                          for i in range(0, len(payload), 128))
        pos = 0
        while pos < len(stream):
            n = rnd.randint(1, 9)
            self.send(stream[pos:pos + n])
            pos += n
        self.pump(2.0)
        self.notes["split5"] = self.extra_got[before5:]

        # DLC 3 keeps working while DLC 4 is held
        before = len(self.frames)
        os.write(self.rild_fd, b"AT+CSQ\r")
        self.pump(1.0)
        self.notes["d3_while_fc4"] = [
            f["data"].hex() for f in self.frames[before:]
            if f["dlci"] == 3 and (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]

        # flow control off: the held DLC-4 bytes must go out now
        before = len(self.frames)
        self.send(g.msc(4, False))
        self.pump(1.5)
        self.notes["fc4_released"] = [
            f["data"].hex() for f in self.frames[before:]
            if f["dlci"] == 4 and (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]

        # 5. flow control: FC on, the daemon must not send
        before = len(self.frames)
        self.send(g.msc(3, True))
        self.pump(0.6)
        os.write(self.rild_fd, b"AT+FCON\r")
        self.pump(1.2)
        blocked = [f["data"].hex() for f in self.frames[before:]
                   if (f["ctrl"] & ~g.PF) in (g.UIH, g.UI) and f["dlci"] != 0]
        self.notes["while_fc_on"] = blocked

        # 6. flow control off: the buffered bytes must go out now
        before = len(self.frames)
        self.send(g.msc(3, False))
        self.pump(1.5)
        released = [f["data"].hex() for f in self.frames[before:]
                    if (f["ctrl"] & ~g.PF) in (g.UIH, g.UI) and f["dlci"] != 0]
        self.notes["after_fc_off"] = released

        # 6b. a channel whose reader never reads. rild opens pttycmd2 (DLC 4)
        #     and does not read it. The pty buffer is finite, so the daemon
        #     has to stop writing to that channel; it must not lose or reorder
        #     what it accepted, must keep DLC 3 moving, and must not wedge.
        #     The earlier reader of DLC 4 must stop first, or it would drain
        #     the pty on the daemon's behalf. The new one is opened before the
        #     old one is closed: closing the last slave of a pty makes the
        #     daemon see the hang-up and tear the channel down.
        self.open_stuck("pttycmd2", 4)
        os.close(self.extra.pop(4))
        stuck_payload = bytes(range(256)) * 2       # exactly one 512-byte frame
        stuck_frame = g.uih(4, stuck_payload)
        for _ in range(8):
            self.send(stuck_frame)
        self.pump(0.8)
        self.notes["stuck_burst"] = self.drain_stuck(4, 0.5)

        # now flood the unread channel, bounded by bytes and by time
        written = self.feed(self.master, stuck_frame * (STUCK_BYTES // len(stuck_frame)))
        self.notes["stuck_written"] = written
        self.notes["stuck_written"] = written

        # DLC 3 is still served while DLC 4's pty is full
        before = len(self.frames)
        os.write(self.rild_fd, b"AT+CSQ\r")
        end = time.time() + 3.0
        while time.time() < end:
            self.pump(0.2)
            if [f for f in self.frames[before:]
                    if f["dlci"] == 3 and (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]:
                break
        self.notes["stuck_dlc3"] = [
            f["data"].hex() for f in self.frames[before:]
            if f["dlci"] == 3 and (f["ctrl"] & ~g.PF) in (g.UIH, g.UI)]
        self.notes["stuck_alive"] = self.proc.poll() is None

        # the application starts reading: what the daemon still holds arrives
        self.drain_stuck(4, 2.0)
        self.notes["stuck_stream"] = bytes(self.stuck_got)

        # 6c. a long transfer on DLC 5, byte for byte. 27.010 frames of 128
        #     bytes carrying a stream whose byte i is i & 0xff: 8192 frames for
        #     the default size, which wraps the daemon's 8 KB reassembly buffer
        #     many times. Bounded by bytes delivered, not by wall-clock.
        long_stream = long_frames(LONG_BYTES)
        long_got = bytearray()
        queued = 0
        os.set_blocking(self.master, False)
        os.set_blocking(self.extra[5], False)
        last = time.time()
        while len(long_got) < LONG_BYTES:
            # push as much as the daemon will take, then let it work
            while queued < len(long_stream):
                try:
                    queued += os.write(self.master, long_stream[queued:queued + 8192])
                except BlockingIOError:
                    break
            r, _, _ = select.select([self.master, self.extra[5]], [], [],
                                    0 if queued < len(long_stream) else 0.05)
            if self.master in r:
                try:
                    os.read(self.master, 65536)     # daemon -> modem, expected empty
                except OSError:
                    pass
            if self.extra[5] in r:
                try:
                    long_got += os.read(self.extra[5], 65536)
                except OSError:
                    pass
                last = time.time()
            if time.time() - last > 10.0:
                break
        os.set_blocking(self.master, True)
        os.set_blocking(self.extra[5], True)
        self.notes["long"] = {
            "sent": len(long_stream),
            "delivered": len(long_got),
            "want": LONG_BYTES,
            "md5": hashlib.md5(bytes(long_got)).hexdigest(),
            "content_ok": bytes(long_got) == expected_stream(len(long_got)),
        }

        # 7. the modem closes the channel, the daemon must answer with UA
        before = len(self.frames)
        self.send(g.disc(3))
        self.pump(1.0)
        self.notes["disc_answer"] = [
            [f["dlci"], f["ctrl"]] for f in self.frames[before:]
            if f["dlci"] == 3]
        self.notes["links_after_disc"] = (
            sorted(os.listdir(RADIO)) if os.path.isdir(RADIO) else [])

        # 8. rild goes away
        try:
            os.close(self.rild_fd)
        except OSError:
            pass
        self.rild_fd = -1
        self.pump(1.0)

        # 8. stop the daemon
        self.proc.send_signal(signal.SIGTERM)
        for _ in range(40):
            if self.proc.poll() is not None:
                break
            self.pump(0.1)
        if self.proc.poll() is None:
            self.proc.kill()
            self.notes["killed"] = True
        self.pump(0.2)

    # -- observation ---------------------------------------------------
    def finish(self):
        try:
            self.proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=10)
        self.out.close()
        self.err.close()
        # nothing of this run may survive it
        try:
            os.killpg(os.getpgid(self.proc.pid), signal.SIGKILL)
        except OSError:
            pass
        # the log is a diagnostic; read its tail, bounded
        err = b""
        if os.path.exists(STDERR):
            with open(STDERR, "rb") as fh:
                fh.seek(0, os.SEEK_END)
                size = fh.tell()
                fh.seek(max(0, size - LOG_TAIL_BYTES))
                err = fh.read(LOG_TAIL_BYTES)
        if self.rild_fd >= 0:
            os.close(self.rild_fd)
            self.rild_fd = -1
        for fd in (self.master, self.slave):
            try:
                os.close(fd)
            except OSError:
                pass

        record = {}
        record["exit"] = self.proc.returncode
        record["at_lines"] = self.notes.get("at_lines", [])
        record["pty_names"] = self.notes.get("pty_names", [])
        record["ptys"] = self.notes.get("ptys", [])
        record["sabms"] = [list(x) for x in self.notes.get("sabms", [])]
        record["rild_to_modem"] = self.notes.get("rild_to_modem", [])
        record["modem_to_rild"] = self.notes.get("modem_to_rild", "")
        record["while_fc_on"] = self.notes.get("while_fc_on", [])
        record["after_bad_fcs"] = self.notes.get("after_bad_fcs", "")
        record["big_write"] = self.notes.get("big_write", [])
        record["disc_answer"] = self.notes.get("disc_answer", [])
        record["links_after_disc"] = self.notes.get("links_after_disc", [])
        record["after_fc_off"] = self.notes.get("after_fc_off", [])
        record["fc4_held"] = self.notes.get("fc4_held", [])
        record["fc4_released"] = self.notes.get("fc4_released", [])
        record["split5"] = self.notes.get("split5", b"")
        record["d3_while_fc4"] = self.notes.get("d3_while_fc4", [])
        record["cmd_echo"] = self.notes.get("cmd_echo", [])
        record["announced"] = self.notes.get("announced", False)
        record["stuck_burst"] = self.notes.get("stuck_burst", b"")
        record["stuck_written"] = self.notes.get("stuck_written", 0)
        record["stuck_dlc3"] = self.notes.get("stuck_dlc3", [])
        record["stuck_alive"] = self.notes.get("stuck_alive", False)
        record["stuck_stream_len"] = len(self.notes.get("stuck_stream", b""))
        record["stuck_stream_ok"] = is_frame_stream(self.notes.get("stuck_stream", b""))
        record["long"] = self.notes.get("long", {})
        for fd in self.extra.values():
            try:
                os.close(fd)
            except OSError:
                pass
        self.extra = {}
        for fd in self.stuck.values():
            try:
                os.close(fd)
            except OSError:
                pass
        self.stuck = {}
        record["frames"] = [[f["dlci"], f["ctrl"], f["data"].hex()]
                            for f in self.frames]
        record["fcs"] = all(f["fcs_ok"] and f["end_ok"] for f in self.frames)
        record["modem_stream"] = self.raw_from_daemon.hex()
        record["shim"] = self.shim_trace()
        record["shim_setup"] = setup_part(record["shim"])
        # The channel teardown in the stock daemon races its reader thread;
        # when that happens it reports a force-assert through these two
        # properties.  The race is outside the deterministic contract (the
        # teardown symlink count is treated the same way below), so those two
        # property writes are excluded from the comparison.
        record["properties"] = [
            line for line in record["shim"]
            if line.startswith("propset") and
            line not in ("propset ril.mux.report.case=1",
                         "propset ril.muxreport=1")]
        self.log = err.decode("latin-1").splitlines()
        return record

    def pty_links(self):
        out = []
        if not os.path.isdir(RADIO):
            return out
        for name in sorted(os.listdir(RADIO)):
            target = os.readlink(os.path.join(RADIO, name))
            out.append([name, normalise(target)])
        return out

    def shim_trace(self):
        if not os.path.exists(TRACE):
            return []
        lines = []
        for line in open(TRACE, encoding="latin-1").read().splitlines():
            if not line.strip():
                continue
            parts = line.split(" ", 1)
            if len(parts) != 2:
                continue
            body = parts[1]
            body = re.sub(r"^open \S+ -> ", "open modem -> ", body)
            if body.startswith("propget"):
                continue
            lines.append(normalise(body))
        return lines


def normalise(text):
    text = re.sub(r"/dev/pts/\d+", "/dev/pts/N", text)
    text = re.sub(r"/tmp/rig_\S+", "$RADIO", text)
    text = re.sub(re.escape(RADIO), "$RADIO", text)
    text = re.sub(r"flags=0x[0-9a-f]+ fd=-?\d+ errno=\d+",
                  lambda m: re.sub(r"fd=-?\d+", "fd=<n>", m.group(0)), text)
    text = re.sub(r"fd=\d+", "fd=<n>", text)
    text = re.sub(r"ret=-?\d+", "ret=<n>", text)
    return text


def collect_usage(binary, args=("-h",)):
    """Run the binary with -h and return its stderr, path-normalised."""
    proc = subprocess.run([RUN32, binary] + list(args), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=60)
    text = proc.stderr.decode("latin-1")
    text = text.replace(binary, "<prog>")
    text = "\n".join(line for line in text.splitlines()
                     if not line.startswith("libc: "))
    return text + "|exit=%d" % proc.returncode


def compare(stock, ours):
    results = []

    def case(name, ok, detail=""):
        results.append((name, ok, detail))

    case("exit status", stock["exit"] == ours["exit"],
         "stock=%r ours=%r" % (stock["exit"], ours["exit"]))
    case("usage text (-h, stderr)", stock["usage"] == ours["usage"],
         "stock=%r ours=%r" % (stock["usage"], ours["usage"]))
    case("usage text with -o (no argument, no crash)",
         stock["usage_o"] == ours["usage_o"] and
         "Output log to /tmp/gsm0710muxd.log [yes]" in stock["usage_o"],
         "stock=%r ours=%r" % (stock["usage_o"], ours["usage_o"]))
    case("usage text with -v 7", stock["usage_v"] == ours["usage_v"],
         "stock=%r ours=%r" % (stock["usage_v"], ours["usage_v"]))
    case("AT handshake lines", stock["at_lines"] == ours["at_lines"],
         "stock=%r ours=%r" % (stock["at_lines"], ours["at_lines"]))
    # The daemon's control-channel frames (DLC 0: SABM/UA/MSC) are asynchronous
    # with respect to data frames on the other DLCs - both daemons emit them from
    # a different point in their loop - so they are compared as a multiset, while
    # the per-channel data frames are compared in order.
    def split_frames(frames):
        # Repeated MSC flow-control updates follow the pty draining schedule;
        # the replacement buffers more than the stock daemon by design (SPEC
        # section 10), so compare the distinct control frames and their order
        # rather than the number of repetitions.
        ctrl = [f for f in frames if f[0] == 0]
        data = [f for f in frames if f[0] != 0]
        return data, sorted(set(tuple(x) for x in ctrl))

    sdata, sctrl = split_frames(stock["frames"])
    odata, octrl = split_frames(ours["frames"])
    case("27.010 frames sent to the modem", sdata == odata,
         "stock %d frames, ours %d: %r" % (len(sdata), len(odata),
                                           first_difference(sdata, odata)))
    case("27.010 control-channel frames (order free)", sctrl == octrl,
         "stock=%r ours=%r" % (sctrl, octrl))
    case("frame FCS and end flags", stock["fcs"] and ours["fcs"],
         "stock=%r ours=%r" % (stock["fcs"], ours["fcs"]))
    case("ptys created (names)", stock["pty_names"] == ours["pty_names"],
         "stock=%r ours=%r" % (stock["pty_names"], ours["pty_names"]))
    case("ptys created (symlink targets)", stock["ptys"] == ours["ptys"],
         "stock=%r ours=%r" % (stock["ptys"], ours["ptys"]))
    case("device operations while the mux comes up",
         stock["shim_setup"] == ours["shim_setup"],
         "first difference: %r" % (first_difference(stock["shim_setup"],
                                                    ours["shim_setup"]),))
    case("properties set", stock["properties"] == ours["properties"],
         "stock=%r ours=%r" % (stock["properties"], ours["properties"]))
    case("rild -> modem data", stock["rild_to_modem"] == ours["rild_to_modem"],
         "stock=%r ours=%r" % (stock["rild_to_modem"], ours["rild_to_modem"]))
    case("modem -> rild data", stock["modem_to_rild"] == ours["modem_to_rild"],
         "stock=%r ours=%r" % (stock["modem_to_rild"], ours["modem_to_rild"]))
    case("malformed frame dropped, next frame delivered",
         stock["after_bad_fcs"] == ours["after_bad_fcs"] and
         "4241444652414d450d" not in stock["after_bad_fcs"],
         "stock=%r ours=%r" % (stock["after_bad_fcs"], ours["after_bad_fcs"]))
    case("large pty write split at the 512-byte frame limit",
         stock["big_write"] == ours["big_write"] and
         stock["big_write"] == [512, 88],
         "stock=%r ours=%r" % (stock["big_write"], ours["big_write"]))
    case("DISC answered with UA",
         stock["disc_answer"] == ours["disc_answer"] and
         stock["disc_answer"] == [[3, g.UA | g.PF]],
         "stock=%r ours=%r" % (stock["disc_answer"], ours["disc_answer"]))
    case("flow control: nothing sent while FC on",
         stock["while_fc_on"] == ours["while_fc_on"] and
         stock["while_fc_on"] == [],
         "stock=%r ours=%r" % (stock["while_fc_on"], ours["while_fc_on"]))
    case("random split reads on a second channel (DLC 5)",
         stock["split5"] == ours["split5"] and
         len(stock["split5"]) == 2048,
         "stock=%d bytes ours=%d bytes" % (len(stock["split5"]),
                                           len(ours["split5"])))
    case("flow control on DLC 4 while DLC 3 transfers",
         stock["fc4_held"] == ours["fc4_held"] and
         stock["fc4_held"] == [] and
         stock["d3_while_fc4"] == ours["d3_while_fc4"] and
         stock["d3_while_fc4"] != [],
         "held=%r/%r d3=%r/%r" % (stock["fc4_held"], ours["fc4_held"],
                                  stock["d3_while_fc4"],
                                  ours["d3_while_fc4"]))
    case("flow control on DLC 4: released when it lifts",
         stock["fc4_released"] == ours["fc4_released"] and
         stock["fc4_released"] != [],
         "stock=%r ours=%r" % (stock["fc4_released"], ours["fc4_released"]))
    case("flow control: released data after FC off",
         stock["after_fc_off"] == ours["after_fc_off"],
         "stock=%r ours=%r" % (stock["after_fc_off"], ours["after_fc_off"]))
    case("PSC / FCON / 0x81 answered with the same information field",
         stock["cmd_echo"] == ours["cmd_echo"] and
         stock["cmd_echo"] == ["2103", "4103", "8103"],
         "stock=%r ours=%r" % (stock["cmd_echo"], ours["cmd_echo"]))
    case("the modem announcement brings the mux up",
         stock["announced"] and ours["announced"],
         "stock=%r ours=%r" % (stock["announced"], ours["announced"]))
    case("unread reader: the traffic accepted before the pty filled is kept",
         stock["stuck_burst"] == ours["stuck_burst"] and
         stock["stuck_burst"] == bytes(range(256)) * 2 * 8,
         "stock=%d bytes ours=%d bytes" % (len(stock["stuck_burst"]),
                                           len(ours["stuck_burst"])))
    case("unread reader: another channel is still served",
         stock["stuck_dlc3"] == ours["stuck_dlc3"] and
         stock["stuck_dlc3"] == ["41542b4353510d"],
         "stock=%r ours=%r" % (stock["stuck_dlc3"], ours["stuck_dlc3"]))
    case("unread reader: the daemon survives it",
         stock["stuck_alive"] == ours["stuck_alive"] and
         stock["stuck_alive"] and stock["exit"] == ours["exit"],
         "stock=%r/%r ours=%r/%r" % (stock["stuck_alive"], stock["exit"],
                                     ours["stuck_alive"], ours["exit"]))
    # How deep the daemon buffers behind a reader that does not read is its own
    # business (the stock keeps about one pty buffer more than we do), so the
    # depth is reported, not compared: what is compared is that everything it
    # does hand over is whole frames of the right content, in order.
    case("unread reader: what it does hand over is intact and in order",
         stock["stuck_stream_ok"] == ours["stuck_stream_ok"] and
         stock["stuck_stream_ok"] and
         stock["stuck_stream_len"] >= 8 * 512 and
         ours["stuck_stream_len"] >= 8 * 512,
         "stock=%d bytes ok=%r, ours=%d bytes ok=%r" %
         (stock["stuck_stream_len"], stock["stuck_stream_ok"],
          ours["stuck_stream_len"], ours["stuck_stream_ok"]))
    case("long transfer on one channel: every byte, in order",
         stock["long"] == ours["long"] and
         stock["long"].get("delivered") == stock["long"].get("want") and
         stock["long"].get("content_ok"),
         "stock=%r ours=%r" % (stock["long"], ours["long"]))
    # Emulated kernel/device answers: the first frame is the DLC-0 SABM with the
    # header-only FCS of the kernel table (address 03, control 3f, length 01 ->
    # fcs 1c), and every pty is opened as a non-blocking ptmx with the phone's
    # symlinks.
    case("emulated kernel: SABM frame header and FCS",
         "f9033f011cf9" in stock["modem_stream"] and
         "f9033f011cf9" in ours["modem_stream"],
         "stock=%r ours=%r" % ("f9033f011cf9" in stock["modem_stream"],
                               "f9033f011cf9" in ours["modem_stream"]))
    case("emulated kernel: twelve pty symlinks under /dev/radio",
         stock["pty_names"] == sorted(EXPECTED_PTYS.keys()) and
         ours["pty_names"] == sorted(EXPECTED_PTYS.keys()),
         "stock=%r ours=%r" % (stock["pty_names"], ours["pty_names"]))
    return results


def is_frame_stream(data, payload=None):
    """Is `data` a whole number of 512-byte frames of the same content?

    The unread-reader case writes one fixed 512-byte frame over and over, so
    whatever the daemon hands over must be that frame, whole, in order, from
    the beginning: a drop in the middle or a partial frame would show up here.
    """
    if payload is None:
        payload = bytes(range(256)) * 2
    if len(data) % len(payload):
        return False
    return all(data[i:i + len(payload)] == payload
               for i in range(0, len(data), len(payload)))


def setup_part(lines):
    """The shim trace up to the last symlink of the initial channel setup.

    The stock binary tears a channel down and re-creates it from a per-channel
    thread when the DLC is closed, so the number of unlink/symlink calls after
    the setup depends on thread scheduling; the setup itself does not.
    """
    seen = 0
    out = []
    for line in lines:
        out.append(line)
        if line.startswith("symlink"):
            seen += 1
            if seen >= 12:
                break
    return out


def first_difference(a, b):
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return (i, x, y)
    if len(a) != len(b):
        return (min(len(a), len(b)), a[len(b):], b[len(a):])
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--log", help="also write the full log here")
    ap.add_argument("--only", choices=["stock", "ours"],
                    help="run a single binary (not a differential run)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    out = []

    def emit(line=""):
        print(line)
        out.append(line)

    emit("gsm0710muxd differential test")
    emit("stock: %s" % STOCK)
    emit("ours:  %s" % os.path.join(OUT, "gsm0710muxd"))
    builds = build()
    emit("built shim, logshim and replacement in %s" % OUT)

    def one(label, binary):
        # -o toggles the "log to file" flag and takes no argument: the blob
        # prints "[yes]" and exits, and a parser that reads optarg for it
        # crashes before the usage text is complete.
        result = dict(usage=collect_usage(binary),
                      usage_o=collect_usage(binary, ["-o", "-h"]),
                      usage_v=collect_usage(binary, ["-v", "7", "-h"]))
        run = Rig(binary, builds, use_logshim=True)
        run.run_scenario()
        result.update(run.finish())
        emit("%s run: exit=%r, %d AT lines, %d frames, %d ptys" %
             (label, result["exit"], len(result["at_lines"]),
              len(result["frames"]), len(result["ptys"])))
        emit("   unread reader: %d bytes handed over, intact=%r" %
             (result["stuck_stream_len"], result["stuck_stream_ok"]))
        emit("   long transfer: %r" % (result["long"],))
        return result, run.log

    stock, stock_log = ({}, [])
    ours, ours_log = ({}, [])
    if args.only in (None, "stock"):
        stock, stock_log = one("stock", STOCK)
    if args.only in (None, "ours"):
        ours, ours_log = one("ours", builds["binary"])
    if args.only:
        return 0

    results = compare(stock, ours)
    emit("")
    for name, ok, detail in results:
        emit("%-4s %s" % ("PASS" if ok else "FAIL", name))
        if not ok or args.verbose:
            emit("       %s" % detail)

    failed = [r for r in results if not r[1]]
    emit("")
    emit("modem stream, stock: %s" % stock["modem_stream"])
    emit("modem stream, ours:  %s" % ours["modem_stream"])
    emit("")
    if failed:
        emit("RESULT: FAIL (%d of %d cases)" % (len(failed), len(results)))
    else:
        emit("RESULT: PASS (%d cases)" % len(results))

    if args.log:
        with open(args.log, "w", encoding="utf-8") as fh:
            fh.write("\n".join(out) + "\n")
            fh.write("\n--- stock daemon log (__android_log_buf_print) ---\n")
            fh.write("\n".join(stock_log) + "\n")
            fh.write("\n--- replacement daemon log (__android_log_buf_print) ---\n")
            fh.write("\n".join(ours_log) + "\n")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
