#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# kernel_audio_dir.sh <kernel tree> <defconfig> - print the directory of the
# sound driver this kernel builds.
#
# The directory name differs between kernel versions (mt_soc_audio_v3 in 3.18,
# mt6735 in 4.9), so it is read from sound/soc/mediatek/Makefile: the first
# "obj-$(CONFIG_MT_SND_SOC_*) += <dir>/" whose option the defconfig sets.
set -eu
snd=$1/sound/soc/mediatek
sed -n 's/^obj-\$(\(CONFIG_MT_SND_SOC_[A-Z0-9]*\))[[:space:]]*+=[[:space:]]*\([A-Za-z0-9_]*\)\/.*/\1 \2/p' \
        "$snd/Makefile" | while read -r opt dir; do
    if grep -q "^$opt=y" "$2" && [ -f "$snd/$dir/mt_soc_machine.c" ]; then
        echo "$snd/$dir"
        break
    fi
done | grep . || { echo "kernel_audio_dir: no MT_SND_SOC driver of $snd is set in $2" >&2; exit 1; }
