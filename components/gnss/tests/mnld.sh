#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# mnld tests: run the open daemon under qemu-arm against an emulated
# /dev/stpgps (tests/mnld_shim.c) that answers every frame with a synthetic
# chip stream, then compare what it sent, what it wrote to /dev/gps and the
# order of its device operations with the recorded stock daemon.
#   tests/mnld.sh <outdir>
# Exits non-zero on any difference.
#
# tests/mnld_tx_expected.txt is the frame structure the recording shows on
# /dev/stpgps, as command id and payload size only: 08/106 for the start-up
# configuration, the engine download in 1402-byte fragments (the recording
# splits 61440 bytes into 45 fragments, two of them half-size mid-transfer; a
# plain fixed-size split gives 44, the one difference in that file), the
# post-download 05/5, the 1 Hz cycle (00/4, 01/17, 03/2, 03/94, 08/10, 1c/0,
# 05/2) twice, and the 05/2 stop.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
OUT=${1:?usage: mnld.sh <outdir>}
: "${ARMCC:=$REPO/tools/emu/armcc}" "${RUN32:=$REPO/tools/emu/run32}"
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
SRC=$COMP/src
WORK=$OUT/run
rm -rf "$WORK"
mkdir -p "$WORK/data/gps" "$WORK/nvram" "$WORK/sock" "$WORK/sysfs"

FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

# --- build ------------------------------------------------------------
INC=(-I"$SRC" -I"$SRC/mnld" -I"$REPO/common/config")
"$ARMCC" "${INC[@]}" -std=c11 -Wall -Werror -Wno-unused-parameter \
    "$SRC/chip_stream.c" "$SRC/ephemeris.c" "$SRC/pvt.c" \
    "$SRC/mnld/mnld_main.c" "$SRC/mnld/mnld_chip.c" "$SRC/mnld/mnld_hal.c" \
    "$SRC/mnld/mnld_nmea.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/mnld" -llog || exit 1
"$ARMCC" --so "${INC[@]}" -std=c11 -Wall -Werror -Wno-unused-parameter \
    "$HERE/mnld_shim.c" "$SRC/chip_stream.c" \
    -o "$OUT/mnld_shim.so" -llog || exit 1
"$ARMCC" "${INC[@]}" -std=c11 -Wall -Werror \
    "$HERE/mnldcheck.c" "$SRC/chip_stream.c" -o "$OUT/mnldcheck" || exit 1

# --- the world the daemon runs in -------------------------------------
# Synthetic values only: the NVRAM record, the calibration block, the cached
# navigation files and the download image are generated here, never recorded.
python3 - "$WORK" <<'PY'
import os, sys
work = sys.argv[1]
os.makedirs(work + '/data/gps', exist_ok=True)
os.makedirs(work + '/nvram', exist_ok=True)
os.makedirs(work + '/sock', exist_ok=True)

# 52-byte GPS NVRAM record, field 0 = device path, tcxo fields nonzero.
rec = bytearray(52)
path = b'/dev/stpgps\x00'
rec[0:len(path)] = path
rec[0x18:0x1c] = (26000000).to_bytes(4, 'little')
open(work + '/nvram/GPS', 'wb').write(bytes(rec))
open(work + '/nvram/EL6N_000', 'wb').write(bytes(range(16)))

# Cached navigation data: ARC.BIN's three records, and two model files.
open(work + '/data/gps/ARC.BIN', 'wb').write(bytes((i * 5) & 0xFF for i in range(64)))
open(work + '/data/gps/mtkgps.dat', 'wb').write(bytes((i * 3) & 0xFF for i in range(28960)))
open(work + '/data/gps/cache.dat', 'wb').write(bytes((i * 7) & 0xFF for i in range(28960)))

# Engine download image: 61440 bytes, the size the recording transfers.
open(work + '/download.bin', 'wb').write(bytes((i * 11 + 1) & 0xFF for i in range(61440)))

conf = """# Test configuration for the mnld harness.
chip.dev = /dev/stpgps
nmea.dev = /dev/gps
chip.pwrctl = /sys/class/gpsdrv/gps/pwrctl
chip.state = /sys/class/gpsdrv/gps/state
chip.nvram = {work}/nvram/GPS
chip.calib = {work}/nvram/EL6N_000
data.dir = {work}/data/gps
hal.socket_dir = {work}/sock
agps.socket_dir = {work}/sock
chip.download_file = {work}/download.bin
chip.ticks_max = 2
chip.tick_ms = 100

log.verbose = 1
""".format(work=work)
open(work + '/gnss.conf', 'w').write(conf)
PY
[ -f "$WORK/gnss.conf" ] || { echo "world setup failed"; exit 1; }

# --- run --------------------------------------------------------------
# The HAL side: connect to hal2mnld just before start, so the daemon has a peer
# to answer, then send the 1-byte start code.
rm -f "$WORK/shim.log" "$WORK/tx.bin" "$WORK/nmea.txt"
(
    for _ in $(seq 1 100); do
        [ -S "$WORK/sock/hal2mnld" ] && break
        sleep 0.05
    done
    python3 - "$WORK" <<'PY'
import os, socket, sys, time
sock_path = sys.argv[1] + '/sock/hal2mnld'
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
try:
    s.sendto(b'\x00', sock_path)   # init
    s.sendto(b'\x03', sock_path)   # start
    # One message with the id in the first word, as the recording's HAL sends
    # it (0x84 = agps_set_server, type 1, one string): the daemon must accept
    # and log it without disturbing the session.
    host = b'supl.example.com\x00'
    msg = (0x84).to_bytes(4, 'little') + (1).to_bytes(4, 'little')
    msg += len(host).to_bytes(4, 'little') + host
    s.sendto(msg, sock_path)
except OSError:
    pass
PY
) &
HAL_PID=$!

LD_PRELOAD_SET="LD_PRELOAD=$OUT/mnld_shim.so"
MNLD_SHIM_DIR=$WORK MNLD_SHIM_CHIP=/dev/stpgps MNLD_SHIM_NMEA=/dev/gps \
    "$RUN32" -E "$LD_PRELOAD_SET" -E MNLD_SHIM_DIR="$WORK" \
    -E MNLD_SHIM_CHIP=/dev/stpgps -E MNLD_SHIM_NMEA=/dev/gps \
    "$OUT/mnld" -c "$WORK/gnss.conf" > "$WORK/mnld.out" 2>&1
RC=$?
wait $HAL_PID 2>/dev/null
[ $RC -eq 0 ] || fail "mnld exited with $RC (see $WORK/mnld.out)"

# --- compare ----------------------------------------------------------
if [ ! -s "$WORK/tx.bin" ]; then
    fail "no chip traffic captured"
else
    "$RUN32" "$OUT/mnldcheck" tx "$WORK/tx.bin" > "$WORK/tx.structure" 2>&1
    if diff -u "$HERE/mnld_tx_expected.txt" "$WORK/tx.structure" > "$WORK/tx.diff" 2>&1
    then
        pass "chip frames: ids, order and sizes match the recorded structure"
    else
        fail "chip frame structure differs (see $WORK/tx.diff)"
        head -40 "$WORK/tx.diff"
    fi
fi

"$RUN32" "$OUT/mnldcheck" nmea "$WORK/nmea.txt" > "$WORK/nmea.structure" 2>&1
head -8 "$WORK/nmea.structure" > "$WORK/nmea.first"
if diff -u "$HERE/mnld_nmea_expected.txt" "$WORK/nmea.first" > "$WORK/nmea.diff" 2>&1
then
    pass "NMEA: sentence set and order match the recording"
else
    fail "NMEA sentences differ (see $WORK/nmea.diff)"
    cat "$WORK/nmea.diff"
fi

# Order of the device operations, from the shim log: power on first, the
# numeric ioctls before any frame, the NMEA device before the first frame, and
# power down last.
grep -q 'sysfs write .*pwrctl 2' "$WORK/shim.log" &&
    pass "power: pwrctl on written" || fail "power: pwrctl on never written"
grep -q 'sysfs write .*state 2' "$WORK/shim.log" &&
    pass "state: state on written" || fail "state: state on never written"

# The values the kernel returns for the three numeric ioctls, as recorded.
for pair in "co_clock = 3" "rtc_flag = 0" "efuse = 1"; do
    if grep -q "chip ioctl $pair" "$WORK/mnld.out"; then
        pass "ioctl value: $pair"
    else
        fail "ioctl value: expected \"$pair\" in $WORK/mnld.out"
    fi
done

# The HAL's second encoding (an id in the first word) must be accepted too.
if grep -q 'hal: message id=0x84' "$WORK/mnld.out"; then
    pass "hal: message with an id in the first word accepted"
else
    fail "hal: the 0x84 message was not handled"
fi

# The order of operations the recording shows, checked on the shim log.
python3 "$HERE/mnld_order.py" "$WORK/shim.log" || FAIL=1

if [ $FAIL -ne 0 ]; then
    echo "mnld tests FAILED (work dir $WORK)"
    exit 1
fi
echo "mnld tests PASS"
exit 0
