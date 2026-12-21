#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test: the stock mnld + libmnl.so and the open daemon, each run
# under run32 with tests/stock_shim.c, so both see the same synthetic NVRAM
# record, synthetic chip and date.  The frames from the start to the first
# 08/2 must be equal byte for byte, except the time field of 01/17 (bytes
# 11..14), which must agree within 3 s.  More NVRAM records compare 08/106.
# The daemon reads the image and tables from the sysroot's libmnl.so, at the
# offsets devices/ctyon-ct07/gnss/gnss.conf names; nothing of it is stored.
#   tests/mnld_diff.sh <outdir>
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
OUT=${1:?usage: mnld_diff.sh <outdir>}
: "${ARMCC:=$REPO/tools/emu/armcc}" "${RUN32:=$REPO/tools/emu/run32}"
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
SRC=$COMP/src
LIB=${MTKOSS_SYSROOT:-}/system/lib/libmnl.so
STOCK=${MTKOSS_SYSROOT:-}/system/xbin/mnld
DEVCONF=$REPO/devices/ctyon-ct07/gnss/gnss.conf
EPOCH=1798761600   # 2027-01-01 00:00:00 UTC, a made-up test date
TICK0=7            # receiver tick in the synthetic chip's first 0x2c

FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

if [ ! -f "$LIB" ] || [ ! -f "$STOCK" ]; then
    fail "diff: stock mnld or libmnl.so missing under MTKOSS_SYSROOT"
    exit 1
fi

# --- build ------------------------------------------------------------
# The shim finds its run directory through the $OUT/cur link, set per run.
INC=(-I"$SRC" -I"$SRC/mnld" -I"$REPO/common/config" -I"$REPO/common/blob" -I"${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}")
"$ARMCC" "${INC[@]}" -std=c11 -Wall -Werror -Wno-unused-parameter \
    "$SRC/chip_stream.c" "$SRC/ephemeris.c" "$SRC/pvt.c" "$SRC/gnss_fix.c" "$REPO/common/blob/mtkoss_blob.c" \
    "$SRC/mnld/mnld_main.c" "$SRC/mnld/mnld_chip.c" "$SRC/mnld/mnld_frames.c" \
    "$SRC/mnld/mnld_hal.c" "$SRC/mnld/mnld_nmea.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/mnld" -llog -lm || exit 1
"$ARMCC" --so -I"$SRC" -DSHIM_DIR=\""$OUT/cur"\" "$HERE/stock_shim.c" "$SRC/chip_stream.c" \
    -o "$OUT/stock_shim.so" -llog || exit 1

# --- one run ------------------------------------------------------------
# run <name> <stock|open> <seconds> <tcxo_hz> <lna_mode> <ticks>
run() {
    local D=$OUT/$1 WHO=$2 SECS=$3
    rm -rf "$D"
    local R=$D/root
    mkdir -p "$R/data/misc/gps" "$R/data/gps_mnl" "$R/data/agps_supl" \
        "$R/data/nvram/md/NVRAM/CALIBRAT" "$R/sys/class/gpsdrv/gps" "$R/sys/class/BOOT/BOOT/boot"
    for f in pwrctl state status suspend pwrsave; do : > "$R/sys/class/gpsdrv/gps/$f"; done
    printf '0\n' > "$R/sys/class/BOOT/BOOT/boot/boot_mode"
    printf '%s' "$EPOCH" > "$D/epoch"
    printf '%s' "$TICK0" > "$D/tick0"
    printf '0x0321' > "$D/chipid"
    python3 - "$D" "$4" "$5" "$6" "$LIB" "$DEVCONF" <<'PY'
import sys
d, hz, lna, ticks, lib, devconf = sys.argv[1:7]
# Synthetic 52-byte GPS record: device path, TCXO frequency, LNA mode.
rec = bytearray(52)
p = b'/dev/stpgps\0'
rec[0:len(p)] = p
rec[0x18:0x1c] = int(hz).to_bytes(4, 'little')
rec[0x21] = int(lna)
open(d + '/GPS', 'wb').write(bytes(rec))
open(d + '/root/data/nvram/md/NVRAM/CALIBRAT/EL6N_000', 'wb').write(bytes(16))
keys = {}
for line in open(devconf):
    line = line.split('#')[0].strip()
    if '=' in line:
        k, v = [x.strip() for x in line.split('=', 1)]
        keys[k] = v
conf = ['chip.nvram = %s/GPS' % d,
        'chip.calib = %s/root/data/nvram/md/NVRAM/CALIBRAT/EL6N_000' % d,
        'chip.download_file = ' + lib,
        'chip.ticks_max = ' + ticks, 'chip.tick_ms = 1000', 'log.verbose = 1']
for k in ('chip.download_offset', 'chip.download_size', 'chip.download_sha256',
          'chip.config_table_offset', 'chip.config_table_sha256',
          'chip.sv_order_offset', 'chip.sv_order_sha256', 'chip.id'):
    if k in keys:
        conf.append('%s = %s' % (k, keys[k]))
open(d + '/gnss.conf', 'w').write('\n'.join(conf) + '\n')
PY
    ln -sfn "$D" "$OUT/cur"
    # The HAL side: the init and start codes the HAL sends.
    (
        for _ in $(seq 1 200); do
            [ -S "$R/data/gps_mnl/hal2mnld" ] && break
            sleep 0.05
        done
        python3 - "$R/data/gps_mnl" <<'PY'
import os, socket, sys, time
d = sys.argv[1]
h = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
try:
    os.unlink(d + '/mnld2hal')
except OSError:
    pass
h.bind(d + '/mnld2hal')
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
time.sleep(0.5)
try:
    s.sendto(b'\x00', d + '/hal2mnld')
    s.sendto(b'\x03', d + '/hal2mnld')
except OSError:
    pass
time.sleep(30)
PY
    ) &
    local HP=$!
    # The stock daemon runs until killed; the subshell keeps the shell quiet.
    if [ "$WHO" = stock ]; then
        (timeout -s KILL "$SECS" "$RUN32" -E LD_PRELOAD="$OUT/stock_shim.so" "$STOCK" \
            > "$D/mnld.out" 2>&1; true) 2>/dev/null
    else
        (timeout -s KILL "$SECS" "$RUN32" -E LD_PRELOAD="$OUT/stock_shim.so" "$OUT/mnld" \
            -c "$D/gnss.conf" > "$D/mnld.out" 2>&1; true) 2>/dev/null
    fi
    kill $HP 2>/dev/null
    wait $HP 2>/dev/null
}

# compare <stock dir> <open dir> <full|cfg> <label>
compare() {
    python3 - "$OUT/$1/tx.log" "$OUT/$2/tx.log" "$3" <<'PY'
import sys

def frames(path):
    out = []
    try:
        for line in open(path):
            f = line.split()
            if len(f) >= 3 and f[1] == 'tx':
                out.append((f[2], f[3] if len(f) > 3 else ''))
    except OSError:
        pass
    return out

def window(fr):
    for i, (k, _) in enumerate(fr):
        if k == '08/2':
            return fr[:i + 1]
    return fr

def tow(h):
    p = bytes.fromhex(h)[11:15]
    return p[1] << 24 | p[0] << 16 | p[3] << 8 | p[2]

stock, mine, mode = frames(sys.argv[1]), frames(sys.argv[2]), sys.argv[3]
if mode == 'cfg':
    a = [x for x in stock if x[0] == '08/106'][:1]
    b = [x for x in mine if x[0] == '08/106'][:1]
    if not a or not b:
        sys.exit('no 08/106 (stock %d, open %d)' % (len(a), len(b)))
    if a != b:
        sys.exit('08/106 differs:\n stock %s\n open  %s' % (a[0][1], b[0][1]))
    sys.exit(0)
a, b = window(stock), window(mine)
if not a or a[-1][0] != '08/2' or not b or b[-1][0] != '08/2':
    sys.exit('no 08/2 in the window (stock %d frames, open %d)' % (len(a), len(b)))
bad = []
for i in range(max(len(a), len(b))):
    x = a[i] if i < len(a) else ('-', '')
    y = b[i] if i < len(b) else ('-', '')
    if x[0] == y[0] == '01/17':
        if abs(tow(x[1]) - tow(y[1])) > 2:
            bad.append('frame %d 01/17 time %d vs %d' % (i, tow(x[1]), tow(y[1])))
        x = (x[0], x[1][:22] + x[1][30:])
        y = (y[0], y[1][:22] + y[1][30:])
    if x != y:
        bad.append('frame %d: stock %s %s / open %s %s' % (i, x[0], x[1][:80], y[0], y[1][:80]))
if bad:
    sys.exit('\n'.join(bad[:10]))
print('%d frames' % len(a))
PY
}

# --- the CT07 record: start-up, burst and the first cycle -----------------
run stock_base stock 7 26000000 0 0
run open_base open 30 26000000 0 2
if msg=$(compare stock_base open_base full 2>&1); then
    pass "diff: $msg from 08/106 to the first 08/2 equal to stock libmnl (01/17 time within 3 s)"
else
    fail "diff: frames differ from stock libmnl"
    echo "$msg"
fi

# --- other records: the 08/106 frame --------------------------------------
for v in "19200000 0" "20000000 0" "32000000 0" "52000000 0" "26000000 1" "26000000 2"; do
    set -- $v
    run "stock_$1_$2" stock 5 "$1" "$2" 0
    run "open_$1_$2" open 20 "$1" "$2" 1
    if msg=$(compare "stock_$1_$2" "open_$1_$2" cfg 2>&1); then
        pass "diff: 08/106 equal to stock libmnl for tcxo $1 Hz, lna mode $2"
    else
        fail "diff: 08/106 for tcxo $1 Hz, lna mode $2"
        echo "$msg"
    fi
done
rm -f "$OUT/cur"

if [ $FAIL -ne 0 ]; then
    echo "mnld diff tests FAILED (work dir $OUT)"
    exit 1
fi
echo "mnld diff tests PASS"
exit 0
