#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test: stock ccci_mdinit against the replacement under run32 with
# the LD_PRELOAD world in shim.c.
#
#   run.sh <outdir> [-k]     (-k keeps the build directory)
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
here=$(cd "$(dirname "$0")" && pwd)
ccci=$(cd "$here/../.." && pwd)
repo=$(cd "$ccci/../.." && pwd)
OUT=${1:?usage: run.sh <outdir> [-k]}
shift || true
KEEP=0
[ "${1:-}" = "-k" ] && KEEP=1
mkdir -p "$OUT"
STOCK=$MTKOSS_SYSROOT/system/bin/ccci_mdinit
[ -f "$STOCK" ] || { echo "no stock ccci_mdinit at $STOCK"; exit 2; }
FW=$OUT/fw
mkdir -p "$FW"
: > "$FW/modem_1_lwg_n.img"
SHIM="$OUT/ccciworld.so"
MINE="$OUT/ccci_mdinit"
LOG="$OUT/ccci_mdinit.log"
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
CONF_DIR=${CCCI_CONFIG_DIR_OVERRIDE:-$OUT/config}
mkdir -p "$CONF_DIR"
if [ -z "${CCCI_CONFIG_DIR_OVERRIDE:-}" ]; then
    cp "$repo/devices/$MTKOSS_DEVICE/ccci/"*.conf "$CONF_DIR"/ 2>/dev/null || true
fi
INC="-I${MTKOSS_PLATFORM_DIR:-$repo/platform/mt6735-k3.18} -I$repo/common/config"
fail=0
pass=0
kfail=0

log() { printf '%s\n' "$*"; }

build() {
	log "== build"
	$ARMCC --so -O1 -Wall "$here/shim.c" -o "$SHIM" || return 1
	$ARMCC -O1 -Wall $INC -DMTKOSS_CONFIG_DIR=\"$CONF_DIR\" -o "$MINE" \
		"$ccci/src/ccci_mdinit/ccci_mdinit.c" "$repo/common/config/mtkoss_config.c" \
		-llog -lnvram -laed -lhardware_legacy || return 1
	log "   shim   $SHIM"
	log "   mine   $MINE"
	log "   stock  $STOCK"
	return 0
}

scenario() {
	local scn=$OUT/$1.scn
	sed "s|HOSTFW|$FW|g" "$here/scenarios/$1.scn" > "$scn"
	printf '%s\n' "$scn"
}

# The same world with modem logging enabled.  The differential cases run in
# this world: the stock blob always starts emdlogger1 and has no off mode, so
# comparing against it requires the replacement to be in its enabled mode
# too.  The default-off behavior is pinned separately by the check_mine cases
# at the bottom (NON-DIFFERENTIAL: there is no stock off mode to compare
# against).  The property name is CCCI_PROP_MDLOG_ENABLE in
# platform/mt6735-k3.18/ccci_framework.h.
MDLOG_PROP=persist.mtkoss.mdlog
scenario_mdlog() {
	local scn=$OUT/$1.mdlog.scn
	sed "s|HOSTFW|$FW|g" "$here/scenarios/$1.scn" > "$scn"
	printf 'prop %s=1\n' "$MDLOG_PROP" >> "$scn"
	printf '%s\n' "$scn"
}

run_one() {
	local bin=$1 scn=$2 journal=$3
	rm -f "$journal"
	CCCI_MD_SCENARIO="$scn" CCCI_MD_JOURNAL="$journal" \
		timeout 120 $RUN32 -E LD_PRELOAD="$SHIM" \
		-E CCCI_MD_SCENARIO="$scn" -E CCCI_MD_JOURNAL="$journal" \
		"$bin" 0 >/dev/null 2>&1
	echo $?
}

case_diff() {
	local name=$1 want_mode=$2
	local scn stock_j mine_j stock_rc mine_rc out ok=1

	scn=$(scenario_mdlog "$name")
	stock_j=$OUT/$name.stock.journal
	mine_j=$OUT/$name.mine.journal
	log ""
	log "== case $name (differential)"
	stock_rc=$(run_one "$STOCK" "$scn" "$stock_j")
	mine_rc=$(run_one "$MINE" "$scn" "$mine_j")
	log "   stock exit $stock_rc, ours exit $mine_rc"
	# exit(15) right after "Get nvram restore ready fail": the Android 7 daemon.
	if [ "$name" = 04-nvram-never-ready ] && [ "$stock_rc" = 15 ] && [ "$mine_rc" = 0 ]; then
		if out=$(python3 "$here/compare.py" "$stock_j" "$mine_j" --stock-exits-at-aee \
			--stock-binary="$STOCK" 2>&1); then
			log "   whole journal: $out"
			log "PASS $name (documented difference: ours boots the modem, SPEC.md section 7)"
			pass=$((pass + 1))
		else
			log "FAIL $name: $out"
			fail=$((fail + 1))
		fi
		return
	fi
	if [ "$want_mode" = "full" ] && [ "$stock_rc" != "$mine_rc" ]; then
		log "FAIL $name: exit status stock=$stock_rc ours=$mine_rc"
		fail=$((fail + 1))
		return
	fi
	if out=$(python3 "$here/compare.py" "$stock_j" "$mine_j" --stock-binary="$STOCK" 2>&1); then
		log "   whole journal: $out"
	else
		log "   whole journal: $out"
		ok=0
	fi
	if out=$(python3 "$here/compare.py" "$stock_j" "$mine_j" --dispatcher --stock-binary="$STOCK" 2>&1); then
		log "   dispatcher:    $out"
	else
		log "   dispatcher:    $out"
		ok=0
	fi
	if [ $ok -eq 1 ]; then
		log "PASS $name"
		pass=$((pass + 1))
	else
		log "FAIL $name"
		fail=$((fail + 1))
	fi
}

check_mine() {
	local name=$1 expect=$2 mode=${3:-}
	local scn mine_j rc j ok=1 bad="" pat
	if [ "$mode" = mdlog ]; then
		scn=$(scenario_mdlog "$name")
	else
		scn=$(scenario "$name")
	fi
	mine_j=$OUT/$name.mine.journal
	log ""
	log "== case $name (NON-DIFFERENTIAL: replacement only)"
	rc=$(run_one "$MINE" "$scn" "$mine_j")
	log "   ours exit $rc"
	j=$(grep -E '^(pset|write|ioctl)' "$mine_j")
	local IFS='|'
	for pat in $expect; do
		case $pat in
		'!'*)
			if printf '%s\n' "$j" | grep -Eq -- "${pat#!}"; then
				bad="$bad [unexpected ${pat#!}]"
				ok=0
			fi
			;;
		*)
			if ! printf '%s\n' "$j" | grep -Eq -- "$pat"; then
				bad="$bad [$pat]"
				ok=0
			fi
			;;
		esac
	done
	if [ $ok -eq 1 ]; then
		log "PASS $name (replacement only, no differential comparison)"
		pass=$((pass + 1))
	else
		log "FAIL $name: missing$bad"
		fail=$((fail + 1))
	fi
}

# A monitor port that only ever fails. The stock blob retries forever, so the
# two runs cannot be compared event by event; each side is checked for its own
# shape and the case is labelled NON-DIFFERENTIAL.
case_read_fail() {
	local name=$1 scn stock_j mine_j stock_rc mine_rc s_reads s_sleeps m_reads m_sleeps ok=1

	scn=$(scenario_mdlog "$name")
	stock_j=$OUT/$name.stock.journal
	mine_j=$OUT/$name.mine.journal
	log ""
	log "== case $name (NON-DIFFERENTIAL: the stock blob never stops retrying)"
	stock_rc=$(run_one "$STOCK" "$scn" "$stock_j")
	mine_rc=$(run_one "$MINE" "$scn" "$mine_j")
	s_reads=$(grep -c "read /dev/ccci_monitor .* -> errno:5" "$stock_j" || true)
	s_sleeps=$(grep -c "^sleep " "$stock_j" || true)
	m_reads=$(grep -c "read /dev/ccci_monitor .* -> errno:5" "$mine_j" || true)
	m_sleeps=$(grep -c "^sleep " "$mine_j" || true)
	log "   stock exit $stock_rc: $s_reads failed reads, $s_sleeps sleeps, then the scenario ended it"
	log "   ours  exit $mine_rc: $m_reads failed reads, $m_sleeps sleeps (100 ms each)"
	if [ "$s_reads" -lt 300 ] || [ "$s_sleeps" -ne 0 ]; then
		log "FAIL $name: expected the stock blob to spin without pausing"
		ok=0
	fi
	if [ "$m_reads" -ne 50 ] || [ "$m_sleeps" -lt 49 ] || [ "$mine_rc" != "1" ]; then
		log "FAIL $name: expected 50 attempts, a pause between them and exit 1"
		ok=0
	fi
	if [ $ok -eq 1 ]; then
		log "PASS $name"
		pass=$((pass + 1))
	else
		log "FAIL $name"
		fail=$((fail + 1))
	fi
}

# The old case 10 (a non-differential record of a stock blob crash) is gone: the
# crash was the shim dereferencing a NULL ioctl argument, and with that fixed the
# reset path is differential. See AUDIT.md finding 3.

{
	build || { log "FAIL build"; exit 1; }

	case_diff 03-no-monitor full
	case_diff 01-cold-boot full
	case_diff 02-firmware-lwg full
	case_diff 04-nvram-never-ready full
	case_diff 08-dispatcher full

	case_read_fail 09-read-fail
	case_diff 10-reset full
	case_diff 11-exception-reset full
	case_diff 12-sim-stored full
	case_diff 13-timezone full
	case_diff 14-mdtype-nvram full
	case_diff 15-recovery full
	case_diff 16-flightmode full
	case_diff 17-state-paths full
	case_diff 18-stop-start full
	case_diff 19-init-path full
	case_diff 20-fresh-boot full

	# Replacement-only cases, labelled NON-DIFFERENTIAL on purpose: the stock
	# blob's own journal for these sequences is in 08-dispatcher, which now
	# compares them; these pin the individual properties.  They run with
	# modem logging enabled (third argument "mdlog") so they pin the same
	# stock-shaped behavior the differential cases compare.
	check_mine 05-boot-handshake "pset mtk.md1.status=\"bootup\"|pset mtk.md1.status=\"ready\"|req=0x0*4307|pset mtk.md1.starttime=\"0s |write /sys/kernel/ccci/boot fd=[0-9]* 1 30|pset ctl.start=\"emdlogger1\"" mdlog

	# MD EE: only a positive persist.ril.ee.delay reaches rild, and the status
	# properties stay where the handshake left them.
	check_mine 06-ee-delay "req=0x4004432b in=d2040c00|pset mtk.md1.status=\"ready\"|!pset mtk.md1.status=\"reset\"|!pset mtk.md1.status=\"exception\"" mdlog
	check_mine 07-ee-no-delay "!req=0x4004432b|pset mtk.md1.status=\"ready\"|!pset mtk.md1.status=\"reset\"" mdlog

	# Modem logging off — the default (property unset, or any value but "1").
	# NON-DIFFERENTIAL on purpose: the stock blob has no off mode, so there is
	# no stock journal to compare against; these pin that the replacement
	# never sends ctl.start/ctl.stop for emdlogger1 while the rest of each
	# flow (status transitions, modem reset ioctls, the other services) is
	# unchanged.  21/24: a normal boot to ready.  22: early exceptions and
	# resets (17-state-paths).  23: a reset in the ready state (10-reset).
	check_mine 21-mdlog-off-boot "pset mtk.md1.status=\"ready\"|pset ctl.start=\"gsm0710muxd\"|!pset ctl.start=\"emdlogger1\"|!pset ctl.stop=\"emdlogger1\""
	check_mine 22-mdlog-off-exception "pset mtk.md1.status=\"wait to reset\"|req=0x0000430c|pset ctl.stop=\"ccci_fsd\"|pset mtk.md1.status=\"ready\"|pset ctl.start=\"gsm0710muxd\"|!pset ctl.start=\"emdlogger1\"|!pset ctl.stop=\"emdlogger1\""
	check_mine 23-mdlog-off-reset "req=0x0000430c|pset ctl.stop=\"ril-daemon-mtk\"|pset ctl.stop=\"gsm0710muxd\"|!pset ctl.start=\"emdlogger1\"|!pset ctl.stop=\"emdlogger1\""
	check_mine 24-mdlog-off-zero "pset mtk.md1.status=\"ready\"|!pset ctl.start=\"emdlogger1\"|!pset ctl.stop=\"emdlogger1\""

	# Check the emulated kernel answers in the journals: the requests must be
	# the ABI values from platform/mt705-k3.18/ccci_abi.h, on the nodes of
	# platform/mt6735-k3.18/ccci_ports.h.
	log ""
	log "== emulated kernel answers"
	check_journal() {
		local file=$1; shift
		for pat in "$@"; do
			if grep -Eq -- "$pat" "$file"; then
				log "PASS $(basename "$file"): $pat"
			else
				log "FAIL $(basename "$file"): missing $pat"
				kfail=$((kfail + 1))
			fi
		done
	}
	check_journal "$OUT/01-cold-boot.mine.journal" \
		'ioctl /dev/ccci_monitor .*req=0x4004431d ' \
		'ioctl /dev/ccci_monitor .*req=0x40044327 ' \
		'ioctl /dev/ccci_monitor .*req=0x80044316 ' \
		'ioctl /dev/ccci_monitor .*req=0x40044317 ' \
		'ioctl /dev/ccci_monitor .*req=0x40044326 ' \
		'ioctl /dev/ccci_monitor .*req=0x80044308 '
	check_journal "$OUT/08-dispatcher.mine.journal" \
		'ioctl /dev/ccci_monitor .*req=0x0*4307 ' \
		'ioctl /dev/ccci_monitor .*req=0x0*430d '
	check_journal "$OUT/15-recovery.mine.journal" \
		'ioctl /dev/ccci_monitor .*req=0x0*430d ' \
		'ioctl /dev/ccci_monitor .*req=0x8004431f ' \
		'pset ril.mux.report.case="2"'
	check_journal "$OUT/13-timezone.mine.journal" \
		'ioctl /dev/ccci_ipc_5 .*req=0x0*5006 ' \
		'ioctl /dev/ccci_ipc_5 .*req=0x0*5005 '

	# The modem reads this word as its time zone (modem_cldma.c:3178), so a
	# phone with no stored value must be told 0, never the epoch. The
	# differential comparison masks the value (the stock blob sends an
	# uninitialised stack word here), so this case pins it on its own.
	check_journal "$OUT/20-fresh-boot.mine.journal" \
		'kern ipc timezone tz=0$' \
		'ioctl /dev/ccci_ipc_5 .*req=0x0*5006 '

	# The one request this kernel refuses is the mdlog boot-data request the
	# stock blob sends too (0x4040432f, no case in port_char.c:913). Anything
	# else in that list would mean the replacement relies on a request the
	# phone's kernel does not implement.
	check_journal "$OUT/01-cold-boot.mine.journal" \
		'kern ioctl not implemented req=0x4040432f'
	stray=$(grep -h 'kern ioctl not implemented' "$OUT"/*.mine.journal |
		grep -v 'req=0x4040432f' | sort -u)
	if [ -n "$stray" ]; then
		log "FAIL a request this kernel does not implement is relied on:"
		printf '%s\n' "$stray"
		kfail=$((kfail + 1))
	else
		log "PASS no refused request besides 0x4040432f in any replacement run"
	fi

	log ""
	log "== $((pass + fail)) cases, $pass passed, $fail failed"
	if [ $fail -eq 0 ] && [ $kfail -eq 0 ]; then
		log "RESULT PASS"
	else
		log "RESULT FAIL"
	fi
} 2>&1 | tee "$LOG"

[ $KEEP -eq 0 ] || log "kept $OUT"
grep -q "RESULT PASS" "$LOG"
