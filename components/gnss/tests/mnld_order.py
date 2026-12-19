#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the order of the device operations mnld performed.

Reads the shim log of one run (components/gnss/tests/mnld_shim.c) and asserts
the order the recording of the stock daemon shows: power on, chip device,
NMEA device, frames, stop frame, power off.  Prints one PASS/FAIL line per
check and exits non-zero if any fails.
"""
import sys


def main():
    lines = [l.rstrip('\n') for l in open(sys.argv[1])]

    def first(*needles):
        for i, l in enumerate(lines):
            if all(n in l for n in needles):
                return i
        return -1

    def last(*needles):
        found = -1
        for i, l in enumerate(lines):
            if all(n in l for n in needles):
                found = i
        return found

    pwr_on = first('sysfs write', 'pwrctl', ' 2')
    chip_open = first('open chip')
    nmea_open = first('open nmea')
    first_tx = first('tx cmd=')
    stop = last('tx cmd=05 plen=2')
    pwr_off = last('sysfs write', 'pwrctl', ' 0')
    state_off = last('sysfs write', 'state', ' 0')

    ioctls = [l.split()[-1] for l in lines if l.startswith('ioctl chip ')]

    checks = [
        ('pwrctl on before the chip device is opened',
         pwr_on >= 0 and chip_open >= 0 and pwr_on < chip_open),
        ('chip device before the NMEA device',
         chip_open >= 0 and nmea_open >= 0 and chip_open < nmea_open),
        ('NMEA device before the first frame',
         nmea_open >= 0 and first_tx >= 0 and nmea_open < first_tx),
        ('stop frame before power-down', stop >= 0 and pwr_off > stop),
        ('state off after power-down', state_off > pwr_off),
        ('the three numeric ioctls come first, in order 11, 10, 9',
         ioctls[:3] == ['11', '10', '9']),
    ]
    bad = 0
    for name, ok in checks:
        print(('PASS order %s' if ok else 'FAIL order %s') % name)
        if not ok:
            bad = 1
    return bad


if __name__ == '__main__':
    sys.exit(main())
