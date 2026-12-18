#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""27.010 framing helpers for the fake modem side of the gsm0710muxd test.

The framing is what the stock binary implements (spec section 6), not the
textbook one:

    F9 | address | control | length | [information] | FCS | F9

The length octet is always present, the FCS covers the header only and sits
between the information field and the closing flag.
"""

FCS_TABLE = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = ((_c >> 1) ^ 0xE0) & 0xFF if _c & 1 else (_c >> 1) & 0xFF
    FCS_TABLE.append(_c)

INIT_FCS = 0xFF
SOF = 0xF9

SABM = 0x2F
UA = 0x63
DM = 0x0F
DISC = 0x43
UIH = 0xEF
UI = 0x03
PF = 0x10

CMD_MSC = 0xE3


def fcs(data, start=INIT_FCS):
    for b in data:
        start = FCS_TABLE[(start ^ b) & 0xFF]
    return (0xFF - start) & 0xFF


def frame(dlci, ctrl, payload=b""):
    addr = 0x03 | (dlci << 2)
    out = bytearray([SOF, addr, ctrl])
    n = len(payload)
    if n > 0x7F:
        out += bytes([(n << 1) & 0xFE, (n >> 7) & 0xFF])
    else:
        out += bytes([(n << 1) | 1])
    hdr_fcs = fcs(out[1:])
    out += payload
    out.append(hdr_fcs)
    out.append(SOF)
    return bytes(out)


def ua(dlci):
    return frame(dlci, UA | PF)


def dm(dlci):
    return frame(dlci, DM | PF)


def sabm(dlci):
    return frame(dlci, SABM | PF)


def disc(dlci):
    return frame(dlci, DISC | PF)


def uih(dlci, payload):
    return frame(dlci, UIH | PF, payload)


def msc(dlci, flow_off):
    """Modem status command the stock binary acts on (spec section 6.2).

    Four information octets: command, the EA-extended address the parser skips,
    the address of the DLC and the v.24 status whose bit 1 is the FC bit.
    """
    status = 0x02 if flow_off else 0x00
    return frame(0, UIH | PF,
                 bytes([CMD_MSC, 0x03 | (dlci << 2), 0x03 | (dlci << 2), status]))


class Parser:
    """Splits the modem byte stream into frames; reports FCS errors."""

    def __init__(self):
        self.buf = bytearray()

    def feed(self, data):
        self.buf += data
        out = []
        while True:
            while self.buf and self.buf[0] != SOF:
                self.buf.pop(0)
            if len(self.buf) < 4:
                return out
            if self.buf[1] == SOF:
                self.buf.pop(0)
                continue
            addr = self.buf[1]
            ctrl = self.buf[2]
            i = 3
            l0 = self.buf[i]
            if l0 & 1:
                length = l0 >> 1
                i += 1
            else:
                if len(self.buf) < i + 2:
                    return out
                length = (l0 >> 1) | (self.buf[i + 1] << 7)
                i += 2
            need = i + length + 2
            if len(self.buf) < need:
                return out
            payload = bytes(self.buf[i:i + length])
            got = self.buf[i + length]
            want = fcs(self.buf[1:i])
            end = self.buf[i + length + 1]
            out.append(dict(dlci=addr >> 2, addr=addr, ctrl=ctrl, len=length,
                            data=payload, fcs_ok=(got == want),
                            end_ok=(end == SOF)))
            del self.buf[:need]
