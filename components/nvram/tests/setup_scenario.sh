#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build a sandbox tree shaped like the device's NVRAM storage:
#   /nvdata ext4 with APCFG/media, /data/nvram a symlink to it, raw partitions
#   /nvram, /misc, /proinfo and the character nodes the kernel creates.
# Usage: setup_scenario.sh <dir>
set -e
d=$1
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=${NVRAM_DEVICE_DIR:-$(find "$REPO/devices" -mindepth 2 -maxdepth 2 -type d -name nvram -path "*/${MTKOSS_DEVICE:-ctyon-ct07}/*" | head -1)}
[ -n "$DEV" ] || { echo "no device nvram directory under $REPO/devices" >&2; exit 1; }
# shellcheck source=/dev/null
. "$DEV/fixtures/testworld.env"

# Phone values that can differ: read nvram.conf (installed under BUILD_DIR by
# tests/build.sh) with the MT6735 platform defaults as in nvram_platform.h.
if [ -n "${BUILD_DIR:-}" ]; then
    CONF=$BUILD_DIR/config/nvram.conf
else
    CONF=$DEV/nvram.conf
fi
cfg_get() { # <key> <default>
    if [ -f "$CONF" ] && grep -q "^[[:space:]]*$1[[:space:]]*=" "$CONF"; then
        sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" "$CONF" | tail -1 \
            | sed 's/[[:space:]]*$//'
    else
        printf '%s\n' "$2"
    fi
}
NVRAM_RO_HARDWARE=$(cfg_get hardware mt6735)
NVRAM_BOOT_MODE=$(cfg_get boot_mode 0)
NVRAM_SENSOR_NODES=$(cfg_get sensor_nodes "/dev/gsensor /dev/gyroscope /dev/als_ps")

rm -rf "$d"
mkdir -p "$d"/nvdata/APCFG/APRDCL "$d"/nvdata/APCFG/APRDEB "$d"/nvdata/media
mkdir -p "$d"/nvram "$d"/misc "$d"/proinfo "$d"/data "$d"/dev/block
ln -sfn ../nvdata "$d"/data/nvram
cp "$DEV/$NVRAM_FSTAB" "$d/data/nvram/fstab.$NVRAM_RO_HARDWARE"
for n in $NVRAM_PARTITIONS; do : >"$d/dev/block/mmcblk0p$n"; done
truncate -s "$NVRAM_NVRAM_DEV_SIZE" "$d/dev/block/mmcblk0p2"
truncate -s "$NVRAM_MISC_DEV_SIZE" "$d/dev/block/mmcblk0p6"
truncate -s "$NVRAM_PROINFO_DEV_SIZE" "$d/dev/block/mmcblk0p1"
truncate -s "$NVRAM_NVDATA_DEV_SIZE" "$d/dev/block/mmcblk0p18"
: >"$d/dev/mtk-adc-cali"
for n in $NVRAM_SENSOR_NODES; do : >"$d$n"; done
mkdir -p "$d"/sys/class/BOOT/BOOT/boot
printf '%s' "$NVRAM_BOOT_MODE" >"$d/sys/class/BOOT/BOOT/boot/boot_mode"
chmod 0644 "$d/sys/class/BOOT/BOOT/boot/boot_mode"
: >"$d/dev/nvram"; truncate -s "$NVRAM_NVRAM_DEV_SIZE" "$d/dev/nvram"
: >"$d/dev/misc"; truncate -s "$NVRAM_MISC_DEV_SIZE" "$d/dev/misc"
: >"$d/dev/pro_info"; truncate -s 512K "$d/dev/pro_info"
