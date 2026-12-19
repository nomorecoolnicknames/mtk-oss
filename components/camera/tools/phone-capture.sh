#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# phone-capture.sh - collect, in one phone session, what the open camera pipe still needs from the
# vendor stack: which register windows the stock HAL maps, what it asks the ISP for, and what the
# ISP's registers hold while a preview runs.
#
# Run it as root, with the stock camera app already showing a preview:
#
#   adb push isp-dump phone-capture.sh /data/local/tmp/
#   adb shell su -c 'sh /data/local/tmp/phone-capture.sh -o /data/local/tmp/capture'
#   adb pull /data/local/tmp/capture
#
# What it does to the phone: it attaches strace to the running camera server for a few seconds, it
# runs isp-dump (which opens /dev/camera-isp read only and issues ISP_READ_REGISTER), and it reads
# /proc and dmesg. It writes no device register, opens no sensor node, and does not start or stop a
# stream, so the preview it is attached to keeps running.
#
# Output files and the question each one answers (the questions are the unknown rows of NOTES.md):
#
#   env.txt               date, uname, kernel version, build fingerprint, the isp-dump hash and the
#                         pid that was traced. Says which build the rest of the capture belongs to.
#   strace-camera.txt     openat/mmap2/ioctl of the camera server with argument bytes (-x).
#                         Settles: which windows the stock stack maps and on which descriptor
#                         ("whether the stock really maps the ISP block twice"), the read/write mode
#                         it opens /dev/camera-isp with, and the exact ioctl numbers and argument
#                         bytes it sends - the sequence the open pipe is compared against.
#   isp-frame.01.txt..05  five isp-dump captures 33 ms apart, i.e. one per frame at 30 fps.
#                         Settles: "the pass-1 module register values for 640x480 on this sensor"
#                         (the registers that stay the same are the configuration), which registers
#                         change per frame, whether the frame counter is written by userspace, and
#                         whether image.xsize/stride in the enqueue descriptor are bytes or words
#                         (the DMA registers read back what the hardware used).
#   isp-analog.txt        isp-dump -x: the MIPI receiver analog registers the driver itself dumps.
#                         Settles the SENINF/MIPI side as far as a read can: the DPHY settings the
#                         stock stack left behind, which the open pipe does not program today.
#   dmesg.txt             the kernel log from the end of the session.
#                         Settles: whether the sensor probed and which id it answered, whether the ISP
#                         reported DMA or interrupt errors, and whether the read of an undecoded
#                         address faulted (it would be a bus error here, not a silent zero).
#   interrupts.txt        /proc/interrupts: which ISP/CAM lines are live and how many frames arrived.
#                         Settles: which of the interrupt lines in the driver is the one carrying
#                         pass-1 done on this board, and the real frame rate.
#   logcat.txt            the last buffer, filtered for the camera tags.
#                         Settles: which HAL and which sensor mode the stock stack selected, which is
#                         the mode the captured registers belong to.
#   commands.txt          every command this script ran, so the capture can be reproduced.
#
# Nothing here is run automatically by the phone. This script is for the maintainer, not for the
# device build.
#
# Two options of isp-dump are deliberately not used here: -I reads the interrupt status registers,
# which a read may clear and take an interrupt away from the preview being traced, and -a reads the
# whole aperture, including addresses nothing has shown to be decoded. -a is available with -a below;
# -I is not, because a lost interrupt would spoil the preview the capture is taken from. Run isp-dump
# by hand if a session needs them.
set -u

PROG=$(basename "$0")
OUT=
SECONDS_TRACE=5
SERVER_PID=
DUMP_TOOL=
APERTURE=0
DRY=0

usage() {
    cat <<EOF
usage: $PROG [-o DIR] [-t SECONDS] [-p PID] [-i ISP-DUMP] [-a] [-n]
  -o DIR       output directory (default: /data/local/tmp/camera-capture)
  -t SECONDS   how long to trace the camera server (default: 5)
  -p PID       camera server pid (default: found by name)
  -i PATH      isp-dump binary (default: the one next to this script)
  -a           also read the whole ISP aperture; see NOTES.md before using it
  -n           print the commands instead of running them
EOF
}

while getopts "o:t:p:i:anh" opt; do
    case $opt in
    o) OUT=$OPTARG ;;
    t) SECONDS_TRACE=$OPTARG ;;
    p) SERVER_PID=$OPTARG ;;
    i) DUMP_TOOL=$OPTARG ;;
    a) APERTURE=1 ;;
    n) DRY=1 ;;
    h) usage; exit 0 ;;
    *) usage; exit 2 ;;
    esac
done

HERE=$(cd "$(dirname "$0")" && pwd)
[ -n "$OUT" ] || OUT=/data/local/tmp/camera-capture
[ -n "$DUMP_TOOL" ] || DUMP_TOOL=$HERE/isp-dump

say() { echo "$PROG: $*"; }
die() { echo "$PROG: $*" >&2; exit 1; }

# run <output-file> <command...>: the command's output goes to the file; a failure is reported and
# does not stop the capture, because half a capture is worth more than none.
run() {
    file=$1
    shift
    if [ "$DRY" = 1 ]; then
        echo "would run: $* > $file"
        return 0
    fi
    echo "$* > $file" >>"$OUT/commands.txt"
    if "$@" >"$file" 2>&1; then
        say "wrote $file"
    else
        say "wrote $file (the command failed, see the file)"
    fi
}

[ "$DRY" = 1 ] || [ "$(id -u)" = 0 ] || die "run me as root: su -c 'sh $0 ...'"

if [ "$DRY" = 0 ]; then
    mkdir -p "$OUT" || die "cannot create $OUT"
    : >"$OUT/commands.txt"
fi

# The camera server, in the order the trees name it: the HAL 1.0 module the CT07 ships runs inside
# the provider service on Android 11, and on older trees inside mediaserver.
if [ -z "$SERVER_PID" ] && [ "$DRY" = 0 ]; then
    for name in \
        android.hardware.camera.provider@2.4-service \
        android.hardware.camera.provider@2.5-service \
        android.hardware.camera.provider@2.6-service \
        android.hardware.camera.provider@2.7-service \
        cameraserver mediaserver; do
        pid=$(pidof "$name" 2>/dev/null | tr ' ' '\n' | head -1)
        if [ -n "${pid:-}" ]; then
            SERVER_PID=$pid
            say "camera server: $name pid $pid"
            break
        fi
    done
fi
[ -n "$SERVER_PID" ] || [ "$DRY" = 1 ] || say "no camera server found; the strace step will be skipped"

# 1. Provenance: which build, which kernel, which tool.
if [ "$DRY" = 0 ]; then
{
    echo "date: $(date)"
    echo "kernel: $(uname -a)"
    echo "version: $(cat /proc/version 2>/dev/null)"
    echo "fingerprint: $(getprop ro.build.fingerprint 2>/dev/null)"
    echo "build type: $(getprop ro.build.type 2>/dev/null)"
    echo "isp-dump: $DUMP_TOOL"
    if [ -f "$DUMP_TOOL" ]; then
        echo "isp-dump md5: $(md5sum "$DUMP_TOOL" 2>/dev/null)"
    fi
    echo "camera server pid: ${SERVER_PID:-none}"
    echo "isp node: $(ls -l /dev/camera-isp 2>/dev/null || echo missing)"
    echo "sensor nodes: $(ls -l /dev/kd_camera_hw /dev/kd_camera_hw_bus2 2>/dev/null)"
} >"$OUT/env.txt" 2>/dev/null || say "could not write $OUT/env.txt"
else
    echo "would write $OUT/env.txt"
fi

# 2. What the stock stack asks the kernel for, while it streams. strace -f follows the HAL threads.
if [ -n "$SERVER_PID" ]; then
    if [ "$DRY" = 1 ]; then
        echo "would run: strace -f -e trace=openat,mmap2,ioctl -x -o $OUT/strace-camera.txt -p $SERVER_PID & sleep $SECONDS_TRACE; kill"
    else
        echo "strace -f -e trace=openat,mmap2,ioctl -x -o $OUT/strace-camera.txt -p $SERVER_PID" \
            "& sleep $SECONDS_TRACE; kill" >>"$OUT/commands.txt"
        if command -v strace >/dev/null 2>&1; then
            strace -f -e trace=openat,mmap2,ioctl -x -o "$OUT/strace-camera.txt" -p "$SERVER_PID" &
            trace_pid=$!
            sleep "$SECONDS_TRACE"
            kill "$trace_pid" 2>/dev/null
            wait "$trace_pid" 2>/dev/null
            say "wrote $OUT/strace-camera.txt (attached ${SECONDS_TRACE}s)"
        else
            say "no strace on this phone; strace-camera.txt not written"
        fi
    fi
fi

# 3. The registers, five frames' worth and then the MIPI analog window. Read only.
if [ "$DRY" = 1 ]; then
    echo "would run: $DUMP_TOOL -n 5 -i 33 -o $OUT/isp-frame"
    echo "would run: $DUMP_TOOL -x -o $OUT/isp-analog.txt"
    [ "$APERTURE" = 1 ] && echo "would run: $DUMP_TOOL -a -o $OUT/isp-aperture.txt"
else
    [ -x "$DUMP_TOOL" ] || die "no isp-dump at $DUMP_TOOL; copy it there or pass -i"
    echo "$DUMP_TOOL -n 5 -i 33 -o isp-frame" >>"$OUT/commands.txt"
    if "$DUMP_TOOL" -n 5 -i 33 -o "$OUT/isp-frame"; then
        say "wrote $OUT/isp-frame.01.txt..05"
    else
        say "isp-dump failed; the register capture is missing (its message is above)"
    fi
    echo "$DUMP_TOOL -x -o isp-analog.txt" >>"$OUT/commands.txt"
    "$DUMP_TOOL" -x -o "$OUT/isp-analog.txt" && say "wrote $OUT/isp-analog.txt"
    if [ "$APERTURE" = 1 ]; then
        echo "$DUMP_TOOL -a -o isp-aperture.txt" >>"$OUT/commands.txt"
        "$DUMP_TOOL" -a -o "$OUT/isp-aperture.txt" && say "wrote $OUT/isp-aperture.txt"
    fi
fi

# 4. What the kernel said about it.
run "$OUT/dmesg.txt" dmesg
run "$OUT/interrupts.txt" cat /proc/interrupts
[ "$DRY" = 1 ] && echo "would run: logcat -d -s MtkCam CamDrv ISP > $OUT/logcat.txt"
if [ "$DRY" = 0 ] && command -v logcat >/dev/null 2>&1; then
    echo "logcat -d -s MtkCam CamDrv ISP > $OUT/logcat.txt" >>"$OUT/commands.txt"
    logcat -d -s MtkCam CamDrv ISP >"$OUT/logcat.txt" 2>&1 && say "wrote $OUT/logcat.txt"
fi

if [ "$DRY" = 0 ]; then
    say "capture in $OUT:"
    ls -l "$OUT"
    say "what to look at first: strace-camera.txt for the windows and the ioctls, isp-frame.01.txt"
    say "for the configuration, dmesg.txt for what the sensor and the ISP said."
fi
