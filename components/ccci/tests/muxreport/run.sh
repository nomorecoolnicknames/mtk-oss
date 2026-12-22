#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Differential test: stock muxreport against the replacement under run32 with a
# scripted /dev, /sys and property service.  Every row compares exit status,
# stdout and the harness journal byte for byte.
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
STOCK=$MTKOSS_SYSROOT/system/bin/muxreport
[ -f "$STOCK" ] || { echo "no stock muxreport at $STOCK"; exit 2; }
# The stock binary decides the word size; the replacement is built the same way.
if [ "$(od -An -tu1 -j4 -N1 "$STOCK" | tr -d ' ')" = 2 ]; then
    ARMCC=$REPO/tools/emu/armcc64 RUN32=$REPO/tools/emu/run64
    echo "stock muxreport is 64-bit"
fi
OURS=$OUT/muxreport
SHIM=$OUT/harness.so
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
CONF_DIR=${CCCI_CONFIG_DIR_OVERRIDE:-$OUT/config}
mkdir -p "$CONF_DIR"
if [ -z "${CCCI_CONFIG_DIR_OVERRIDE:-}" ]; then
    cp "$REPO/devices/$MTKOSS_DEVICE/ccci/"*.conf "$CONF_DIR"/ 2>/dev/null || true
fi
INC="-I${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18} -I$REPO/common/config -I$OUT"
rm -f "$OUT"/journal-*.txt "$OUT"/stdout-*.txt "$OUT"/stderr-*.txt "$OUT"/exit-*.txt

echo "=== building"
python3 "$REPO/tools/ccci-port-table.py" --header "$OUT/ccci_port_table_generated.h" "$STOCK" || exit 1
"$ARMCC" --so "$HERE/../shim/harness.c" -o "$SHIM" -ldl || exit 1
"$ARMCC" -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare $INC \
    -DMTKOSS_CONFIG_DIR=\"$CONF_DIR\" \
    "$CCCI/src/muxreport/muxreport.c" -o "$OURS" -lcutils -llog || exit 1
echo "shim:   $SHIM"
echo "stock:  $STOCK"
echo "ours:   $OURS"
echo

pass=0
fail=0
failed=""

# run_one <tag> <props> <sysfs-version> <stdin-less args...>
run_one() {
	name=$1
	props=$2
	ver=$3
	shift 3

	files=""
	if [ "$ver" != "absent" ]; then
		files="/sys/kernel/ccci/version=$ver\\n"
	fi

	for side in stock ours; do
		if [ "$side" = stock ]; then bin=$STOCK; else bin=$OURS; fi
		rm -f "$OUT/journal-$side.txt"
		env_args="-E LD_PRELOAD=$SHIM -E SHIM_JOURNAL=$OUT/journal-$side.txt"
		env_args="$env_args -E SHIM_PROPS=$props"
		if [ -n "${EXTRA_E:-}" ]; then
			env_args="$env_args -E $EXTRA_E"
		fi
		if [ -n "$files" ]; then
			env_args="$env_args -E SHIM_FILES=$files"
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
	cmp -s "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" || ok=0

	if [ $ok -eq 1 ]; then
		pass=$((pass + 1))
		echo "PASS $name  (exit $(cat "$OUT/exit-stock.txt"))"
	else
		fail=$((fail + 1))
		failed="$failed $name"
		echo "FAIL $name"
		echo "  exit stock=$(cat "$OUT/exit-stock.txt") ours=$(cat "$OUT/exit-ours.txt")"
		echo "  --- stdout diff"
		diff -u "$OUT/stdout-stock.txt" "$OUT/stdout-ours.txt" | sed 's/^/  /'
		echo "  --- journal diff"
		diff -u "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" | sed 's/^/  /'
	fi
}

# property states
MD1_ONLY="ro.mtk_enable_md1=1"
MD1_MD2="ro.mtk_enable_md1=1;ro.mtk_enable_md2=1"
MD1_MD5="ro.mtk_enable_md1=0;ro.mtk_enable_md5=1"
MD_NONE="ro.mtk_enable_md1=0"
MD_ALL="ro.mtk_enable_md1=1;ro.mtk_enable_md2=1;ro.mtk_enable_md5=1"

CASES="0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 -5 abc 3x 04"

for c in $CASES; do
	run_one "case=$c md1 sysfs3" "$MD1_ONLY" 3 "$c"
done

for c in 1 2 3 4 5 6 9 14; do
	run_one "case=$c md1 sysfs1" "$MD1_ONLY" 1 "$c"
	run_one "case=$c md1 sysfs2" "$MD1_ONLY" 2 "$c"
	run_one "case=$c md1 md2 sysfs3" "$MD1_MD2" 3 "$c"
	run_one "case=$c md1 md5ush sysfs5" "$MD1_MD5" 5 "$c"
	run_one "case=$c all md sysfs4" "$MD_ALL" 4 "$c"
	run_one "case=$c all md sysfs absent" "$MD_ALL" absent "$c"
	run_one "case=$c no md enabled" "$MD_NONE" 3 "$c"
done

# no argument: the case comes from ril.mux.report.case
for v in 1 2 3 4 5 6 7 8 9 13 14 18 19 0 -1 lbl ""; do
	run_one "noarg case=$v md1" "$MD1_ONLY;ril.mux.report.case=$v" 3
	run_one "noarg case=$v all md" "$MD_ALL;ril.mux.report.case=$v" 3
done
run_one "noarg property unset md1" "$MD1_ONLY" 3
run_one "noarg property unset no md" "$MD_NONE" 3
run_one "noarg property set to 3, md1 disabled, md2 on" \
	"ro.mtk_enable_md2=1;ril.mux.report.case=3" 3
run_one "noarg property set to 8, md1 disabled, md2 on" \
	"ro.mtk_enable_md2=1;ril.mux.report.case=8" 3
run_one "case=5 with only md2 (md5 off)" "ro.mtk_enable_md2=1" 3 5
run_one "case=5 with only md5" "$MD1_MD5" 3 5

# ioctl return values drive the switch/reload success paths
echo
echo "=== ioctl return value matrix (SHIM_IOCTL_RET)"
for r in 0 1 -1; do
	for c in 9 10 11 12 13 14 15 16 17 18 3 4; do
		EXTRA_E="SHIM_IOCTL_RET=$r"
		export EXTRA_E
		run_one "case=$c ioctl_ret=$r" "$MD1_ONLY" 3 "$c"
	done
done
unset EXTRA_E

# device node absent / ioctl failing: the assertion and abort path
echo
echo "=== device node absent"
for c in 3 4 7 8 9 14; do
	EXTRA_E="SHIM_OPEN_FAIL=/dev/ccci_ioctl0"
	export EXTRA_E
	run_one "case=$c ioctl0 missing" "$MD1_ONLY" 3 "$c"
done
EXTRA_E="SHIM_OPEN_FAIL=/dev/ccci_uem_tx"
export EXTRA_E
run_one "case=3 uem_tx missing (sysfs1)" "$MD1_ONLY" 1 3
for c in 5 7 8; do
	EXTRA_E="SHIM_OPEN_FAIL=/dev/ccci2_ioctl0"
	export EXTRA_E
	run_one "case=$c ccci2_ioctl0 missing" "$MD1_MD2" 3 "$c"
done
for c in 3 4; do
	EXTRA_E="SHIM_OPEN_FAIL=/dev/emd_ctl1"
	export EXTRA_E
	run_one "case=$c emd_ctl1 missing (md5, sysfs5)" "$MD1_MD5" 5 "$c"
	EXTRA_E="SHIM_OPEN_FAIL=/dev/eemcs_muxrp"
	export EXTRA_E
	run_one "case=$c eemcs_muxrp missing (md5, sysfs3)" "$MD1_MD5" 3 "$c"
done
unset EXTRA_E

# md_ctrl invokes muxreport with exactly these arguments
echo
echo "=== as invoked by md_ctrl"
for a in 3 7 4 8; do
	run_one "md_ctrl arg=$a" "$MD1_ONLY" 3 "$a"
done

# Check the emulated kernel's answers against the ABI in platform/: on the
# phone's real configuration the tool must select /dev/ccci_ioctl0 and send the
# request encoded by ccci_abi.h for each case.
echo
echo "=== emulated kernel answers"
KFAIL=0
check_kernel_run() {
	kc=$1
	kc_req=$2
	rm -f "$OUT/kcheck.trace" "$OUT/kcheck.out"
	$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
		-E SHIM_PROPS="$MD1_ONLY" -E 'SHIM_FILES=/sys/kernel/ccci/version=3\n' \
		"$OURS" "$kc" >"$OUT/kcheck.out" 2>"$OUT/kcheck.err"
	kc_rc=$?
	if [ $kc_rc -ne 0 ] ||
	   ! grep -q "^OPEN /dev/ccci_ioctl0 " "$OUT/kcheck.trace" ||
	   ! grep -q "IOCTL .*req=$kc_req " "$OUT/kcheck.trace" ||
	   ! grep -q "^CLOSE " "$OUT/kcheck.trace"; then
		echo "FAIL kernel answer case=$kc expected /dev/ccci_ioctl0 req=$kc_req"
		cat "$OUT/kcheck.trace"
		KFAIL=1
	else
		echo "PASS kernel answer case=$kc node=/dev/ccci_ioctl0 req=$kc_req"
	fi
}
check_kernel_run 1 0x4304
check_kernel_run 2 0x4300
check_kernel_run 3 0x430a
check_kernel_run 4 0x430b
check_kernel_run 9 0x4319
check_kernel_run 14 0x4319
# md_ctrl passes 7 and 8; with no MD2/MD5 property the tool must not open a node.
rm -f "$OUT/kcheck.trace"
$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
	-E SHIM_PROPS="$MD1_ONLY" -E 'SHIM_FILES=/sys/kernel/ccci/version=3\n' \
	"$OURS" 7 >"$OUT/kcheck.out" 2>"$OUT/kcheck.err"
if [ $? -eq 0 ] && ! grep "^OPEN /dev/" "$OUT/kcheck.trace" | grep -qv " /dev/__properties__ "; then
	echo "PASS kernel answer case=7 disabled MD2 opens no node"
else
	echo "FAIL kernel answer case=7 touched a device node"
	KFAIL=1
fi

echo
echo "summary: $pass passed, $fail failed"
if [ $fail -ne 0 ] || [ $KFAIL -ne 0 ]; then
	echo "failed:$failed"
	exit 1
fi
exit 0
