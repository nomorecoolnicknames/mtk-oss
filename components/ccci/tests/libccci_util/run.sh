#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Differential test: stock libccci_util.so against our build.  A driver runs
# once per library and its stdout, stderr and harness journal are compared.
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
STOCK=$MTKOSS_SYSROOT/system/lib/libccci_util.so
[ -f "$STOCK" ] || { echo "no stock libccci_util.so at $STOCK"; exit 2; }
OURS=$OUT/libccci_util.so
DRIVER=$OUT/driver
SHIM=$OUT/harness.so
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
CONF_DIR=${CCCI_CONFIG_DIR_OVERRIDE:-$OUT/config}
mkdir -p "$CONF_DIR"
if [ -z "${CCCI_CONFIG_DIR_OVERRIDE:-}" ]; then
    cp "$REPO/devices/$MTKOSS_DEVICE/ccci/"*.conf "$CONF_DIR"/ 2>/dev/null || true
fi
INC="-I${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18} -I$REPO/common/config -I$CCCI/src/libccci_util"
rm -f "$OUT"/out-*.txt "$OUT"/journal-*.txt "$OUT"/err-*.txt "$OUT"/exit-*.txt

echo "=== building"
"$ARMCC" --so "$HERE/../shim/harness.c" -o "$SHIM" -ldl || exit 1
"$ARMCC" --so -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare $INC \
	-DMTKOSS_CONFIG_DIR=\"$CONF_DIR\" \
	"$CCCI/src/libccci_util/ccci_util_cfg.c" \
	"$CCCI/src/libccci_util/ccci_util_prop.c" \
	"$CCCI/src/libccci_util/ccci_util_log.c" \
	-o "$OURS" -llog || exit 1
"$ARMCC" -O2 -Wall -Wextra -Wno-unused-parameter "$HERE/driver.c" -o "$DRIVER" -ldl || exit 1
echo "shim:   $SHIM"
echo "stock:  $STOCK"
echo "ours:   $OURS"
echo "driver: $DRIVER"
echo

pass=0
fail=0
failed=""

# check <name> <section> <props> <files|-> <open-fail|->
check() {
	name=$1
	section=$2
	props=$3
	files=$4
	openfail=$5
	useflags=${6:-journal}

	for side in stock ours; do
		if [ "$side" = stock ]; then lib=$STOCK; else lib=$OURS; fi
		rm -f "$OUT/journal-$side.txt"
		env_args="-E LD_PRELOAD=$SHIM -E SHIM_JOURNAL=$OUT/journal-$side.txt"
		env_args="$env_args -E SHIM_PROPS=$props"
		[ "$files" != "-" ] && env_args="$env_args -E SHIM_FILES=$files"
		[ "$openfail" != "-" ] && env_args="$env_args -E SHIM_OPEN_FAIL=$openfail"
		# shellcheck disable=SC2086
		$RUN32 $env_args "$DRIVER" "$lib" "$section" >"$OUT/out-$side.txt" 2>"$OUT/err-$side.txt"
		echo $? >"$OUT/exit-$side.txt"
		# the fatal-signal diagnostic carries a pid
		sed -e 's/tid [0-9]*/tid N/' -e 's/pid [0-9]*/pid N/' \
			"$OUT/err-$side.txt" >"$OUT/err-$side.norm"
		mv "$OUT/err-$side.norm" "$OUT/err-$side.txt"
	done

	if [ ! -f "$OUT/journal-stock.txt" ]; then : >"$OUT/journal-stock.txt"; fi
	if [ ! -f "$OUT/journal-ours.txt" ]; then : >"$OUT/journal-ours.txt"; fi

	ok=1
	cmp -s "$OUT/exit-stock.txt" "$OUT/exit-ours.txt" || ok=0
	cmp -s "$OUT/out-stock.txt" "$OUT/out-ours.txt" || ok=0
	if [ "$useflags" = journal ]; then
		cmp -s "$OUT/err-stock.txt" "$OUT/err-ours.txt" || ok=0
		cmp -s "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" || ok=0
	fi

	if [ $ok -eq 1 ]; then
		pass=$((pass + 1))
		echo "PASS $name"
	else
		fail=$((fail + 1))
		failed="$failed | $name"
		echo "FAIL $name"
		echo "  exit stock=$(cat "$OUT/exit-stock.txt") ours=$(cat "$OUT/exit-ours.txt")"
		echo "  --- stdout"; diff -u "$OUT/out-stock.txt" "$OUT/out-ours.txt" | sed 's/^/  /'
		echo "  --- stderr"; diff -u "$OUT/err-stock.txt" "$OUT/err-ours.txt" | sed 's/^/  /'
		echo "  --- journal"; diff -u "$OUT/journal-stock.txt" "$OUT/journal-ours.txt" | sed 's/^/  /'
	fi
}

# The kcfg blob as kcfg_setting_show() writes it on this kernel
# (ccci_util_lib_sys.c:508-545): [modem num], [modem en], then one line per
# *defined* feature and total:<byte count>. the phone defconfig defines neither
# EVDO_DT_SUPPORT nor MTK_LTE_DC_SUPPORT, and CONFIG_MTK_ECCI_C2K has no Kconfig
# symbol at all, so the C2K line is absent: 14+21+20+23 = 78 bytes, total:78.
KCFG_REAL='[modem num]:1\n[modem en]:1-0-0-0-0\n[EVDO_DT_SUPPORT]:0\n[MTK_LTE_DC_SUPPORT]:0\ntotal:78\n'
KCFG_NOEOL='[modem num]:1\n[modem en]:1-0-0-0-0\n[EVDO_DT_SUPPORT]:0\n[MTK_LTE_DC_SUPPORT]:0\ntotal:78'
KCFG_CRLF='[modem en]:0-1-0-0-0\r\n[modem num]:2\r\n'
KCFG_DUP='[modem en]:1-1\n[modem en]:2-2\n'
KCFG_JUNK='junk[modem en]:x\nplain line\n[v]:\n[]:y\n'
KCFG_EMPTY=''

PROPS_REAL="ro.mtk_enable_md1=1;ro.mtk_ims_support=1;ro.mtk_volte_support=0"
PROPS_OFF="ro.mtk_enable_md1=0;ro.mtk_ims_support=0;ro.mtk_volte_support=1"
PROPS_NONE=""
PROPS_BOOL="bool.true=true;bool.false=false;bool.on=on;bool.off=off;bool.yes=yes;bool.no=no;bool.one=1;bool.zero=0;bool.y=y;bool.n=n;bool.garbage=maybe;bool.empty="
PROPS_BOOL_INT="bool.true=1;bool.false=0;bool.on=yes;bool.off=no;bool.yes=5;bool.no=-1;bool.one=10;bool.zero=00;bool.y=n;bool.n=y"
PROPS_INT="int.num=123;int.hex=0x1f;int.bad=zzz"
PROPS_INT_NEG="int.num=-42;int.hex=0X10;int.bad=1x"

echo "=== query_kcfg_setting: file content matrix"
check "kcfg real eol"          kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_REAL" -
check "kcfg real no trailing newline" kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_NOEOL" -
check "kcfg crlf"              kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_CRLF" -
check "kcfg duplicate keys"    kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_DUP" -
check "kcfg junk"              kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_JUNK" -
check "kcfg empty file"        kcfg "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=" -
check "kcfg file missing"      kcfg "$PROPS_REAL" - "/sys/kernel/ccci/kcfg_setting"
check "kcfg no shim file"      kcfg "$PROPS_REAL" - -
check "kcfg oversized request length" kcfg "$PROPS_REAL" \
	"/sys/kernel/ccci/kcfg_setting=[modem en]:$(printf '%0.s=' $(seq 1 100))\n" -

echo
echo "=== query_prj_cfg_setting: property matrix"
for p in "$PROPS_REAL" "$PROPS_OFF" "$PROPS_NONE"; do
	check "prj props='$p'" prj "$p" - -
done

echo
echo "=== property_*"
check "prop real"              prop "$PROPS_REAL" - -
check "prop none"              prop "$PROPS_NONE" - -
check "prop bool words"        prop "$PROPS_BOOL" - -
check "prop bool numbers"      prop "$PROPS_BOOL_INT" - -
check "prop ints"              prop "$PROPS_INT" - -
check "prop ints negative"     prop "$PROPS_INT_NEG" - -

echo
echo "=== __xlog_buf_printf"
check "xlog filter, no /proc/xlog/setfil"      xlogfilter "$PROPS_REAL" - -
# with the level file present the stock consults it twice per call (once in the
# tag-table lookup, once in xlogf_get_level); the filter decision still matches
check "xlog filter, /proc/xlog/setfil present (stdout only)" xlogfilter \
	"$PROPS_REAL" "/proc/xlog/setfil=223222\n" - nojournal
check "xlog write attempted (stdout only)"     xloglog "$PROPS_REAL" - - nojournal
# The filter decision itself, read through the library's own exported helper
# (the stock exports xlogf_native_xtag_is_on; __xlog_buf_printf calls it). The
# packed level 0x00223222 has 3 in bits 12..15, so priorities 0..2 are dropped.
# stdout only: with the node present the stock opens it on every helper call
# (once in its tag-table lookup, once in xlogf_get_level), so the journal counts
# opens, not decisions.
check "xlog threshold, no level node"          xlogthresh "$PROPS_REAL" - - nojournal
check "xlog threshold, level node present"     xlogthresh "$PROPS_REAL" "/proc/xlog/setfil=223222\n" - nojournal
check "xlog prio 7 aborts (stdout only)"       xlogfatal "$PROPS_REAL" - - nojournal

echo
echo "=== query_kcfg_setting with a negative length (FORTIFY abort)"
check "kcfg len=-1"            lenbad "$PROPS_REAL" "/sys/kernel/ccci/kcfg_setting=$KCFG_REAL" -

# Check the emulated kernel answers: the xlog level word and its native_xtag
# threshold come from the kernel default (xlog_internal.h:13, xlog_filter.c:20).
echo
echo "=== emulated kernel answers"
KFAIL=0
$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
	-E SHIM_PROPS="$PROPS_REAL" "$DRIVER" "$OURS" xlogthresh \
	>"$OUT/kcheck.out" 2>"$OUT/kcheck.err"
for line in 'level=0x00223222' 'prio0=0' 'prio1=0' 'prio2=0' 'prio3=1' 'priobfail=0'; do
	case $line in
	priobfail=*) continue ;;
	esac
	if grep -qx "$line" "$OUT/kcheck.out"; then
		echo "PASS kernel xlog $line"
	else
		echo "FAIL kernel xlog expected $line"
		cat "$OUT/kcheck.out"
		KFAIL=1
	fi
done
# The kcfg fixture follows kcfg_setting_show() (ccci_util_lib_sys.c:503-549):
# a known key parses, an absent key returns -1.
$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
	-E SHIM_PROPS="$PROPS_REAL" \
	-E "SHIM_FILES=/sys/kernel/ccci/kcfg_setting=$KCFG_REAL" \
	"$OURS" xlogthresh >/dev/null 2>&1 || true
$RUN32 -E LD_PRELOAD="$SHIM" -E SHIM_JOURNAL="$OUT/kcheck.trace" \
	-E SHIM_PROPS="$PROPS_REAL" \
	-E "SHIM_FILES=/sys/kernel/ccci/kcfg_setting=$KCFG_REAL" \
	"$DRIVER" "$OURS" kcfg >"$OUT/kcheck-kcfg.out" 2>/dev/null
if grep -q "kcfg name='modem en' len=92 ret=0 buf='1-0-0-0-0'" "$OUT/kcheck-kcfg.out" &&
   grep -q "kcfg name='nope' len=92 ret=-1" "$OUT/kcheck-kcfg.out"; then
	echo "PASS kernel kcfg format and lookup"
else
	echo "FAIL kernel kcfg lookup"
	cat "$OUT/kcheck-kcfg.out"
	KFAIL=1
fi

echo
echo "summary: $pass passed, $fail failed"
if [ $fail -ne 0 ] || [ $KFAIL -ne 0 ]; then
	echo "failed:$failed"
	exit 1
fi
exit 0
