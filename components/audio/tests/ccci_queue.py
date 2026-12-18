#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Print the CCCI messages a HAL decided to send, in the order it decided it.

The message list of a call is the thing to compare, but neither the wire trace
nor the stock HAL's log is the whole list on its own:

  - the stock HAL's messenger keeps a send queue and writes one message per
    acknowledgement, so at the end of a scenario some messages are still queued;
    the log names them all, in order:
        SendMessageInQueue(), mModemIndex = 0, need ack message: 0x5aa,
            reserved param: 0x2f7105aa        <- a payload message: id arrives here
        SendMessageInQueue(), Send message(0x2f210000) to queue, count(2)
                                             <- a short message: the word itself
  - one message (the modem sampling rate, 0x2f10) is written without a queue
    line at all, so it is only in the wire trace.

So both are read: the wire order from the recorder's write lines, the queue
order from the log, and the answer is the wire followed by the part of the
queue the wire never covered.  The replacement logs one line per message it
sends ("ccci: queue 0x2f71 param 0x05aa len 1466"), so both sides come out of
this script in the same form.

usage: ccci_queue.py <side.raw.log> [side.ccci]
"""

import re
import sys

NEED_ACK = re.compile(r"need ack message: (0x[0-9a-f]+), reserved param: (0x[0-9a-f]+)")
SEND = re.compile(r"Send message\((0x[0-9a-f]+)\) to queue")
OURS = re.compile(r"ccci: queue (0x[0-9a-f]+) param (0x[0-9a-f]+)")
WIRE = re.compile(r"first=((?:[0-9a-f]{2} )+)")


def logged_queue(lines):
    """The queue order: the stock HAL's two log shapes plus our one."""
    out = []
    pending = None
    for line in lines:
        m = OURS.search(line)
        if m:
            out.append((int(m.group(1), 16), int(m.group(2), 16)))
            continue
        m = NEED_ACK.search(line)
        if m:
            if pending is not None:
                out.append(pending)
            word = int(m.group(2), 16) or int(m.group(1), 16)
            pending = (word >> 16, word & 0xFFFF)
            continue
        m = SEND.search(line)
        if m:
            word = int(m.group(1), 16)
            if word > 0xFFFF:
                entry = (word >> 16, word & 0xFFFF)
                if pending is not None and pending != entry:
                    out.append(pending)
                out.append(entry)
            elif pending is not None:
                out.append(pending)
            pending = None
    if pending is not None:
        out.append(pending)
    return out


def wire(path):
    """The messages that reached the port, from the recorder's write lines."""
    out = []
    with open(path, errors="replace") as trace:
        for line in trace:
            m = WIRE.search(line)
            if not m:
                continue
            b = bytes(int(x, 16) for x in m.group(1).split())
            d0 = int.from_bytes(b[0:4], "little")
            d1 = int.from_bytes(b[4:8], "little")
            d3 = int.from_bytes(b[12:16], "little")
            if d0 == 0xFFFFFFFF:
                out.append((d1 >> 16, d1 & 0xFFFF))
            else:
                out.append((d3 >> 16, d3 & 0xFFFF))
    return out


def merge(written, queued):
    """The wire, then whatever the queue still held behind it."""
    p = 0
    for msg in written:
        if p < len(queued) and queued[p] == msg:
            p += 1
    return written + queued[p:]


def main():
    if len(sys.argv) not in (2, 3):
        sys.stderr.write("usage: ccci_queue.py <raw log> [wire trace]\n")
        return 2
    with open(sys.argv[1], errors="replace") as log:
        queued = logged_queue(log)
    messages = merge(wire(sys.argv[2]), queued) if len(sys.argv) == 3 else queued
    for msg, param in messages:
        print("%#06x %#06x" % (msg, param))
    return 0


if __name__ == "__main__":
    sys.exit(main())
