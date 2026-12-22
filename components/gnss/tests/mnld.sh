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
# /dev/stpgps, as command id and payload size only: 08/106, the download in 45
# fragments (chunk 17 in halves), 05/5, the engine start burst, two cycles with
# 08/2 after the first, and the 05/2 stop.  Payload bytes are checked against
# the stock daemon by tests/mnld_diff.sh.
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
INC=(-I"$SRC" -I"$SRC/mnld" -I"$REPO/common/config" -I"$REPO/common/blob" -I"${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}")
"$ARMCC" "${INC[@]}" -std=c11 -Wall -Werror -Wno-unused-parameter \
    "$SRC/chip_stream.c" "$SRC/ephemeris.c" "$SRC/pvt.c" "$SRC/gnss_fix.c" "$REPO/common/blob/mtkoss_blob.c" \
    "$SRC/mnld/mnld_main.c" "$SRC/mnld/mnld_chip.c" "$SRC/mnld/mnld_frames.c" "$SRC/mnld/mnld_hal.c" \
    "$SRC/mnld/mnld_nmea.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/mnld" -llog -lcutils -lm || exit 1
"$ARMCC" --so "${INC[@]}" -I"$HERE" -std=c11 -Wall -Werror -Wno-unused-parameter \
    "$HERE/mnld_shim.c" "$HERE/sky.c" "$SRC/chip_stream.c" "$SRC/ephemeris.c" \
    -o "$OUT/mnld_shim.so" -llog -lm || exit 1
"$ARMCC" "${INC[@]}" -std=c11 -Wall -Werror \
    "$HERE/mnldcheck.c" "$SRC/chip_stream.c" -o "$OUT/mnldcheck" || exit 1

# --- the world the daemon runs in -------------------------------------
# Synthetic values only: the NVRAM record, the calibration block, the cached
# navigation files and the download image are generated here, never recorded.
make_world() { # <work dir> <ticks>
python3 - "$1" "$2" <<'PY'
import hashlib, os, sys
work = sys.argv[1]
ticks = int(sys.argv[2])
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
# It sits at an offset inside a bigger file, as in the stock library, and
# the daemon checks its hash.  Chunk 17 gets 20 extra 0xAA bytes, so the
# daemon must split it in halves, as libmnl splits the phone's chunk 17.
image = bytearray((i * 11 + 1) & 0xFF for i in range(61440))
for k in range(20):
    image[16 * 1400 + 60 * k + 3] = 0xAA
image = bytes(image)
esc = [sum(1 for b in image[c * 1400:(c + 1) * 1400] if b in (0xAA, 0xDE)) for c in range(44)]
assert [c for c in range(44) if esc[c] >= 14] == [16], esc

# Configuration tables in libmnl's layout (made-up numbers): rows, clock
# thresholds, the listed clocks, three small tables; the image header sits right before the image.
import struct
tab = bytearray((i * 7 + 3) & 0xFF for i in range(720))
tab += struct.pack('<10I', 10000000, 13000000, 15000000, 18000000, 22000000,
                   26000000, 30000000, 36000000, 44000000, 48000000)
tab += struct.pack('<5f', 26000000.0, 13000000.0, 30000000.0, 15000000.0, 18000000.0)
tab += struct.pack('<15H', *range(101, 116))
assert len(tab) == 810
head = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88])
svo = bytes((i * 5) % 32 + 1 for i in range(32))
open(work + '/download.bin', 'wb').write(bytes(92) + head + image + bytes(50) + tab + svo)
image_sha = hashlib.sha256(image).hexdigest()
tab_sha = hashlib.sha256(tab).hexdigest()
svo_sha = hashlib.sha256(svo).hexdigest()
tab_off = 100 + len(image) + 50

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
chip.download_offset = 100
chip.download_size = 61440
chip.download_sha256 = {image_sha}
chip.config_table_offset = {tab_off}
chip.config_table_sha256 = {tab_sha}
chip.sv_order_offset = {svo_off}
chip.sv_order_sha256 = {svo_sha}
chip.id = 0x0321
chip.ticks_max = {ticks}
chip.tick_ms = 100

log.verbose = 1
""".format(work=work, ticks=ticks, image_sha=image_sha, tab_off=tab_off,
           tab_sha=tab_sha, svo_off=tab_off + 810, svo_sha=svo_sha)
open(work + '/gnss.conf', 'w').write(conf)
PY
[ -f "$1/gnss.conf" ] || { echo "world setup failed"; exit 1; }
}
make_world "$WORK" 2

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

# --- the made-up sky ----------------------------------------------------
# Second run: the emulated chip tracks the made-up sky of tests/sky.c (a made-up
# receiver at 30.25 N 20.5 E, 100 m, and made-up orbits).  The daemon must
# decode the channels and navigation words, fix, and write that position.
SKY=$OUT/sky
rm -rf "$SKY"
mkdir -p "$SKY/data/gps" "$SKY/nvram" "$SKY/sock" "$SKY/sysfs"
make_world "$SKY" 6
(
    for _ in $(seq 1 100); do
        [ -S "$SKY/sock/hal2mnld" ] && break
        sleep 0.05
    done
    python3 -c '
import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
try:
    s.sendto(b"\x00", sys.argv[1]); s.sendto(b"\x03", sys.argv[1])
except OSError:
    pass' "$SKY/sock/hal2mnld"
) &
HAL_PID=$!
MNLD_SHIM_DIR=$SKY MNLD_SHIM_CHIP=/dev/stpgps MNLD_SHIM_NMEA=/dev/gps MNLD_SHIM_SKY=1 \
    "$RUN32" -E "$LD_PRELOAD_SET" -E MNLD_SHIM_DIR="$SKY" \
    -E MNLD_SHIM_CHIP=/dev/stpgps -E MNLD_SHIM_NMEA=/dev/gps -E MNLD_SHIM_SKY=1 \
    "$OUT/mnld" -c "$SKY/gnss.conf" > "$SKY/mnld.out" 2>&1
RC=$?
wait $HAL_PID 2>/dev/null
[ $RC -eq 0 ] || fail "sky: mnld exited with $RC (see $SKY/mnld.out)"
if grep -q 'epoch tick=.* fix=1' "$SKY/mnld.out"; then
    pass "sky: epochs decoded and solved"
else
    fail "sky: no epoch solved (see $SKY/mnld.out)"
fi
if python3 - "$SKY/nmea.txt" <<'PY'
import sys
gga = [l.split(',') for l in open(sys.argv[1], errors='replace') if l.startswith('$GNGGA')]
rmc = [l.split(',') for l in open(sys.argv[1], errors='replace') if l.startswith('$GNRMC')]
fix = [f for f in gga if f[6] == '1']
if not fix:
    sys.exit('no GGA with a fix')
for f in fix:
    lat = int(f[2][:2]) + float(f[2][2:]) / 60
    lon = int(f[4][:3]) + float(f[4][3:]) / 60
    if f[3] != 'N' or f[5] != 'E' or abs(lat - 30.25) > 2e-5 or abs(lon - 20.5) > 2e-5:
        sys.exit('GGA position %s %s %s %s' % (f[2], f[3], f[4], f[5]))
    if abs(float(f[9]) - 100.0) > 2.0 or int(f[7]) < 4:
        sys.exit('GGA altitude/satellites %s %s' % (f[9], f[7]))
if not any(r[2] == 'A' for r in rmc):
    sys.exit('no RMC with status A')
PY
then
    pass "sky: GGA/RMC carry the made-up position"
else
    fail "sky: NMEA does not carry the made-up position (see $SKY/nmea.txt)"
fi

if [ $FAIL -ne 0 ]; then
    echo "mnld tests FAILED (work dir $WORK)"
    exit 1
fi
echo "mnld tests PASS"
exit 0
