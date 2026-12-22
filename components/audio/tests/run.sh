#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test: the stock audio module and the replacement under the same
# emulated kernel, on the same inputs, compared in order.
#   tests/run.sh <outdir> [scenario...]
# Builds everything, runs both sides over every scenario (or the named ones),
# checks the emulated kernel's answers against the kernel source, and exits
# non-zero on any undeclared difference.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
device=${MTKOSS_DEVICE:-ctyon-ct07}
DEVICE=$repo/devices/$device/audio
FIXTURES=$DEVICE/fixtures
OUT=${1:?usage: run.sh <outdir>}
shift
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
STOCK=$MTKOSS_SYSROOT/system/lib/hw/audio.primary.$MTKOSS_PLATFORM.so
MODULE=$OUT/hw/audio.primary.$MTKOSS_PLATFORM.so
b=$OUT/build
mkdir -p "$b" "$OUT/logs"

world_val() { sed -n "s/^$1=//p" "$FIXTURES/test_world.conf" | head -1; }
CCCI_VERSION=$(world_val ccci_version)
ABSENT_NODES=$(world_val absent_nodes)

[ -f "$STOCK" ] || { echo "no stock module at $STOCK"; exit 2; }

say() { printf '%s\n' "$*"; }

# The guests are 32-bit Android programs.  32-bit bionic stores a thread id in
# the 16-bit owner field of pthread_mutex_t and aborts on the first mutex lock
# when the tid does not fit, so on a host whose PID counter is above 65535
# every run -- stock module and replacement alike -- dies before opening a PCM.
# Nothing measured there would mean anything, so say so instead.
check_host_pid() {
    local last
    last=$(cat /proc/sys/kernel/ns_last_pid 2>/dev/null) || return 0
    [ -n "$last" ] || return 0
    [ "$last" -le 65535 ] && return 0
    say "host pid counter is at $last, above the 65535 that 32-bit bionic accepts"
    say "every guest would abort at its first mutex lock instead of running the scenario"
    say "run this suite on a host booted recently enough that its PID counter is below 65535"
    return 1
}

scenarios_all="device play_speaker play_headset capture mode params volume play_fm play_bt call
master_sweep master_speaker master_headset master_earpiece
voice_earpiece voice_speaker voice_headset mic_gain
route_change two_streams capture_playback faults standby_write call_route call_ccci
call_reject two_calls api a11_patch call_over_music capture_level"

# Per-scenario fault injection for the recorder (see tests/halrec.c).
faults_for() {
    case $1 in
    faults) echo "HALREC_FAULT_WRITE=2:EPIPE,4:EBADFD HALREC_FAULT_READ=1:EBADFD,3:EPIPE" ;;
    *) echo "" ;;
    esac
}

# ---------------------------------------------------------------- build
build() {
    say "== build"
    "$here/build.sh" "$OUT"
}

# ---------------------------------------------------------------- run
# run_one <side> <module path> <scenario>
run_one() {
    local side=$1 mod=$2 sc=$3
    local nv=$OUT/nvram.$sc
    local raw=$b/$side.$sc.raw.log
    local fa kv
    local -a envs=()
    fa=$(faults_for "$sc")
    # Each side starts from the same storage: a fresh NVRAM tree, whose records
    # libnvram then creates from its compiled-in defaults, as on a phone that
    # never had them.  What the two sides leave behind is compared separately.
    "$here/setup_nvram.sh" "$nv" >/dev/null || return 1
    : > "$raw"
    : > "$raw.time"
    # The fault specs contain commas; qemu's -E parses its argument as a
    # comma-separated list, so pass those two variables through the
    # environment instead of -E (with -E qemu printed its usage and neither
    # side ran at all).
    env $fa "$RUN32" "${envs[@]}" \
        -E LD_PRELOAD="$b/libhalrec.so" \
        -E HALREC_LOG="$raw" \
        -E HALREC_TIME=1 \
        -E HALREC_FS="$OUT/fakefs" \
        -E HALREC_NVRAM="$nv" \
        -E HALREC_ABSENT="$ABSENT_NODES" \
        "$b/halcheck" "$mod" "$sc" > "$b/$side.$sc.steps" 2>&1
    # The driver's own noise (a dlerror line from the blob's missing AudioSystem
    # statics, the module tag) is not HAL behaviour.
    sed -i -e '/^No such file/d' -e '/^Cannot load library/d' \
        -e 's/^module tag=.*api_version=\([0-9.]*\) id=\([a-z]*\).*/module api_version=\1 id=\2 (name and author not compared)/' \
        "$b/$side.$sc.steps"
    # Sample levels are measurements: compared by check_capture_level().
    grep '^LEVEL ' "$b/$side.$sc.steps" > "$b/$side.$sc.level"
    grep '^START ' "$b/$side.$sc.steps" > "$b/$side.$sc.start"
    sed -i -e '/^LEVEL /d' -e '/^START /d' "$b/$side.$sc.steps"
    # The blob's headphone DC-offset read races with its own calibrate step: it
    # writes these two controls in some runs and not in others (blob vs blob2),
    # so they are taken out of the compared trace and reported (ctlh).
    grep '^MIXER set' "$raw" | grep -Ev '^MIXER set "Audio HP[LR] Offset"' \
        > "$b/$side.$sc.ctl"
    grep -E '^MIXER set "Audio HP[LR] Offset"' "$raw" > "$b/$side.$sc.ctlh"
    grep -E '^(PCM |EXIT )' "$raw"                  > "$b/$side.$sc.pcm"
    # The speech control channel is compared by name, like every other node:
    # /sys/kernel/ccci/version is served from $HALREC_FS (ccci_util is built
    # into this kernel, see gen_fakefs.py), so both sides must open
    # /dev/ccci_aud.  A side that opened something else is diagnosed by
    # check_world() below.
    # Device operations that decide nothing are taken out of the compared file
    # and reported separately (see devh_reason): the voice-wakeup node the blob
    # probes and this kernel does not have, and the fact that only the
    # replacement closes the speech port on the way out.
    grep -E '^(DEV |DEVW|DEVR|IOCTL)' "$raw" \
        | grep -Ev '^DEVR /dev/ccci|^IOCTL fd=[0-9]+ req=0x80044301' \
        | grep -Ev '^DEVW /dev/ccci' \
        | grep -Ev '^DEV (open|close) /dev/vow|^DEV close /dev/ccci_aud' \
        > "$b/$side.$sc.dev"
    grep -E '^DEV (open|close) /dev/vow|^DEV close /dev/ccci_aud' "$raw" \
        > "$b/$side.$sc.devh"
    # Which CCCI node was opened, and reopened: the close is a known difference
    # of its own (devh), so it does not belong here.
    grep -E '^DEV open /dev/ccci' "$raw" | sort | uniq -c \
        | sed 's/^/   /' > "$b/$side.$sc.cccinode"
    grep -Ec '^DEVR /dev/ccci|^IOCTL fd=[0-9]+ req=0x80044301' "$raw" \
        | sed 's/^/modem poll lines: /' > "$b/$side.$sc.poll"
    # The packets that reach the modem, without the node name: which node the
    # speech port is opened on is compared separately (.dev), the payloads are
    # what this file is for.
    grep -E '^DEVW /dev/ccci' "$raw" | sed 's|^DEVW /dev/ccci[a-z0-9_]* ||' > "$b/$side.$sc.ccci"
    grep -E '^PROP ' "$raw"                         > "$b/$side.$sc.prop"
    grep -E '^(FILE|open|openat|stat|access|mkdir|unlink|rename) ' "$raw" > "$b/$side.$sc.fs"
    grep '^LOG' "$raw" | sed 's/0x[0-9a-f]*/0x…/g' | sort -u > "$b/$side.$sc.log"
    {
        echo "pcm_open=$(grep -c '^PCM open' "$raw") pcm_close=$(grep -c '^PCM close' "$raw")"
        echo "dev_open=$(grep -c '^DEV open' "$raw") dev_close=$(grep -c '^DEV close' "$raw")"
        echo "hotplug=$(grep -c '^DEVR' "$raw") ioctl=$(grep -c '^IOCTL' "$raw")"
    } > "$b/$side.$sc.leak"
    find "$nv" -type f | sed "s|$nv||" | sort > "$b/$side.$sc.nvfiles"
    ( cd "$nv" && find . -type f -exec md5sum {} + | sort -k2 ) > "$b/$side.$sc.nvsum"
    return 0
}

# ---------------------------------------------------------------- world
# Verify the emulated kernel's answers against the kernel source, not just
# compare two sides that could agree in a wrong world:
#   - /sys/kernel/ccci/version reads the port version (ccci_util_lib_sys.c:
#     150-153,161; ccci_util_lib_main.c:34-44), so both sides open ccci_aud;
#   - the fake /proc/asound/pcm keeps the kernel's link-numbered PCM devices
#     (mt_soc_machine.c:848-1102, soc-pcm.c:2507);
#   - the mixer table has the controls the kernel registers for this defconfig
#     and none compiled out (CONFIG_MTK_SPEAKER off leaves out Audio_Speaker_*);
#   - the PCM limits the emulated kernel enforces are the link's own ones
#     (tests/gen_pcm_limits.py reads them out of the kernel, and
#     check_pcm_world() below re-checks the numbers the phone's log shows).
check_world() {
    local sc=$1 rc=0 side f
    f=$OUT/fakefs/sys/kernel/ccci/version
    if [ "$(cat "$f" 2>/dev/null)" != "$CCCI_VERSION" ]; then
        say "  WORLD  $f does not read $CCCI_VERSION; the speech path is not the phone's"
        rc=1
    fi
    for side in blob blob2 repl; do
        if grep -q '/dev/ccci_pcm_rx' "$b/$side.$sc.raw.log" 2>/dev/null; then
            say "  WORLD  $side opened /dev/ccci_pcm_rx: it did not see $f"
            rc=1
        fi
    done
    f=$OUT/fakefs/proc/asound/pcm
    for dev in "00-08: I2S0DL1_PLayback" "00-01: MultiMedia1_Capture" "00-02: Voice_MD1_PLayback"; do
        grep -q "^$dev" "$f" || { say "  WORLD  $f lacks $dev"; rc=1; }
    done
    f=$OUT/gen/mixer_table.h
    if grep -q '"Audio_Speaker_PGA_gain"' "$f"; then
        say "  WORLD  mixer_table.h has Audio_Speaker_PGA_gain, but CONFIG_MTK_SPEAKER is not set"
        rc=1
    fi
    for ctl in Speech_MD_USAGE 'Audio_I2S0dl1_hd_Switch' 'Audio IRQ1 CNT' 'Audio_Amp_R_Switch'; do
        grep -q "\"$ctl\"" "$f" || { say "  WORLD  mixer_table.h lacks $ctl"; rc=1; }
    done
    return $rc
}

# The emulated kernel refuses a parameter set the way sound/core/pcm_native.c
# does (PERIOD_BYTES from PERIOD_SIZE at :2099-2101, bounded by
# period_bytes_max at :2163-2165, BUFFER_BYTES by buffer_bytes_max at
# :2173-2175, empty interval means -EINVAL at :306-309).  Its limits come from
# the kernel through tests/gen_pcm_limits.py; this re-reads the source so that a
# generator mistake or a kernel change is reported instead of silently moving
# the world:
#   - device 8 (I2S0DL1) is playback only, period_bytes_max 49152 (= 48 KiB,
#     SOC_NORMAL_USE_BUFFERSIZE_MAX) and periods_max 4
#     (mt_soc_pcm_dl1_i2s0Dl1.c:134,136);
#   - its buffer is the internal SRAM (32768) until a stream takes it, then
#     36864 (mt_soc_pcm_dl1_i2s0Dl1.c:303-313, mt_soc_afe_control.c:279-290,
#     AudDrv_Afe.h:387);
#   - device 1 (UL1 capture) takes only the nine "normal" rates, so no capture
#     above 48000 (mt_soc_pcm_capture.c:351-355, mt_soc_pcm_common.h:201-204);
#   - device 2 (Voice_MD1) takes only 8000/16000/32000
#     (mt_soc_pcm_voice_md1.c:94-97).
check_pcm_world() {
    local f=$OUT/gen/pcm_limits.h rc=0 kaudio
    [ -f "$f" ] || {
        say "  WORLD  $f is missing: the emulated PCM limits were not generated"
        return 1
    }
    grep -q '#define PCM_SRAM_BYTES 32768' "$f" ||
        { say "  WORLD  $f: the SRAM clamp of GetPLaybackSramFullSize is not 32768"; rc=1; }
    grep -q '#define PCM_DRAM_BYTES 36864' "$f" ||
        { say "  WORLD  $f: the DRAM playback size is not 36864"; rc=1; }
    grep -q '\[8\] = {1, .*, 0, 49152, 4, 1, 2, PCM_FMT_ADV}' "$f" || {
        say "  WORLD  $f: device 8 is not playback-only with a 48 KiB period limit"
        rc=1
    }
    # 3.18 swaps in the SRAM size at open; 4.9 keeps UL1_MAX_BUFFER_SIZE, 48 KiB
    # (mt_soc_pcm_common.h:136).
    grep -Eq '\[1\] = \{2, pcm_rates_[0-9]*, 9, (0, 36864, 36864|49152, 49152)' "$f" ||
        { say "  WORLD  $f: device 1 is not capture-only with the nine normal rates"; rc=1; }
    grep -q '\[2\] = {3, pcm_rates_[0-9]*, 3,' "$f" ||
        { say "  WORLD  $f: device 2 does not take exactly three rates"; rc=1; }
    f=$OUT/fakefs/proc/asound/pcm
    grep -q '^00-08: I2S0DL1_PLayback .*playback 1$' "$f" ||
        { say "  WORLD  $f: 00-08 is not playback only"; rc=1; }
    grep -q '^00-01: MultiMedia1_Capture .*capture 1$' "$f" ||
        { say "  WORLD  $f: 00-01 is not capture only"; rc=1; }
    if [ -n "${MTKOSS_KERNEL_SRC:-}" ]; then
        kaudio=$("$here/kernel_audio_dir.sh" "$MTKOSS_KERNEL_SRC" \
            "$MTKOSS_KERNEL_SRC/$(cat "$FIXTURES/kernel_defconfig")")
        if [ -d "$kaudio" ]; then
            grep -q '\.period_bytes_max = SOC_NORMAL_USE_BUFFERSIZE_MAX' \
                "$kaudio/mt_soc_pcm_dl1_i2s0Dl1.c" || {
                say "  WORLD  the kernel no longer gives I2S0DL1 a 48 KiB period limit"
                rc=1
            }
            grep -q '^#define AFE_INTERNAL_SRAM_SIZE  (0x8000)' "$kaudio/AudDrv_Afe.h" ||
                { say "  WORLD  the kernel's AFE_INTERNAL_SRAM_SIZE is not 0x8000"; rc=1; }
            grep -q 'soc_normal_supported_sample_rates\[9\]' "$kaudio/mt_soc_pcm_common.h" ||
                { say "  WORLD  the kernel's normal rate list is not nine rates"; rc=1; }
        fi
    fi
    return $rc
}

# ---------------------------------------------------------------- compare
#
# Two classes of comparison, so that the exit status means something:
#
#   must   steps, ctl, pcm, ccciq, dev, cccinode
#          The behaviour the HAL is judged on: what it called, in which order,
#          which PCMs it opened and touched, which speech messages it decided to
#          send, which device operations it issued and on which node.
#
#   known  prop, fs, nvsum, leak, devh, poll, ccci
#          Differences that are a property of the world or of the stock blob's
#          own bookkeeping, listed once each with the reason.  They are printed,
#          never compared line by line.
#
# A must-match kind that differs fails the run - unless the pair (scenario,
# kind) is listed in known_diff() with a reason and the number of changed lines
# has not grown.  So a new difference, or a known one getting worse, still
# fails; only the known differences listed here with their budgets are tolerated.
must_kinds="steps ctl pcm ccciq dev cccinode"

# known_diff <scenario> <kind>: "<max changed lines>|<reason>", empty if none.
# The budget is what this code produces today: a difference that grows past it
# fails the run, so a new one cannot hide inside a known one.  SPEC.md section
# 10 and "Deliberate differences" carry the long version.
known_diff() {
    case "$1:$2" in
    capture:steps)
        echo "4|the PCM side is identical (one 48 kHz stereo link, 960-frame periods, four periods, 7680-byte reads); only the samples the client reads differ: the blob's libblisrc leaves 0xfe at the start of the second buffer (0xda on the BT uplink) where the linear converter here leaves 0x00 - SPEC.md section 4.3" ;;
    capture_playback:steps)
        echo "4|two streams at once: the blob defers its first look-after-write to the end of the capture setup and converts the capture with libblisrc, the replacement writes as soon as AudioFlinger does and converts linearly (first byte of a read) - SPEC.md section 4.3" ;;
    capture_playback:ctl)
        echo "4|two streams at once: the same control writes in the same order, but the blob applies the capture controls before its first look-after-write and the replacement before it writes at all" ;;
    capture_playback:pcm)
        echo "2|two streams at once: same links, same parameters, same writes; the output PCM is stopped and closed on close without a prior standby (SPEC.md difference 3)" ;;
    mic_gain:ctl)
        echo "12|the back microphone: the blob accepts the device and writes no path for it, the replacement applies the back microphone sequence of audio_device.xml" ;;
    mic_gain:pcm)
        echo "7|recording for VoIP: the blob also opens the playback reference link (device 9) for its echo canceller; the replacement has no echo canceller" ;;
    call_over_music:ccciq)
        echo "3|the replacement drops what a music stream writes during a call, so it does not announce it to the modem either (0x2f43, 0x2f45, 0x2f44)" ;;
    mode:ctl)
        echo "10|IN_CALL after RINGTONE: the blob re-applies the five media gains (its ringtone path leaves the device at 0x0) before Speech_MD_USAGE; the replacement has no ringtone path and does not" ;;
    mode:ccciq)
        echo "1|IN_CALL to IN_COMMUNICATION: the blob sends the sidetone message once more before speech off, the replacement goes straight to speech off" ;;
    call_reject:steps | call_reject:ccciq | call_route:steps | call_route:ctl | call_route:ccciq)
        echo "17|deliberate: the blob refuses an 8000 Hz mono stream in a call (-EINVAL), the replacement accepts it and forces the voice configuration, so the stream (and the speech path it opens) exists on our side only - SPEC.md section 10" ;;
    faults:steps)
        echo "4|the blob hides pcm_write/pcm_read errors behind its buffering and returns the full length; the replacement returns -EIO once and reopens the path (see check_faults)" ;;
    faults:ctl)
        echo "27|after EBADFD the replacement tears the path down and reopens it on the next I/O; the blob keeps the dead PCM (it relies on tinyalsa's own EPIPE retry) - see check_faults" ;;
    faults:pcm)
        echo "24|after EBADFD the replacement tears the path down and reopens it on the next I/O; the blob keeps the dead PCM (it relies on tinyalsa's own EPIPE retry) - see check_faults" ;;
    a11_patch:steps)
        echo "999|A11 audio_port_config has a flags field before ext; the blob reads device.type 4 bytes early and rejects the patch, the replacement routes (SPEC.md section 7)" ;;
    a11_patch:ctl | a11_patch:pcm)
        echo "999|the blob rejects the A11 patch (audio_port_config layout) and leaves the speaker path; the replacement routes to headset and back (SPEC.md section 7)" ;;
    play_fm:ctl | play_fm:dev)
        echo "14|FM chip control is not implemented: the blob opens /dev/fm and drives it, the replacement routes the FM PCM only" ;;
    play_bt:ctl)
        echo "4|BT SCO audio is not implemented: the blob writes the four FM/BT PGA controls for the SCO path, the replacement does not" ;;
    play_bt:steps)
        echo "4|BT SCO playback is refused by both sides (-EINVAL) and the BT DAI capture link opens on both with the same rate, channels and format; the blob reports a stereo channel mask in the config it refuses the output with, the replacement leaves the client's, and its second read starts with the blob's own resampler output (0xda) against the linear one here" ;;
    standby_write:ctl)
        echo "4|close without a prior standby: the stock HAL leaves the device path on until standby, the replacement tears it down on close (SPEC.md, deliberate differences: close without standby, and SPEC.md section 5)" ;;
    standby_write:pcm)
        echo "2|close without a prior standby: the stock HAL leaves the PCM open until standby, the replacement closes it on close (SPEC.md, deliberate differences: close without standby, and SPEC.md section 5)" ;;
    play_fm:pcm)
        echo "7|the FM links are opened with the stock parameters (44100 Hz, 32-bit frames, 2048-frame periods, two periods on FM_MRGTX; 48000 Hz, 16-bit frames, 2048-frame periods, eight periods on FM_I2S_Capture). The remaining lines are the resampler's frame rounding (for the first 480 frames the client writes libblisrc produces 442 and resample.c 441, so one write length differs by one frame), the one parameter query the replacement makes for the capture link before opening it, and the documented close-without-standby departure: the blob leaves both FM PCMs open until standby - NOTES-playback.md section 10" ;;
    two_streams:ctl)
        echo "18|two streams: the blob defers the second stream's path and PCM to its first write, the replacement opens them at open - SPEC.md section 4" ;;
    two_streams:pcm)
        # Only for a stock HAL that converts 44100 Hz while 48000 Hz is open.
        grep -q 'rate=44100' "$b/blob.two_streams.pcm" || {
            echo "8|two streams: this stock HAL runs every open stream at one rate (AudioALSASampleRateController) and converts the 44100 Hz stream to 48000 Hz, the replacement opens each at its own; the second PCM is opened at open - SPEC.md section 4"
            return
        }
        echo "4|two streams: the blob defers the second stream's PCM to its first write, the replacement opens it at open - SPEC.md section 4" ;;
    play_bt:pcm)
        echo "3|the BT capture link is read a period (4096 bytes) at a time, the blob reads the same data in 1024-byte pieces; the replacement asks for the link's limits first" ;;
    params:steps)
        # Only for a stock HAL that accepts the key.
        grep -q '^set_parameters("tty_mode=0") -> 0' "$b/blob.params.steps" &&
            echo "2|tty_mode: this stock HAL answers 0 and does nothing with it, the replacement answers -EINVAL" ;;
    route_change:ctl | route_change:pcm)
        # Only where the kernel has no headset impedance link.
        grep -q 'device=4294967295' "$b/blob.route_change.pcm" &&
            echo "5|the stock HAL runs its headset impedance probe on a link this kernel does not have (device -1) and writes the headset gain once more around it; the replacement skips the probe" ;;
    *) echo "" ;;
    esac
}

# Why a reported kind is not compared.
report_reason() {
    case $1 in
    prop) echo "properties: the blob answers its reads from its own cache in AudioSystem statics the harness does not provide, so the two sides read a different subset in a different order" ;;
    fs) echo "filesystem: the blob stats and probes vendor files (DSP images, sound-card paths) that this phone does not have and the replacement does not need" ;;
    nvsum) echo "NVRAM: the blob writes its records back on exit; the replacement only reads them" ;;
    leak) echo "handle accounting: the blob leaves the speech port and its PCMs open at exit (see devh)" ;;
    devh) echo "left out of the compared device trace: the stock module opens /dev/vow, which this kernel does not have (ENOENT), and only the replacement closes /dev/ccci_aud on the way out" ;;
    poll) echo "modem poll: the number of poll() calls on the speech port depends on when the acknowledgements arrive, which is the scheduler's business" ;;
    ccci) echo "raw speech packets: the blob's send queue can stall; the order both sides decided is compared as ccciq" ;;
    ctlh) echo "headphone DC offset: the blob writes Audio HPL/HPR Offset in some runs and not in others (its own calibrate step races with the offset read), so these writes are reported, not compared" ;;
    *) echo "" ;;
    esac
}

# Known differences, printed once at the end.  Scenarios run in parallel, so
# each one keeps its own list and run_parallel() joins them in order.
known_report=()

# Scenarios running at the same time.  Every scenario has its own storage and
# its own trace files; the timed checks (check_ack_modes) run alone.
JOBS=${MTKOSS_AUDIO_JOBS:-4}

# run_parallel <function> <scenario>...: run the function once per scenario,
# print the outputs in the order given; 1 when any of them failed.
run_parallel() {
    local fn=$1 sc rc=0 line
    shift
    for sc in "$@"; do
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
        (
            known_report=()
            "$fn" "$sc" > "$b/job.$sc.out" 2>&1
            echo $? > "$b/job.$sc.rc"
            [ ${#known_report[@]} -eq 0 ] || printf '%s\n' "${known_report[@]}"
        ) > "$b/job.$sc.known" &
    done
    wait
    for sc in "$@"; do
        cat "$b/job.$sc.out"
        [ "$(cat "$b/job.$sc.rc" 2>/dev/null)" = 0 ] || rc=1
        while IFS= read -r line; do known_report+=("$line"); done < "$b/job.$sc.known"
        rm -rf "$b/job.$sc".* "$OUT/nvram.$sc"
    done
    return $rc
}

# emit <scenario> <kind> <side>: what one side produced for that kind.  Most
# kinds are files written by run_one(); ccciq has none, because the order a side
# decided is computed from its two traces (the wire and its own log) on the spot
# - tests/ccci_queue.py explains why both are needed.
emit() {
    local sc=$1 kind=$2 side=$3
    if [ "$kind" = ccciq ]; then
        python3 "$here/ccci_queue.py" "$b/$side.$sc.raw.log" "$b/$side.$sc.ccci"
    elif [ "$kind" = pcm ]; then
        case "$sc" in
        play_fm)
            # The blob's FM capture provider reads from its own thread, so the
            # number of identical back-to-back reads varies between runs (two
            # blob runs differed by four of ~300); collapse them, and keep the
            # write payload out of the comparison: the stock HAL resamples the
            # FM stream with libblisrc and this replacement with resample.c, so
            # the samples (hash) differ while the frame counts stay within the
            # converter's rounding (NOTES-playback.md section 10).
            uniq "$b/$side.$sc.$kind" |
                sed -E 's/^(PCM write card=0 device=14 bytes=[0-9]+) first=[0-9a-f]+ hash=[0-9a-f]+$/\1/' ;;
        mic_gain)
            # As below, but two capture links are read at once, from two
            # threads: keep the first of each read between two other events.
            awk '!/^PCM read/ { split("", seen); print; next } !seen[$0]++' "$b/$side.$sc.$kind" ;;
        capture_playback)
            # One thread writes, and the blob reads from another: which transfer
            # comes first is the scheduler's choice.  Compare the link events in
            # order, then every write, then the reads (their number varies).
            grep -Ev '^PCM (read|write)' "$b/$side.$sc.$kind"
            grep '^PCM write' "$b/$side.$sc.$kind"
            grep '^PCM read' "$b/$side.$sc.$kind" | uniq ;;
        capture | capture_level | faults | play_bt)
            # The blob's capture provider reads PCM from its own thread, so the
            # number of identical back-to-back reads varies between runs and
            # with machine load; collapse consecutive identical lines for the
            # scenarios that open capture.  The device/config/bytes lines still
            # differ and are compared.
            uniq "$b/$side.$sc.$kind" ;;
        standby_write)
            # The writer thread's 200 identical buffers can land before or
            # after the standby: the stock AudioALSAStreamOut::write() retries
            # while standby() holds the stream lock (blob log "write, free CPU,
            # mLockCount 1, tryCount N"; SPEC.md section 5), so which side of
            # the teardown gets them is the scheduler's choice.  They are taken
            # out of the ordered trace here and checked for count and content
            # by check_standby_write(); the other writes and every path
            # transition stay in order.  Collapse the identical main writes
            # within each active segment too.
            grep -Ev '^PCM write .* first=005a5a00 hash=7a7a7315$' "$b/$side.$sc.$kind" |
                uniq ;;
        *) cat "$b/$side.$sc.$kind" ;;
        esac
    else
        cat "$b/$side.$sc.$kind"
    fi
}

# compare_file <scenario> <kind> <label>: 0 = same, 2 = declared known
# difference, 1 = a difference that fails the run.
compare_file() {
    local sc=$1 kind=$2 label=$3 changed kd max why
    if diff -u --label "blob.$sc.$kind" --label "repl.$sc.$kind" \
         <(emit "$sc" "$kind" blob) <(emit "$sc" "$kind" repl) \
         > "$b/diff.$sc.$kind.txt" 2>&1; then
        say "  same   $label"
        return 0
    fi
    changed=$(grep -c '^[-+][^-+]' "$b/diff.$sc.$kind.txt")
    kd=$(known_diff "$sc" "$kind")
    if [ -z "$kd" ]; then
        say "  DIFF   $label   ($changed lines, $b/diff.$sc.$kind.txt)"
        sed -n '3,12p' "$b/diff.$sc.$kind.txt" | sed 's/^/         /'
        return 1
    fi
    max=${kd%%|*}
    why=${kd#*|}
    if [ "$changed" -gt "$max" ]; then
        say "  WORSE  $label   ($changed lines, declared $max)"
        sed -n '3,12p' "$b/diff.$sc.$kind.txt" | sed 's/^/         /'
        return 1
    fi
    say "  known  $label   ($changed lines)"
    known_report+=("$sc $kind ($changed lines): $why")
    return 2
}

# A reported kind: printed in the summary with its reason, never compared.
report_file() {
    local sc=$1 kind=$2 label=$3 n why
    why=$(report_reason "$kind")
    n=$(diff -u <(emit "$sc" "$kind" blob) <(emit "$sc" "$kind" repl) 2>/dev/null \
        | grep -c '^[-+][^-+]')
    [ "$n" = 0 ] && return 0
    say "  report $label"
    known_report+=("$sc $kind ($n lines): $why")
    return 0
}

# Whether the blob itself is reproducible in this scenario: run 2 against run 1.
compare_stability() {
    local sc=$1 kind=$2
    [ -f "$b/blob2.$sc.raw.log" ] || return 0
    if diff -u --label "blob.$sc.$kind" --label "blob2.$sc.$kind" \
         <(emit "$sc" "$kind" blob) <(emit "$sc" "$kind" blob2) \
         > "$b/stable.$sc.$kind.txt" 2>&1; then
        return 0
    fi
    say "  UNSTABLE $sc.$kind: the blob does not agree with itself"
    sed -n '3,10p' "$b/stable.$sc.$kind.txt" | sed 's/^/         /'
    return 1
}

# Start-up order across the two traces: the blob opens /dev/ccci_aud (and
# starts its messenger) before it writes the three Audio VOWCFG* Data controls.
check_device_order() {
    local raw=$b/repl.device.raw.log rc=0
    local a b
    a=$(grep -n '^DEV open /dev/ccci_aud' "$raw" | head -1 | cut -d: -f1)
    b=$(grep -n '^MIXER set "Audio VOWCFG2 Data"' "$raw" | head -1 | cut -d: -f1)
    if [ -z "$a" ] || [ -z "$b" ] || [ "$a" -gt "$b" ]; then
        say "  FAIL   device: speech port must open before the VOW configuration (ccci line=${a:-none}, VOW line=${b:-none})"
        rc=1
    fi
    return $rc
}

# standby_write: every one of the 200 writer buffers and the seven main-thread
# writes must reach the PCM with the right content, wherever the writer thread
# happened to be relative to the two standbys.
check_standby_write() {
    local side raw n m rc=0
    for side in blob blob2 repl; do
        raw=$b/$side.standby_write.raw.log
        [ -f "$raw" ] || continue
        n=$(grep -c '^PCM write card=0 device=8 bytes=3528 first=005a5a00 hash=7a7a7315$' "$raw")
        m=$(grep -c '^PCM write card=0 device=8 bytes=3528 first=00000000 hash=5eebdc65$' "$raw")
        if [ "$n" != 200 ] || [ "$m" != 7 ]; then
            say "  FAIL   standby_write: $side wrote $n writer buffers and $m main buffers (expect 200 and 7)"
            rc=1
        fi
    done
    return $rc
}

# Error followed by success: the replacement must tear the path down with the
# dead PCM (so its client count stays right) and reopen it on the next I/O,
# for output and input.
# The recording has to be as loud as the stock HAL's: the emulated microphone
# carries the same tone for both, and a wrong sample width, a wrong channel or a
# missing gain shows here and in no other trace.
LEVEL_TOLERANCE_DB=3
check_capture_level() {
    local out
    out=$(paste -d ' ' "$b/blob.capture_level.level" "$b/repl.capture_level.level" |
        awk -v tol="$LEVEL_TOLERANCE_DB" '
            { n++; split($4, x, "="); split($9, y, "="); d = y[2] - x[2]; if (d < 0) d = -d
              split($5, p, "="); split($10, q, "="); dc = q[2] < 0 ? -q[2] : q[2]
              bad = ($2 $3 != $7 $8 || d > tol || dc > 50)
              printf "  %s   level %s %s: stock %s dB (dc %s), replacement %s dB (dc %s)\n", bad ? "FAIL" : "PASS", $2, $3, x[2], p[2], y[2], q[2] }
            END { if (n != 6) print "  FAIL   level: " n + 0 " measurements instead of 6" }')
    say "$out"
    # The ADC settling at the start must not come through: the tone itself peaks
    # near 1000 of 32767 (-30 dB).
    local start
    start=$(paste -d ' ' "$b/blob.capture_level.start" "$b/repl.capture_level.start" |
        awk '{ n++; split($3, x, "="); split($6, y, "=")
               printf "  %s   start %s: peak %s (stock %s)\n", (y[2] > 6000 ? "FAIL" : "PASS"), $2, y[2], x[2] }
             END { if (n != 5) print "  FAIL   start: " n + 0 " measurements instead of 5" }')
    say "$start"
    # An awk that dies prints nothing: that is a failure too.
    grep -q PASS <<< "$out" && grep -q PASS <<< "$start" && ! grep -q FAIL <<< "$out$start"
}

check_faults() {
    local raw=$b/repl.faults.raw.log rc=0
    local on off
    on=$(grep -c '^MIXER set "Ext_Speaker_Amp_Switch" = "On"' "$raw")
    off=$(grep -c '^MIXER set "Ext_Speaker_Amp_Switch" = "Off"' "$raw")
    if [ "$on" -lt 2 ] || [ "$off" -lt 3 ]; then
        say "  FAIL   faults: output path not torn down and reopened after EBADFD (speaker on=$on off=$off)"
        rc=1
    fi
    if ! grep -q '^PCM close card=0 device=1' "$b/repl.faults.pcm" ||        [ "$(grep -c '^PCM open card=0 device=1' "$b/repl.faults.pcm")" -lt 2 ]; then
        say "  FAIL   faults: input path not closed and reopened after EBADFD"
        rc=1
    fi
    if ! grep -q '^WRITE bytes=1764 ->' "$b/repl.faults.steps"; then
        say "  FAIL   faults: the scenario did not run"
        rc=1
    fi
    return $rc
}

# A11 routing: the stock blob cannot read A11's audio_port_config (the flags
# field was inserted before ext), so the differential comparison cannot judge
# this path.  Check the replacement's own route switches instead.
check_a11_patch() {
    local raw=$b/repl.a11_patch.raw.log rc=0
    local spk_off spk_on hs_gain
    # The headset gain differs from the speaker's; the values are the phone's.
    spk_off=$(grep -c '^MIXER set "Ext_Speaker_Amp_Switch" = "Off"' "$raw")
    spk_on=$(grep -c '^MIXER set "Ext_Speaker_Amp_Switch" = "On"' "$raw")
    hs_gain=$(grep '^MIXER set "Headset_PGAL_GAIN"' "$raw" | sort -u | wc -l)
    if [ "$spk_on" -lt 2 ] || [ "$spk_off" -lt 3 ] || [ "$hs_gain" -lt 2 ]; then
        say "  FAIL   a11_patch: replacement did not route speaker->headset->speaker (speaker on=$spk_on off=$spk_off headset gains=$hs_gain)"
        rc=1
    fi
    return $rc
}

compare() {
    local sc=$1 rc=0 kind r
    check_world "$sc" || rc=1
    for kind in $must_kinds; do
        if ! compare_stability "$sc" "$kind"; then
            # The blob does not agree with itself: nothing can be compared, and
            # that is the blob's property, not the replacement's failure.
            say "  skip   $kind (the blob does not agree with itself, see stable.$sc.$kind.txt)"
            known_report+=("$sc $kind (skipped): the blob produced a different trace in its two runs, so there is nothing to compare against")
            continue
        fi
        compare_file "$sc" "$kind" "$kind"
        r=$?
        [ $r = 1 ] && rc=1
    done
    for kind in prop fs nvsum leak devh poll ccci ctlh; do
        report_file "$sc" "$kind" "$kind"
    done
    # A replacement that keeps a PCM open after close is a leak; the blob's own
    # accounting is its business and is only reported.
    if [ "$sc" = standby_write ]; then
        check_standby_write || rc=1
    fi
    local o c
    o=$(sed -n 's/^pcm_open=\([0-9]*\).*/\1/p' "$b/repl.$sc.leak")
    c=$(sed -n 's/.*pcm_close=\([0-9]*\).*/\1/p' "$b/repl.$sc.leak")
    if [ "${o:-0}" != "${c:-0}" ]; then
        say "  LEAK   $sc: replacement opened $o PCMs and closed $c"
        rc=1
    fi
    return $rc
}


# Modem acknowledgement behaviour: the replacement must finish a call with a
# healthy, late, silent or resetting modem and play afterwards.  The stock HAL
# stalls or drops messages on the unhealthy ones, so these are assertions on
# the replacement only (SPEC.md deliberate differences).
# Platform defaults: run the replacement with no audio.conf at all (an empty
# configuration directory) and compare it with the stock module over the
# scenarios that exercise the configurable values (routes, speech parameters,
# supported devices, mixer tuning).  The defaults are the reference phone's
# values, so the same must-match rules apply; a default that differs from the
# reference has to be a documented difference in known_diff().
no_config_one() {
    local sc=$1 rc=0
    say "== no-config $sc"
    rm -f "$b/blob2.$sc".*
    run_one blob "$STOCK" "$sc" || rc=1
    if needs_blob2 "$sc"; then
        run_one blob2 "$STOCK" "$sc" || rc=1
    fi
    run_one repl "$MODULE" "$sc" || rc=1
    compare "$sc" || rc=1
    if [ "$sc" = device ]; then
        check_device_order || rc=1
    fi
    return $rc
}

check_no_config() {
    local rc=0 saved=$OUT/config.saved
    say "== no configuration file (platform defaults)"
    rm -rf "$saved"
    mv "$OUT/config" "$saved" || { say "  FAIL   no config directory to hide"; return 1; }
    mkdir -p "$OUT/config"
    run_parallel no_config_one device play_speaker route_change call mic_gain || rc=1
    rm -rf "$OUT/config"
    mv "$saved" "$OUT/config"
    return $rc
}

# The call-time limit and the hard timeout below are harness bounds, not the
# behaviour: on a loaded host qemu runs guest CPU work slower in wall time.
# halcheck --calibrate measures wall/CPU over a fixed loop; scale both bounds
# by that ratio so a quiet machine still enforces the 10 s behaviour limit.
calibration_factor() {
    local f
    f=$("$RUN32" "$b/halcheck" --calibrate 2>/dev/null | sed -n 's/^CAL_FACTOR //p' | head -1)
    case "$f" in
    '' | *[!0-9]*) f=100 ;;
    esac
    [ "$f" -lt 100 ] && f=100
    printf '%s\n' "$f"
}

check_ack_modes() {
    local mode rc steps raw msgs written ok ms n factor timeout_s limit_ms
    for mode in normal late none reset exception; do
        local -a acken=()
        case $mode in
        late) acken=(HALREC_ACK=late:250) ;;
        none) acken=(HALREC_ACK=none) ;;
        reset) acken=(HALREC_CCCI_ERR=6:EIO) ;;
        # The phone's second capture had the port answer ETXTBSY ("Text file
        # busy"), which is what this kernel returns while the modem is in
        # EXCEPTION (port_char.c:405-411): the port is unusable, not busy for a
        # moment, so the HAL must stop writing rather than retry every message.
        exception) acken=(HALREC_CCCI_ERR=6:ETXTBSY) ;;
        esac
        say "== ack mode: $mode"
        factor=$(calibration_factor)
        timeout_s=$(((30 * factor + 99) / 100))
        limit_ms=$(((10000 * factor + 99) / 100))
        "$here/setup_nvram.sh" "$OUT/nvram" >/dev/null || return 1
        steps=$b/ack.$mode.steps
        raw=$b/ack.$mode.raw.log
        : > "$raw"
        timeout -k 1 "$timeout_s" env "${acken[@]}" "$RUN32" \
            -E LD_PRELOAD="$b/libhalrec.so" \
            -E HALREC_LOG="$raw" \
            -E HALREC_FS="$OUT/fakefs" \
            -E HALREC_NVRAM="$OUT/nvram" \
            -E HALREC_ABSENT="$ABSENT_NODES" \
            "$b/halcheck" "$MODULE" ack_play > "$steps" 2>&1
        rc=$?
        ok=1
        if [ "$rc" = 124 ] || [ "$rc" = 137 ]; then
            say "  FAIL   replacement did not finish in ${timeout_s}s (stuck)"; ok=0
        fi
        grep -q '^set_mode(IN_CALL) -> 0$' "$steps" || { say "  FAIL   did not enter the call"; ok=0; }
        grep -q '^set_mode(NORMAL) -> 0$' "$steps" || { say "  FAIL   did not leave the call"; ok=0; }
        grep -q '^CLOSE_DEV$' "$steps" || { say "  FAIL   HAL did not shut down"; ok=0; }
        ms=$(sed -n 's/^CALL_MS //p' "$steps")
        if [ -z "$ms" ]; then
            say "  FAIL   no CALL_MS line"; ok=0
        elif [ "$ms" -gt "$limit_ms" ]; then
            say "  FAIL   call took ${ms}ms (limit ${limit_ms}ms, load factor ${factor}%)"; ok=0
        fi
        n=$(grep -c '^WRITE bytes=1764 -> 1764$' "$steps")
        [ "$n" = 2 ] || { say "  FAIL   playback after call: $n of 2 writes accepted"; ok=0; }
        grep -q '^PCM open card=0 device=[0-9]* dir=out rate=44100' "$raw" \
            || { say "  FAIL   no speaker PCM opened after the call"; ok=0; }
        msgs=$(grep -c 'ccci: queue' "$raw")
        if [ "$msgs" -lt 8 ]; then
            say "  FAIL   only $msgs speech messages decided"; ok=0
        fi
        written=$(grep -c '^DEVW /dev/ccci_aud fd=[0-9]* len=[0-9]* hash=' "$raw")
        attempts=$(grep -c '^DEVW /dev/ccci_aud' "$raw")
        if [ "$mode" = reset ] || [ "$mode" = exception ]; then
            if [ "$written" -lt 5 ]; then
                say "  FAIL   only $written speech packets written before the port failed"; ok=0
            fi
            # One attempt may fail; after that the port is known dead and the
            # remaining messages must not be written into it.
            if [ "$attempts" -gt $((written + 1)) ]; then
                say "  FAIL   $((attempts - written)) writes attempted into a dead port"; ok=0
            fi
        elif [ "$written" != "$msgs" ]; then
            say "  FAIL   $written of $msgs decided speech packets reached the port"; ok=0
        fi
        if [ "$ok" = 1 ]; then
            say "  PASS   call ${ms}ms (limit ${limit_ms}ms, load factor ${factor}%), $msgs messages decided, $written written"
        else
            return 1
        fi
    done
    return 0
}

# Scenarios with capture, call or concurrent threads can differ between two runs
# of the stock module itself; only those run the stock module twice.
stability_scenarios=" capture capture_playback faults standby_write play_fm play_bt mic_gain call
call_route call_ccci call_reject call_over_music two_calls voice_earpiece voice_speaker voice_headset "
needs_blob2() {
    case "$stability_scenarios" in
    *" $1 "*) return 0 ;;
    esac
    return 1
}

scenario_one() {
    local sc=$1 rc=0
    say "== $sc"
    run_one blob "$STOCK" "$sc"
    if needs_blob2 "$sc"; then
        run_one blob2 "$STOCK" "$sc"
    else
        rm -f "$b/blob2.$sc".*
    fi
    run_one repl "$MODULE" "$sc"
    compare "$sc" || rc=1
    case $sc in
    a11_patch) check_a11_patch || rc=1 ;;
    faults) check_faults || rc=1 ;;
    capture_level) check_capture_level || rc=1 ;;
    device) check_device_order || rc=1 ;;
    esac
    return $rc
}

case "${1:-}" in
-l | --list) say "$scenarios_all"; exit 0 ;;
esac

check_host_pid || exit 2

rm -f "$b"/diff.*.txt "$b"/stable.*.txt
build || exit 1

scenarios=("$@")
[ ${#scenarios[@]} -eq 0 ] && scenarios=($scenarios_all)

fail=0
if ! check_pcm_world; then fail=1; fi
run_parallel scenario_one "${scenarios[@]}" || fail=1
check_no_config || fail=1
check_ack_modes || fail=1

if [ ${#known_report[@]} -gt 0 ]; then
    say "== known differences (not compared, see each reason)"
    for r in "${known_report[@]}"; do say "   $r"; done
fi
if [ $fail = 0 ]; then
    say "== must-match: every scenario identical"
else
    say "== must-match: differences above"
fi
say "   logs: $b/diff.*.txt, traces: $b/*.raw.log[.time]"
[ $fail = 0 ] && say "   exit status 0: nothing differs outside the listed known differences"
exit $fail
