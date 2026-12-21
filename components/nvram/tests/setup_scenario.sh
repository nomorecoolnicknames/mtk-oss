#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build a sandbox tree shaped like the device's NVRAM storage:
#   /nvdata ext4 with APCFG/media, /data/nvram a symlink to it, raw partitions
#   /nvram, /misc, /proinfo and the character nodes the kernel creates.
# Usage: setup_scenario.sh <dir>
set -e
d=$1
HERE=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=/dev/null
. "$HERE/device_env.sh"

# Phone values that can differ: read nvram.conf (installed under BUILD_DIR by
# tests/build.sh) with the platform defaults from the selected platform's
# nvram_platform.h (k3.18 for the CT07, k4.9 for the M5c).
if [ -n "${BUILD_DIR:-}" ]; then
    CONF=$BUILD_DIR/config/nvram.conf
else
    CONF=$NVRAM_DEV/nvram.conf
fi
NVRAM_RO_HARDWARE=$(nvram_cfg_get "$CONF" hardware "$(nvram_plat_str NVRAM_DEFAULT_HARDWARE mt6735)")
NVRAM_BOOT_MODE=$(nvram_cfg_get "$CONF" boot_mode "$(nvram_plat_str NVRAM_DEFAULT_BOOT_MODE 0)")
NVRAM_SENSOR_NODES=$(nvram_cfg_get "$CONF" sensor_nodes \
    "$(nvram_plat_str NVRAM_DEFAULT_SENSOR_NODES '/dev/gsensor /dev/gyroscope /dev/als_ps')")

rm -rf "$d"
mkdir -p "$d"/nvdata/APCFG/APRDCL "$d"/nvdata/APCFG/APRDEB "$d"/nvdata/media
mkdir -p "$d"/nvram "$d"/misc "$d"/proinfo "$d"/data "$d"/dev/block
ln -sfn ../nvdata "$d"/data/nvram
cp "$NVRAM_DEV/$NVRAM_FSTAB" "$d/data/nvram/fstab.$NVRAM_RO_HARDWARE"
for n in $NVRAM_PARTITIONS; do : >"$d/dev/block/mmcblk0p$n"; done
truncate -s "$NVRAM_NVRAM_DEV_SIZE" "$d/dev/block/mmcblk0p$NVRAM_NVRAM_PART"
truncate -s "$NVRAM_MISC_DEV_SIZE" "$d/dev/block/mmcblk0p$NVRAM_MISC_PART"
truncate -s "$NVRAM_PROINFO_DEV_SIZE" "$d/dev/block/mmcblk0p$NVRAM_PROINFO_PART"
truncate -s "$NVRAM_NVDATA_DEV_SIZE" "$d/dev/block/mmcblk0p$NVRAM_NVDATA_PART"
: >"$d/dev/mtk-adc-cali"
for n in $NVRAM_SENSOR_NODES; do : >"$d$n"; done
mkdir -p "$d"/sys/class/BOOT/BOOT/boot
printf '%s' "$NVRAM_BOOT_MODE" >"$d/sys/class/BOOT/BOOT/boot/boot_mode"
chmod 0644 "$d/sys/class/BOOT/BOOT/boot/boot_mode"
: >"$d/dev/nvram"; truncate -s "$NVRAM_NVRAM_DEV_SIZE" "$d/dev/nvram"
: >"$d/dev/misc"; truncate -s "$NVRAM_MISC_DEV_SIZE" "$d/dev/misc"
: >"$d/dev/pro_info"; truncate -s 512K "$d/dev/pro_info"
