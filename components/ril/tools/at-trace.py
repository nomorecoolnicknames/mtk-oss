#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Turn `strace -f -tt -x -s 4096` traces of rild into AT transcripts and
compare two of them command by command.

The RIL talks to the modem over the multiplexer channel nodes
`/dev/radio/{ptty,ptty2}{noti,cmd1..4}` and `/dev/radio/atci{1,2}`; the node
name says which SIM instance and which channel a file descriptor is.  A trace
of a running `rild` is therefore a complete record of the AT traffic, split
over channels and threads.  This script rebuilds, for each side:

  * one transcript per channel: every command the RIL wrote, every line the
    modem answered, which of those lines arrived with no command outstanding
    (an unsolicited result code), and the elapsed time of each;

  * a side-by-side comparison of the two sides' command streams: the start-up
    order, the whole stream with repeats, and a count table.

It reads the trace only.  It never writes a transcript into a repository: the
output of a real recording contains cell and SIM data.

Usage:
    components/ril/tools/at-trace.py all --stock STOCK_TRACE --open OPEN_TRACE -o OUT
    components/ril/tools/at-trace.py transcript TRACE -o OUT [--side NAME]

Exit status: 0 when the transcripts were produced (and, for `all`, when the
command streams are identical), 1 when `all` found a difference, 2 on a usage
or input error.
"""
import argparse
import difflib
import os
import re
import sys

# Trace line: "PID   HH:MM:SS.uuuuuu  body"
LINE_RE = re.compile(r"^(\d+)\s+(\d\d):(\d\d):(\d\d)\.(\d{6})\s+(.*)$")
UNFINISHED = "<unfinished ...>"
RESUMED_RE = re.compile(r"^<\.\.\. (\w+) resumed>(.*)$")
CALL_RE = re.compile(r"^(\w+)\((.*)$")
OPEN_RE = re.compile(r'^AT_FDCWD, "([^"]+)"')
RET_FD_RE = re.compile(r"\)\s*=\s*(\d+)\s*$")

# The multiplexer nodes, as the mux component names them.
NODE_RE = re.compile(r"^/dev/radio/(ptty2?)(noti|cmd[1-4]|)$|^/dev/radio/atci([12])$")

# A plain string argument of a traced call: "...." with C escapes.
STR_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def node_channel(path):
    """Channel name for a device path, or None if it is not a mux node."""
    if not path.startswith("/dev/radio/"):
        return None
    name = path[len("/dev/radio/"):]
    if name in ("pttynoti", "ptty2noti"):
        return ("sim1" if name == "pttynoti" else "sim2"), "noti"
    m = re.match(r"^ptty(cmd[1-4])$", name)
    if m:
        return "sim1", m.group(1)
    m = re.match(r"^ptty2(cmd[1-4])$", name)
    if m:
        return "sim2", m.group(1)
    if name == "atci1":
        return "sim1", "atci"
    if name == "atci2":
        return "sim2", "atci"
    return None


def unescape(text):
    """Decode a strace string argument (the parts strace escapes)."""
    out = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch != "\\":
            out.append(ch)
            i += 1
            continue
        nxt = text[i + 1]
        simple = {"n": "\n", "r": "\r", "t": "\t", "\\": "\\", '"': '"',
                  "0": "\0", "a": "\a", "b": "\b", "f": "\f", "v": "\v"}
        if nxt in simple:
            out.append(simple[nxt])
            i += 2
        elif nxt == "x":
            out.append(chr(int(text[i + 2:i + 4], 16)))
            i += 4
        else:
            out.append(nxt)
            i += 2
    return "".join(out)


def join_args(argtext):
    """String arguments of a traced write, concatenated in order."""
    return "".join(unescape(m.group(1)) for m in STR_RE.finditer(argtext))


def stamp(parts):
    hh, mm, ss, us = (int(x) for x in parts)
    return hh * 3600 + mm * 60 + ss + us / 1e6


class Event:
    __slots__ = ("t", "kind", "channel", "text", "fd")

    def __init__(self, t, kind, channel, text, fd):
        self.t = t
        self.kind = kind
        self.channel = channel
        self.text = text
        self.fd = fd


def read_trace(path):
    """Parse one trace into events on the mux channels, in time order."""
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            lines = handle.read().splitlines()
    except OSError as exc:
        sys.exit("at-trace: %s: %s" % (path, exc))

    # Straces show one unfinished syscall per thread; pair them up per thread.
    pending = {}
    calls = []          # (t, syscall, argtext, ret)
    for line in lines:
        m = LINE_RE.match(line)
        if not m:
            continue
        pid, t = m.group(1), stamp(m.group(2, 3, 4, 5))
        body = m.group(6)

        resumed = RESUMED_RE.match(body)
        if resumed:
            head = pending.pop(pid, None)
            if head is None:
                continue
            body = head + resumed.group(2)
            ret = None
            tail = re.search(r"\)\s*=\s*(-?\d+)", body)
            if tail:
                ret = int(tail.group(1))
            name = CALL_RE.match(body)
            if not name:
                continue
            calls.append((t, name.group(1), name.group(2), ret))
            continue

        if body.endswith(UNFINISHED):
            pending[pid] = body[: -len(UNFINISHED)]
            continue

        name = CALL_RE.match(body)
        if not name:
            continue
        ret = None
        tail = re.search(r"\)\s*=\s*(-?\d+)", body)
        if tail:
            ret = int(tail.group(1))
        calls.append((t, name.group(1), name.group(2), ret))

    calls.sort(key=lambda c: c[0])

    # The mux nodes are opened once each and written from several threads, so a
    # single descriptor table for the whole trace is enough: the threads of one
    # rild share it, and nothing else in the trace opens a mux node.
    fd_path = {}
    write_buf = {}
    read_buf = {}
    events = []
    for t, syscall, argtext, ret in calls:
        if syscall == "openat" and ret is not None and ret >= 0:
            m = OPEN_RE.match(argtext)
            if m:
                fd_path[ret] = m.group(1)
            continue
        if syscall == "close":
            try:
                fd = int(argtext.split(",")[0])
            except ValueError:
                continue
            fd_path.pop(fd, None)
            write_buf.pop(fd, None)
            read_buf.pop(fd, None)
            continue

        first = argtext.split(",")[0].strip()
        if not first.isdigit():
            continue
        fd = int(first)
        channel = node_channel(fd_path.get(fd, ""))
        if channel is None:
            continue
        if ret is None or ret < 0:
            continue

        if syscall == "write":
            data = join_args(argtext)
        elif syscall == "read":
            data = join_args(argtext)
        else:
            continue

        if syscall == "write":
            buf = write_buf.get(fd, "") + data
            while True:
                pos = buf.find("\r")
                if pos < 0:
                    break
                line = buf[:pos].replace("\n", "")
                buf = buf[pos + 1:]
                if line.strip():
                    events.append(Event(t, "cmd", channel, line, fd))
            write_buf[fd] = buf
        else:
            buf = read_buf.get(fd, "") + data
            while True:
                pos = buf.find("\n")
                if pos < 0:
                    break
                line = buf[:pos].rstrip("\r")
                buf = buf[pos + 1:]
                if line.strip():
                    events.append(Event(t, "line", channel, line, fd))
            read_buf[fd] = buf
    return events


FINAL = re.compile(r"^(OK|ERROR|NO CARRIER|NO ANSWER|BUSY|\+CME ERROR|\+CMS ERROR)")


def transcripts(events, outdir, side):
    """Write one transcript per channel and return {channel: [command]}."""
    if not events:
        sys.exit("at-trace: no AT traffic in the trace")
    t0 = events[0].t
    os.makedirs(outdir, exist_ok=True)

    per_channel = {}
    for ev in events:
        per_channel.setdefault(ev.channel, []).append(ev)

    streams = {}
    for channel in sorted(per_channel):
        sim, kind = channel
        lines = []
        open_cmd = None
        cmd_t = None
        commands = []
        for ev in per_channel[channel]:
            rel = ev.t - t0
            if ev.kind == "cmd":
                open_cmd = ev.text
                cmd_t = ev.t
                commands.append(ev.text)
                lines.append("%9.3f  CMD   %s" % (rel, ev.text))
            else:
                final = bool(FINAL.match(ev.text))
                if open_cmd is None:
                    tag = "URC  "
                elif final:
                    tag = "FINAL"
                else:
                    tag = "RESP "
                delta = ""
                if cmd_t is not None:
                    delta = " (+%.3f)" % (ev.t - cmd_t)
                lines.append("%9.3f  %s  %s%s" % (rel, tag, ev.text, delta))
                if final:
                    open_cmd = None
                    cmd_t = None
        header = "# %s %s/%s  (%d commands)\n" % (side, sim, kind, len(commands))
        path = os.path.join(outdir, "%s-%s.txt" % (sim, kind))
        with open(path, "w", encoding="utf-8") as handle:
            handle.write(header)
            handle.write("\n".join(lines))
            handle.write("\n")
        streams[channel] = commands
    return streams


def norm(cmd):
    """Command name plus what kind of argument it takes, for the comparison.

    The value of an argument is not part of the sequence; the shape of the call
    (query, set, test) is, because that is what the modem is asked to do.
    """
    name = cmd.strip()
    if name.endswith("?"):
        return name[:-1] + "?"
    if name.endswith("=?"):
        return name[:-2] + "=?"
    if "=" in name:
        return name.split("=", 1)[0] + "=<args>"
    return name


def first_order(cmds):
    seen = set()
    order = []
    for cmd in cmds:
        key = norm(cmd)
        if key not in seen:
            seen.add(key)
            order.append(key)
    return order


def side_by_side(left, right, width=46):
    """Rows of two sequences aligned with difflib."""
    rows = []
    matcher = difflib.SequenceMatcher(None, left, right, autojunk=False)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        span = max(i2 - i1, j2 - j1)
        for k in range(span):
            ltxt = left[i1 + k] if i1 + k < i2 else ""
            rtxt = right[j1 + k] if j1 + k < j2 else ""
            if tag == "equal":
                mark = "   "
            elif ltxt and rtxt:
                mark = " ~ "
            elif ltxt:
                mark = " < "
            else:
                mark = " > "
            rows.append("%s%-*s | %s" % (mark, width, ltxt[:width], rtxt[:width]))
    return rows


def compare(stock_streams, open_streams, outdir):
    """Write the side-by-side comparison; return True when they are equal."""
    same = True
    out = []
    channels = sorted(set(stock_streams) | set(open_streams))

    out.append("== start-up order (first use of each command, per channel) ==\n")
    for channel in channels:
        sim, kind = channel
        left = first_order(stock_streams.get(channel, []))
        right = first_order(open_streams.get(channel, []))
        out.append("-- %s/%s" % (sim, kind))
        rows = side_by_side(left, right)
        out.extend(rows)
        out.append("")
        if left != right:
            same = False

    out.append("\n== command counts ==\n")
    counts = {}
    for side, streams in (("stock", stock_streams), ("open", open_streams)):
        for channel, cmds in streams.items():
            for cmd in cmds:
                key = (channel, norm(cmd))
                counts.setdefault(key, [0, 0])
                counts[key][0 if side == "stock" else 1] += 1
    out.append("%-14s %-34s %6s %6s" % ("channel", "command", "stock", "open"))
    for (channel, name) in sorted(counts):
        left, right = counts[(channel, name)]
        flag = "" if left == right else "  <"
        out.append("%-14s %-34s %6d %6d%s"
                   % ("%s/%s" % channel, name, left, right, flag))
        if left != right:
            same = False

    out.append("\n== whole stream, in order ==\n")
    for channel in channels:
        sim, kind = channel
        left = [norm(c) for c in stock_streams.get(channel, [])]
        right = [norm(c) for c in open_streams.get(channel, [])]
        out.append("-- %s/%s" % (sim, kind))
        out.extend(side_by_side(left, right))
        out.append("")
        if left != right:
            same = False

    path = os.path.join(outdir, "diff-commands.txt")
    with open(path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(out))
        handle.write("\n")
    return same


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="cmd", required=True)

    one = sub.add_parser("transcript", help="transcripts for one trace")
    one.add_argument("trace")
    one.add_argument("-o", "--out", required=True)
    one.add_argument("--side", default="side")

    both = sub.add_parser("all", help="transcripts and comparison for two traces")
    both.add_argument("--stock", required=True)
    both.add_argument("--open", required=True)
    both.add_argument("-o", "--out", required=True)

    args = parser.parse_args(argv)

    if args.cmd == "transcript":
        events = read_trace(args.trace)
        transcripts(events, os.path.join(args.out, args.side), args.side)
        return 0

    stock_dir = os.path.join(args.out, "stock")
    open_dir = os.path.join(args.out, "open")
    stock = transcripts(read_trace(args.stock), stock_dir, "stock")
    opened = transcripts(read_trace(args.open), open_dir, "open")
    same = compare(stock, opened, args.out)
    print("at-trace: transcripts in %s, comparison in %s"
          % (args.out, os.path.join(args.out, "diff-commands.txt")))
    print("at-trace: command streams %s" % ("identical" if same else "differ"))
    return 0 if same else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
