#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# setup_nvram.sh <dir> - build a tree that looks like the phone's NVRAM storage.
#
# The stock HAL reads its audio parameters through libnvram/libaudiocustparam,
# which want /data/nvram/<record>, the fstab copy at /data/nvram/fstab.mt6735,
# and the raw partitions behind it.  None of that exists on a build host and
# /data is not writable there, so tests/halrec.c rewrites those absolute paths
# into $HALREC_NVRAM and this script makes that directory look like the phone:
#
#   <root>/nvdata        the ext4 "nvdata" partition: APCFG/APRDCL, APCFG/APRDEB, media
#   <root>/data/nvram -> ../nvdata    what init does with symlink /nvdata /data/nvram
#   <root>/nvram         the raw modem region and the backup area (mmcblk0p2)
#   <root>/misc, <root>/proinfo
#   <root>/dev/block/mmcblk0p{1,2,6,18}  the partitions, as plain files
#   <root>/dev/{nvram,misc,pro_info}     the dumchar nodes libnvram falls back to
#
# The Audio_* records are not pre-filled: libnvram creates a missing record
# from its compiled-in default (NVM_ResetFileToDefault), as the phone does when
# a record is absent, so both sides read the same bytes.
#
# The fstab comes from the device layer; the record defaults are created by
# the stock libnvram from its own table when a record is absent.
set -eu
d=$1
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
device=${MTKOSS_DEVICE:-ctyon-ct07}
rm -rf "$d"
mkdir -p "$d"/nvdata/APCFG/APRDCL "$d"/nvdata/APCFG/APRDEB "$d"/nvdata/media
mkdir -p "$d"/nvram "$d"/misc "$d"/proinfo "$d"/data
ln -sfn ../nvdata "$d"/data/nvram
mkdir -p "$d"/dev/block
# The fstab and the partition numbers are the ones the NVRAM component's tests
# use for this phone.
fix=$repo/devices/$device/nvram/fixtures
. "$fix/testworld.env"
cp "$fix/fstab.mt6735" "$d"/data/nvram/fstab.mt6735
for n in $NVRAM_PARTITIONS; do : > "$d"/dev/block/mmcblk0p$n; done
truncate -s $NVRAM_NVRAM_DEV_SIZE "$d"/dev/block/mmcblk0p$NVRAM_NVRAM_PART      # nvram
truncate -s $NVRAM_MISC_DEV_SIZE "$d"/dev/block/mmcblk0p$NVRAM_MISC_PART      # misc
truncate -s $NVRAM_PROINFO_DEV_SIZE "$d"/dev/block/mmcblk0p$NVRAM_PROINFO_PART      # proinfo
truncate -s $NVRAM_NVDATA_DEV_SIZE "$d"/dev/block/mmcblk0p$NVRAM_NVDATA_PART     # nvdata
: > "$d"/dev/mtk-adc-cali                     # AUXADC calibration node
: > "$d"/dev/nvram;   truncate -s 16M "$d"/dev/nvram
: > "$d"/dev/misc;    truncate -s 1M  "$d"/dev/misc
: > "$d"/dev/pro_info; truncate -s 512K "$d"/dev/pro_info
