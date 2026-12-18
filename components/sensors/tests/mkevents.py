#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the input_event stream the accelerometer driver queues.

The stream follows acc_data_report() (drivers/misc/mediatek/accelerometer/
accel.c:666-680, inc/accel.h:40-46) and the input core's filtering: unchanged
EV_ABS values are not queued (drivers/input/input.c:241-248) and EV_REL values
of zero are not queued (drivers/input/input.c:314-316). The status byte is the
driver's SENSOR_STATUS_ACCURACY_MEDIUM (mir3da_cust.c:1435, hwmsen_dev.h:25).

usage: mkevents.py --platform <sensors_kernel.h> [--config sensors.conf] --all <outdir>
       mkevents.py --platform <sensors_kernel.h> [--config sensors.conf] <scenario> <out.bin>
"""

import argparse
import os
import struct
import sys

sys.dont_write_bytecode = True

from mkfixtures import apply_config, parse_header  # noqa: E402

ABI_NAMES = (
    "SENSORS_EV_SYN", "SENSORS_EV_REL", "SENSORS_EV_ABS",
    "SENSORS_ABS_X", "SENSORS_ABS_Y", "SENSORS_ABS_Z", "SENSORS_ABS_WHEEL",
    "SENSORS_REL_X", "SENSORS_REL_HWHEEL", "SENSORS_REL_DIAL",
    "SENSORS_INPUT_EVENT_SIZE",
)


class Device:
    """The input core's view of the accelerometer's event queue."""

    def __init__(self, abi):
        self.abi = abi
        self.last = {}
        self.out = bytearray()
        self.n = 0

    def _emit(self, type_, code, value):
        self.out += struct.pack("<iiHHi", 0, 0, type_, code, value)
        self.n += 1

    def report(self, x, y, z, status, nt):
        abi = self.abi
        for code, value in ((abi["SENSORS_ABS_X"], x), (abi["SENSORS_ABS_Y"], y),
                            (abi["SENSORS_ABS_Z"], z), (abi["SENSORS_ABS_WHEEL"], status)):
            if self.last.get(code) == value:
                continue
            self.last[code] = value
            self._emit(abi["SENSORS_EV_ABS"], code, value)
        for code, value in ((abi["SENSORS_REL_X"], 1),
                            (abi["SENSORS_REL_HWHEEL"], (nt >> 32) & 0xFFFFFFFF),
                            (abi["SENSORS_REL_DIAL"], nt & 0xFFFFFFFF)):
            if value == 0:
                continue
            self._emit(abi["SENSORS_EV_REL"], code, value)
        self._emit(abi["SENSORS_EV_SYN"], 0, 0)


def stream(samples, status, abi):
    dev = Device(abi)
    for i, (x, y, z) in enumerate(samples):
        dev.report(x, y, z, status, 1000000000 + i * 20000000)
    return bytes(dev.out)


# Sample triples are milli-g (mir3da_get_data / accel.c:666-680 scale); the
# driver publishes them with its fixed vendor divider and status.
SCENARIOS = {
    # A phone lying still: only the first sample changes an axis.
    "still": [(40, -80, 1000)] * 4,
    "lying": [(40, -80, 1000)] * 40,
    # Every axis changes each sample.
    "moving": [(40, -80, 1000), (125, -250, 980), (500, -500, 700),
               (-1000, 20, 5), (-40, 80, -1000)],
    # One axis changes while the other two stay at their cached values.
    "oneaxis": [(40, -80, 1000), (400, -80, 1000), (-400, -80, 1000),
                (40, -80, 1000)],
    # Six samples queued at once for a count-limited poll().
    "burst": [(40, -80, 1000), (80, -160, 990), (120, -240, 980),
              (160, -320, 970), (200, -400, 960), (240, -480, 950)],
    # One sample, for poll() inside the 350 ms enable window.
    "gate": [(40, -80, 1000)],
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--platform", required=True)
    parser.add_argument("--config")
    parser.add_argument("--all", dest="all_dir")
    parser.add_argument("scenario", nargs="?")
    parser.add_argument("out", nargs="?")
    args = parser.parse_args()

    try:
        headers = parse_header(args.platform)
        apply_config(headers, args.config)
        status = int(headers["SENSORS_ACC_STATUS_MEDIUM"], 0)
        abi = {name: int(headers[name], 0) for name in ABI_NAMES}
    except (OSError, KeyError, ValueError) as exc:
        sys.stderr.write("mkevents: %s\n" % exc)
        return 2

    if args.all_dir:
        os.makedirs(args.all_dir, exist_ok=True)
        for name in SCENARIOS:
            path = os.path.join(args.all_dir, "events.%s.bin" % name)
            with open(path, "wb") as fp:
                fp.write(stream(SCENARIOS[name], status, abi))
            print("%s: %s" % (name, path))
        return 0

    if not args.scenario or args.scenario not in SCENARIOS or not args.out:
        sys.stderr.write("mkevents: unknown scenario %r\n" % args.scenario)
        return 2
    with open(args.out, "wb") as fp:
        fp.write(stream(SCENARIOS[args.scenario], status, abi))
    return 0


if __name__ == "__main__":
    sys.exit(main())
