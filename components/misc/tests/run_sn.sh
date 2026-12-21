#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_sn.sh - bin/sn evidence test: run the stock blob under run32 against the
# emulated kernel/filesystem (sn_sandbox.c) in eight scenarios and check the
# operation log against the behavior SPEC.md "bin/sn" documents, then check
# the static facts the delete verdict rests on.
#
#   MTKOSS_SYSROOT   a copy of the phone's root, with system/ (required)
#   RUN32, ARMCC     from tools/emu/env.sh (required for the dynamic part)
#   MTKOSS_RC_DIR    directory with the device's *.rc files (optional)
#
# Exits non-zero on any difference.  The dynamic part needs qemu-arm; the
# static part works on any host.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
: "${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to a copy of the phone root (with system/)}"
SYS=$MTKOSS_SYSROOT/system
SN=$SYS/bin/sn
[ -f "$SN" ] || { echo "no stock bin/sn in \$MTKOSS_SYSROOT"; exit 2; }
OUT=${1:-$(mktemp -d /tmp/sn-test.XXXXXX)}
mkdir -p "$OUT"
FAIL=0

check() { # <status> <message>
    if [ "$1" = 0 ]; then echo "PASS  $2"; else echo "FAIL  $2"; FAIL=1; fi
}

# ---------------------------------------------------------------- static ---
# 1. Nothing in the tree creates the file sn reads: the string "opensesame"
#    may appear only inside bin/sn itself.
hits=$(grep -rl "opensesame" "$SYS" 2>/dev/null | grep -v "^$SN\$" | head -5)
[ -z "$hits" ] && check 0 "no file in the tree but bin/sn references opensesame" \
    || { check 1 "opensesame referenced outside bin/sn: $hits"; }

# 2. The rc fragment writes the phone's own serial, never a generated value.
frag=$HERE/../rc/init.mtkoss.sn.rc
grep -qE '^\s*write /sys/class/android_usb/android0/iSerial \$\{ro\.serialno\}\s*$' "$frag" \
    && check 0 "rc fragment writes iSerial from \${ro.serialno}" \
    || check 1 "rc fragment does not write iSerial from \${ro.serialno}"
grep -qE '\$\{(ro\.serialno|ro\.boot\.serialno)\}' "$frag" \
    && ! grep -qE 'iSerial.*(\$RANDOM|generate|default)' "$frag" \
    && check 0 "rc fragment names no generated serial source" \
    || check 1 "rc fragment may generate a serial"

# 3. If the device's rc files are given, the stock write line is present
#    there too (the fragment duplicates it harmlessly) and the sn service
#    block is the only starter of /system/bin/sn.
if [ -n "${MTKOSS_RC_DIR:-}" ]; then
    grep -rqsE 'write /sys/class/android_usb/android0/iSerial \$\{ro\.serialno\}' "$MTKOSS_RC_DIR" \
        && check 0 "device rc already writes iSerial from ro.serialno" \
        || echo "note: device rc has no iSerial write line (the fragment provides it)"
    starters=$(grep -rlnE '(^|\s)/system/bin/sn(\s|$)' "$MTKOSS_RC_DIR" 2>/dev/null)
    echo "note: rc files starting /system/bin/sn: ${starters:-none}"
fi

# --------------------------------------------------------------- dynamic ---
if [ -z "${RUN32:-}" ] || [ -z "${ARMCC:-}" ]; then
    echo "note: RUN32/ARMCC unset (source tools/emu/env.sh); skipping the dynamic part"
    exit $FAIL
fi
"$ARMCC" --so "$HERE/sn_sandbox.c" -o "$OUT/sn_sandbox.so" -ldl || exit 2

run_sn() { # <name> ; root_$name and log_$name are prepared by the caller
    local n=$1
    rm -f "$OUT/log_$n"
    "$RUN32" -E LD_PRELOAD="$OUT/sn_sandbox.so" -E SN_ROOT="$OUT/root_$n" \
        -E SN_LOG="$OUT/log_$n" "$SN" >/dev/null 2>&1
    echo "exit=$?" >"$OUT/exit_$n"
}

mkroot() { rm -rf "$OUT/root_$1"; mkdir -p "$OUT/root_$1"; }

# A: no opensesame file anywhere (the normal boot): 60 attempts, 10 s apart,
#    no write to iSerial, no cmode operation, exit 0.
mkroot A
run_sn A
n_retry=$(grep -c 'msg="Retry ' "$OUT/log_A")
n_sleep=$(grep -c '^sleep 10$' "$OUT/log_A")
n_store=$(grep -c '^store ' "$OUT/log_A" || true)
last=$(grep -o 'Retry [0-9]*' "$OUT/log_A" | tail -1)
{ [ "$n_retry" = 60 ] && [ "$n_sleep" = 60 ] && [ "$n_store" = 0 ] \
  && [ "$last" = "Retry 59" ] && grep -q '^exit=0$' "$OUT/exit_A"; } \
    && check 0 "A: no opensesame file -> 60 retries x 10 s, no write, exit 0" \
    || check 1 "A: unexpected log (retries=$n_retry sleeps=$n_sleep stores=$n_store last=$last)"
#    and the iSerial state is still the kernel default / what init wrote.
[ "$(cat "$OUT/root_A/sys/iSerial")" = "0123456789ABCDEF" ] \
    && check 0 "A: iSerial untouched (kernel default remains)" \
    || check 1 "A: iSerial changed without an opensesame file"

# A2: same, but iSerial pre-seeded with the phone's own serial, as init's
#     on-boot write leaves it: sn must not touch it.
mkroot A2
mkdir -p "$OUT/root_A2/sys"
printf 'CT07OWN0SERIAL0001' >"$OUT/root_A2/sys/iSerial"
run_sn A2
[ "$(cat "$OUT/root_A2/sys/iSerial")" = "CT07OWN0SERIAL0001" ] \
    && check 0 "A2: iSerial keeps the value init wrote (sn is a no-op)" \
    || check 1 "A2: sn overwrote the serial init wrote"

# B: /sdcard/opensesame with an 18-byte serial: read, write to iSerial, then
#    cmode 0, sleep 2, cmode 1 on /sys/devices/platform/mt_usb/cmode.
mkroot B
mkdir -p "$OUT/root_B/sdcard"
printf 'CT07TESTSERIAL1234' >"$OUT/root_B/sdcard/opensesame"
run_sn B
{ grep -q '^fread size=1 nmemb=20 ret=18$' "$OUT/log_B" \
  && grep -q '^open /sys/class/android_usb/android0/iSerial flags=2 ' "$OUT/log_B" \
  && grep -q '^store iSerial len=18 token="CT07TESTSERIAL1234" ret=18 ' "$OUT/log_B" \
  && grep -q '^open /sys/devices/platform/mt_usb/cmode flags=1 ' "$OUT/log_B" \
  && grep -q '^store cmode len=1 value=0 ret=1 state=1->0 ' "$OUT/log_B" \
  && grep -q '^sleep 2$' "$OUT/log_B" \
  && grep -q '^store cmode len=1 value=1 ret=1 state=0->1 ' "$OUT/log_B" \
  && [ "$(cat "$OUT/root_B/sys/iSerial")" = "CT07TESTSERIAL1234" ]; } \
    && check 0 "B: opensesame content copied to iSerial, cmode toggled 0/2s/1" \
    || check 1 "B: unexpected log"
#    order: the iSerial write precedes the cmode toggle.
line_write=$(grep -n '^store iSerial' "$OUT/log_B" | cut -d: -f1)
line_cmode=$(grep -n '^store cmode' "$OUT/log_B" | head -1 | cut -d: -f1)
[ -n "$line_write" ] && [ -n "$line_cmode" ] && [ "$line_write" -lt "$line_cmode" ] \
    && check 0 "B: iSerial write happens before the cmode toggle" \
    || check 1 "B: operation order wrong"

# C: a file longer than 20 bytes: fread caps at 20 and sn writes 20 bytes.
mkroot C
mkdir -p "$OUT/root_C/sdcard"
printf 'ABCDEFGHIJ1234567890XYZ12' >"$OUT/root_C/sdcard/opensesame"
run_sn C
grep -q '^fread size=1 nmemb=20 ret=20$' "$OUT/log_C" \
    && [ "$(cat "$OUT/root_C/sys/iSerial")" = "ABCDEFGHIJ1234567890" ] \
    && check 0 "C: read capped at 20 bytes, 20 written" \
    || check 1 "C: unexpected log"

# D: an empty file: fread returns 0, sn logs the fread failure and retries.
mkroot D
mkdir -p "$OUT/root_D/sdcard"
: >"$OUT/root_D/sdcard/opensesame"
run_sn D
grep -q 'msg="err=0: fread fail ret=0' "$OUT/log_D" \
    && [ "$(grep -c '^sleep 10$' "$OUT/log_D")" = 60 ] \
    && check 0 "D: empty file -> fread-fail log, 60 retries, no write" \
    || check 1 "D: unexpected log"

# E: content with a space: the kernel store keeps only the first token
#    (sscanf "%s") but returns the full length, so sn treats it as success.
mkroot E
mkdir -p "$OUT/root_E/sdcard"
printf 'AB CD' >"$OUT/root_E/sdcard/opensesame"
run_sn E
grep -q '^store iSerial len=5 token="AB" ret=5 ' "$OUT/log_E" \
    && [ "$(cat "$OUT/root_E/sys/iSerial")" = "AB" ] \
    && check 0 "E: kernel stores first whitespace-delimited token, write returns full length" \
    || check 1 "E: unexpected log"

# F: only /storage/sdcard1/opensesame exists: the first two paths fail, the
#    third is used.
mkroot F
mkdir -p "$OUT/root_F/storage/sdcard1"
printf 'SDCARD1SERIAL' >"$OUT/root_F/storage/sdcard1/opensesame"
run_sn F
grep -q '^fopen /storage/sdcard1/opensesame mode=r ret=ok' "$OUT/log_F" \
    && [ "$(cat "$OUT/root_F/sys/iSerial")" = "SDCARD1SERIAL" ] \
    && check 0 "F: falls through to /storage/sdcard1/opensesame" \
    || check 1 "F: unexpected log"

# H: a NUL as the first byte: strlen is 0, the zero-length write is a no-op
#    (fs/sysfs/file.c:112-113), sn logs the write failure and retries.
mkroot H
mkdir -p "$OUT/root_H/sdcard"
printf '\x00ABC' >"$OUT/root_H/sdcard/opensesame"
run_sn H
grep -q '^store iSerial len=0 ret=0 ' "$OUT/log_H" \
    && grep -q 'msg="Fail to write  ret=0' "$OUT/log_H" \
    && [ "$(grep -c '^sleep 10$' "$OUT/log_H")" = 60 ] \
    && check 0 "H: NUL-first file -> zero-length write no-op, 60 retries" \
    || check 1 "H: unexpected log"

echo
if [ $FAIL = 0 ]; then echo "sn: all checks passed (logs in $OUT)"; else echo "sn: FAILURES (logs in $OUT)"; fi
exit $FAIL
