#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the fake /proc and /sys files the audio HAL reads.

The PCM names come from the phone's kernel source, where the card's dai_link
list fixes the PCM device number (soc-pcm.c: snd_pcm_new(card, new_name, num,
...) with num the link index) and AudDrv_Def.h fixes the stream name.

usage: gen_fakefs.py <kernel audio dir> <defconfig> <test world config> <out dir> <pcm_links.txt>

<pcm_links.txt> is the device/direction table tests/gen_pcm_limits.py reads out
of the same kernel sources; with it /proc/asound/pcm carries the direction each
link really has, which the stock HAL parses.
"""
import os
import re
import sys

from kernel_cond import filter_file, read_defconfig

if len(sys.argv) != 6:
    raise SystemExit('usage: gen_fakefs.py <kernel audio dir> <defconfig> <test world config> '
                     '<out dir> <pcm_links.txt>')
kdir, conf, out = sys.argv[1], sys.argv[3], sys.argv[4]
dirs = {}
with open(sys.argv[5], errors='replace') as fh:
    for line in fh:
        parts = line.split()
        if len(parts) == 3:
            dirs[int(parts[0])] = (int(parts[1]), parts[2])
world = {}
with open(conf, errors='replace') as fh:
    for line in fh:
        line = line.strip()
        if line and not line.startswith('#') and '=' in line:
            key, value = line.split('=', 1)
            world[key.strip()] = value.strip()
defs = open(os.path.join(kdir, 'AudDrv_Def.h'), errors='replace').read()
machine = filter_file(open(os.path.join(kdir, 'mt_soc_machine.c'), errors='replace').read(),
                      read_defconfig(sys.argv[2]))

macro = dict(re.findall(r'#define\s+(\w+)\s+"([^"]*)"', defs))


def resolve(tok):
    tok = tok.strip()
    if tok.startswith('"') and tok.endswith('"'):
        return tok[1:-1]
    m = re.fullmatch(r'(?:MT_SOC_\w+)', tok)
    if m and tok in macro:
        return macro[tok]
    if tok.startswith('"') and tok.endswith('"'):
        return tok[1:-1]
    return tok


body = machine.split('mt_soc_dai_common[] = {', 1)[1]
body = body.split('.num_links', 1)[0]
links = re.findall(r'\.name\s*=\s*("[^"]*"|\w+),(.*?)\.ops\s*=', body, re.S)
if not links:
    # entries without .ops (e.g. the routing control link)
    links = [(m, '') for m in re.findall(r'\.name\s*=\s*("[^"]*"|\w+),', body)]

lines = []
for i, (name, rest) in enumerate(links):
    stream = re.search(r'\.stream_name\s*=\s*("[^"]*"|\w+),', rest)
    stream = resolve(stream.group(1)) if stream else resolve(name)
    cpu = re.search(r'\.cpu_dai_name\s*=\s*("[^"]*"|\w+),', rest)
    cpu = resolve(cpu.group(1)) if cpu else ''
    codec_dai = re.search(r'\.codec_dai_name\s*=\s*("[^"]*"|\w+),', rest)
    codec_dai = resolve(codec_dai.group(1)) if codec_dai else ''
    # The kernel prints "<stream_name> <codec_dai>-<n>" as the PCM id and name
    # (soc-pcm.c:2500-2510, sound/core/pcm.c:1213), longer than the stock
    # HAL's 100-byte fgets buffer; feed the id alone, which contains the device
    # number the stock HAL looks up.
    pcmid = stream
    if i in dirs:
        # One PCM device per link, and a link has the directions its DAIs give
        # it (sound/soc/soc-pcm.c:2464-2480); the phone prints the same.
        mask = dirs[i][0]
        name = dirs[i][1]
    else:
        mask, name = 3, pcmid
    caps = ''
    if mask & 1:
        caps += ' : playback 1'
    if mask & 2:
        caps += ' : capture 1'
    lines.append('%02d-%02d: %s :%s' % (0, i, name, caps))
    print('%2d %-22s %-30s' % (i, name, stream))

os.makedirs(os.path.join(out, 'proc/asound'), exist_ok=True)
os.makedirs(os.path.join(out, 'sys/class/switch/h2w'), exist_ok=True)
os.makedirs(os.path.join(out, 'sys/kernel/ccci'), exist_ok=True)
# libnvram reads the boot mode to decide whether this is a normal boot or a
# factory/meta boot, where it would rewrite every record.
os.makedirs(os.path.join(out, 'sys/class/BOOT/BOOT/boot'), exist_ok=True)
os.makedirs(os.path.join(out, 'proc/chip'), exist_ok=True)

open(os.path.join(out, 'proc/asound/pcm'), 'w').write('\n'.join(lines) + '\n')
# /sys/kernel/ccci/version is the port-version attribute of ccci_util: its
# subsys_initcall calls ccci_common_sysfs_init() (ccci_util_lib_main.c:34-44),
# which adds the "ccci" kobject under kernel_kobj (ccci_util_lib_sys.c:618);
# ccci_version_show() prints ccci_port_ver, which starts at 3
# (ccci_util_lib_sys.c:150-153,161).  The stock HAL reads it to choose its CCCI
# node, so the emulated world serves the phone's value.
open(os.path.join(out, 'sys/kernel/ccci/version'), 'w').write(world['ccci_version'] + '\n')
open(os.path.join(out, 'sys/class/switch/h2w/state'), 'w').write(world['h2w_state'] + '\n')
open(os.path.join(out, 'proc/fm'), 'w').write(world['fm_state'] + '\n')
open(os.path.join(out, 'proc/chip/sw_ver'), 'w').write(world['sw_ver'] + '\n')
open(os.path.join(out, 'sys/class/BOOT/BOOT/boot/boot_mode'), 'w').write(world['boot_mode'] + '\n')
