#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Differential test: stock md_ctrl against the replacement under run32 with a
# scripted property service and recording android_fork_execvp_ext.
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
CCCI=$(cd "$HERE/../.." && pwd)
REPO=$(cd "$CCCI/../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
STOCK=$MTKOSS_SYSROOT/system/bin/md_ctrl
[ -f "$STOCK" ] || { echo "no stock md_ctrl at $STOCK"; exit 2; }
# The stock binary decides the word size; the replacement is built the same way.
if [ "$(od -An -tu1 -j4 -N1 "$STOCK" | tr -d ' ')" = 2 ]; then
    ARMCC=$REPO/tools/emu/armcc64 RUN32=$REPO/tools/emu/run64
    echo "stock md_ctrl is 64-bit"
fi
OURS=$OUT/md_ctrl
SHIM=$OUT/harness.so
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
CONF_DIR=${CCCI_CONFIG_DIR_OVERRIDE:-$OUT/config}
mkdir -p "$CONF_DIR"
if [ -z "${CCCI_CONFIG_DIR_OVERRIDE:-}" ]; then
    cp "$REPO/devices/$MTKOSS_DEVICE/ccci/"*.conf "$CONF_DIR"/ 2>/dev/null || true
fi
INC="-I${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18} -I$REPO/common/config"
rm -f "$OUT"/journal-*.txt "$OUT"/stdout-*.txt "$OUT"/stderr-*.txt "$OUT"/exit-*.txt

echo "=== building"
"$ARMCC" --so "$HERE/../shim/harness.c" -o "$SHIM" -ldl || exit 1
"$ARMCC" -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare $INC \
    -DMTKOSS_CONFIG_DIR=\"$CONF_DIR\" \
    "$CCCI/src/md_ctrl/md_ctrl.c" -o "$OURS" -lcutils -llog -llogwrap || exit 1
echo "shim:   $SHIM"
echo "stock:  $STOCK"
echo "ours:   $OURS"
echo

pass=0
fail=0
failed=""

# run_one <name> <props> <args...>
run_one() {
	name=$1
	props=$2
	shift 2

	for side in stock ours; do
		if [ "$side" = stock ]; then bin=$STOCK; else bin=$OURS; fi
		rm -f "$OUT/journal-$side.txt"
		env_args="-E LD_PRELOAD=$SHIM -E SHIM_JOURNAL=$OUT/journal-$side.txt"
		env_args="$env_args -E SHIM_PROPS=$props"
		if [ -n "${EXTRA_E:-}" ]; then
			env_args="$env_args -E $EXTRA_E"
		fi
		# shellcheck disable=SC2086
		$RUN32 $env_args "$bin" "$@" > "$OUT/stdout-$side.txt" 2>"$OUT/stderr-$side.txt"
		echo $? > "$OUT/exit-$side.txt"
	done

	if [ ! -f "$OUT/journal-stock.txt" ]; then : > "$OUT/journal-stock.txt"; fi
	if [ ! -f "$OUT/journal-ours.txt" ]; then : > "$OUT/journal-ours.txt"; fi

	ok=1
	cmp -s "$OUT/exit-stock.txt" "$OUT/exit-ours.txt" || ok=0
	cmp -s "$OUT/stdout-stock.txt" "$OUT/stdout-ours.txt" || ok=0
	cmp -s "$OUT/stderr-stock.txt" "$OUT/stderr-ours.txt" || ok=0
	cmp -s "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" || ok=0

	if [ $ok -eq 1 ]; then
		pass=$((pass + 1))
		echo "PASS $name  (exit $(cat "$OUT/exit-stock.txt"))"
	else
		fail=$((fail + 1))
		failed="$failed | $name"
		echo "FAIL $name"
		echo "  exit stock=$(cat "$OUT/exit-stock.txt") ours=$(cat "$OUT/exit-ours.txt")"
		echo "  --- stdout"; diff -u "$OUT/stdout-stock.txt" "$OUT/stdout-ours.txt" | sed 's/^/  /'
		echo "  --- stderr"; diff -u "$OUT/stderr-stock.txt" "$OUT/stderr-ours.txt" | sed 's/^/  /'
		echo "  --- journal"; diff -u "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" | sed 's/^/  /'
	fi
}

BOOT_UNENCRYPTED=""
BOOT_ENCRYPTING="ro.crypto.state=encrypted"
BOOT_MINFW="ro.crypto.state=encrypted;vold.decrypt=trigger_restart_min_framework"
BOOT_FW="ro.crypto.state=encrypted;vold.decrypt=trigger_restart_framework"
BOOT_FW_NOTDEF="ro.crypto.state=encrypted;vold.decrypt=trigger_restart_framework;vold.encryption.type=not_default"
BOOT_DEF="ro.crypto.state=encrypted;vold.encryption.type=default"
BOOT_MINFW_NOTDEF="ro.crypto.state=encrypted;vold.decrypt=trigger_restart_min_framework;vold.encryption.type=not_default"
BOOT_PLAIN="ro.crypto.state=unencrypted"

for props_name in BOOT_UNENCRYPTED BOOT_ENCRYPTING BOOT_MINFW BOOT_FW BOOT_FW_NOTDEF BOOT_DEF BOOT_MINFW_NOTDEF BOOT_PLAIN; do
	eval props=\$$props_name
	for a in 0 1; do
		run_one "argv=$a $props_name" "$props" "$a"
	done
done

echo
echo "=== argument handling"
for a in "" 0 1 2 10 -1 abc 01 1x; do
	run_one "argv='$a' unencrypted" "$BOOT_UNENCRYPTED" $a
done
run_one "argv='' plain" "$BOOT_PLAIN"
run_one "argv='1x' plain" "$BOOT_PLAIN" "1x"
run_one "two arguments" "$BOOT_PLAIN" 1 2

echo
echo "=== logwrap return values"
for r in 1 2 -1; do
	EXTRA_E="SHIM_EXEC_RET=$r"
	export EXTRA_E
	run_one "exec ret $r, argv=0" "$BOOT_PLAIN" 0
	run_one "exec ret $r, argv=1" "$BOOT_PLAIN" 1
done
unset EXTRA_E

# Check the emulated property service and logwrap answers against the phone
# contract: the unencrypted boot path must run muxreport with the start/stop
# arguments in order, and the first-boot path must set encryption.type=default.
echo
echo "=== emulated init/property answers"
KFAIL=0
check_prop() {
	kc_name=$1; kc_props=$2; kc_arg=$3; kc_expect=$4
	rm -f "$OUT/kcheck.trace"
	$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
		-E SHIM_PROPS="$kc_props" "$OURS" "$kc_arg" \
		>"$OUT/kcheck.out" 2>"$OUT/kcheck.err"
	if grep -q "$kc_expect" "$OUT/kcheck.trace"; then
		echo "PASS $kc_name"
	else
		echo "FAIL $kc_name: missing '$kc_expect'"
		cat "$OUT/kcheck.trace"
		KFAIL=1
	fi
}
check_prop "boot plain stops md1 then md2" "$BOOT_PLAIN" 0 \
	'EXEC argc=2 argv=\[/system/bin/muxreport,3\] forward_signals=0 log_target=1 abbreviated=0 file_path=(null)'
grep -q 'EXEC argc=2 argv=\[/system/bin/muxreport,7\]' "$OUT/kcheck.trace" &&
	echo "PASS boot plain then stops md2" ||
	{ echo "FAIL boot plain did not run muxreport 7"; KFAIL=1; }
check_prop "boot plain starts md1 then md2" "$BOOT_PLAIN" 1 \
	'EXEC argc=2 argv=\[/system/bin/muxreport,4\] forward_signals=0 log_target=1 abbreviated=0 file_path=(null)'
grep -q 'EXEC argc=2 argv=\[/system/bin/muxreport,8\]' "$OUT/kcheck.trace" &&
	echo "PASS boot plain then starts md2" ||
	{ echo "FAIL boot plain did not run muxreport 8"; KFAIL=1; }
check_prop "first boot sets default encryption.type" "$BOOT_UNENCRYPTED" 1 \
	'PROPSET vold.encryption.type=default'

echo
echo "summary: $pass passed, $fail failed"
if [ $fail -ne 0 ] || [ $KFAIL -ne 0 ]; then
	echo "failed:$failed"
	exit 1
fi
exit 0
