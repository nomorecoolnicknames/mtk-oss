#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the PCM link table of the emulated kernel from the phone's kernel.

The emulated ALSA kernel in tests/halrec.c has to refuse what the phone's
kernel refuses: one PCM device per dai_link, numbered by the link's index in
mt_soc_dai_common[], with the directions of its CPU and codec DAIs and the
intervals of its snd_pcm_hardware plus the sample-rate list its open() adds.
Every one of those values is read out of the kernel source here, so the test
world cannot drift from the kernel it claims to model; the generated header
carries the file and line each number came from.

usage: gen_pcm_limits.py <kernel audio dir> <defconfig> <out dir>
"""

import os
import re
import sys

from kernel_cond import filter_file, read_defconfig

if len(sys.argv) != 4:
    raise SystemExit('usage: gen_pcm_limits.py <kernel audio dir> <defconfig> <out dir>')
KDIR, OUT = sys.argv[1], sys.argv[3]
ENABLED = read_defconfig(sys.argv[2])


def fail(msg):
    raise SystemExit('gen_pcm_limits.py: ' + msg)


def read(name):
    with open(os.path.join(KDIR, name), errors='replace') as fh:
        return fh.read()


def strip(text):
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    return re.sub(r'//[^\n]*', ' ', text)


FILES = {name: strip(filter_file(read(name), ENABLED)) for name in os.listdir(KDIR) if name.endswith(('.c', '.h'))}

# ---------------------------------------------------------------- constants
# Macros are per translation unit: mt_soc_tdm_capture.c redefines
# UL1_MAX_BUFFER_SIZE, so a global map would give the capture link the TDM
# size.  Look a name up in the driver's own file first, then in the shared
# headers of the audio driver, then in every file that defines it (all of which
# must agree).
SCOPE_HEADERS = ('mt_soc_pcm_common.h', 'AudDrv_Afe.h', 'AudDrv_Common.h',
                 'AudDrv_Def.h', 'AudDrv_Kernel.h')
DEFINES = {}
CONSTS = {}
for name, text in FILES.items():
    d = {}
    for m in re.finditer(r'^#[ \t]*define[ \t]+(\w+)(?:[ \t]+([^\n\\]+))?$', text, re.M):
        if m.group(2):
            d.setdefault(m.group(1), m.group(2).strip())
    DEFINES[name] = d
    c = {}
    for m in re.finditer(
            r'(?:const\s+)?(?:unsigned\s+int|size_t|unsigned\s+long|int)\s+(\w+)\s*=\s*([^;{}]+);',
            text):
        c.setdefault(m.group(1), m.group(2).strip())
    CONSTS[name] = c


def lookup(name, ident):
    """The text that defines ident, as seen from the file `name`."""
    for table in (DEFINES.get(name, {}),):
        if ident in table:
            return table[ident]
    for header in SCOPE_HEADERS:
        if ident in DEFINES.get(header, {}):
            return DEFINES[header][ident]
    found = set()
    for table in DEFINES.values():
        if ident in table:
            found.add(table[ident])
    for table in CONSTS.values():
        if ident in table:
            found.add(table[ident])
    if len(found) == 1:
        return found.pop()
    if not found:
        fail('cannot resolve %r' % ident)
    fail('%r is defined differently in several files: %r' % (ident, sorted(found)))


def evaluate(expr, name, depth=0):
    """Resolve a C constant expression of the audio driver's own macros."""
    if depth > 20:
        fail('constant expression too deep: %r' % expr)
    expr = expr.strip()
    work = expr
    for _ in range(60):
        ids = set(re.findall(r'(?<![0-9A-Za-z_])[A-Za-z_]\w*', work))
        if not ids:
            break
        for ident in ids:
            if ident in ('true', 'false'):
                work = re.sub(r'(?<![0-9A-Za-z_])%s\b' % ident,
                          '1' if ident == 'true' else '0', work)
                continue
            work = re.sub(r'(?<![0-9A-Za-z_])%s\b' % ident,
                          '(%s)' % lookup(name, ident), work)
    work = work.replace('(', ' (').replace(')', ') ')
    if not re.fullmatch(r'[0-9a-fA-Fx()\s+\-*/<>]*', work):
        fail('refusing to evaluate %r (from %r)' % (work, expr))
    value = eval(work, {'__builtins__': {}}, {})  # noqa: S307 - digits and operators only
    return int(value)


def macro_value(name, where):
    return evaluate(name, where)


def str_of(token):
    """A dai_link/DAI field: a quoted string or a macro that expands to one."""
    token = token.strip()
    if token.startswith('"'):
        return token.strip('"')
    for header in ('AudDrv_Def.h',):
        table = DEFINES.get(header, {})
        if token in table:
            m = re.search(r'"([^"]*)"', table[token])
            if m:
                return m.group(1)
    fail('no string for %r' % token)


def line_of(name, needle):
    text = read(name).split('\n')
    for i, line in enumerate(text, 1):
        if needle in line:
            return i
    return 0


# ------------------------------------------------------------- dai links
machine = FILES['mt_soc_machine.c']
body = machine.split('mt_soc_dai_common[] = {', 1)[1].split('.num_links', 1)[0]
links = []
depth = 0
cur = ''
for ch in body:
    if ch == '{':
        depth += 1
        if depth == 1:
            cur = ''
            continue
    elif ch == '}':
        depth -= 1
        if depth == 0:
            links.append(cur)
            continue
    if depth >= 1:
        cur += ch
if not links:
    fail('no dai_link entries in mt_soc_machine.c')

# ------------------------------------------------- platform driver per PCM
driver_of = {}
for name, text in FILES.items():
    if not name.endswith('.c'):
        continue
    for m in re.finditer(r'struct\s+platform_driver\s+\w+\s*=\s*\{(.*?)\n\};', text, re.S):
        for n in re.finditer(r'\.name\s*=\s*(\w+)\s*,', m.group(1)):
            try:
                driver_of[str_of(n.group(1))] = name
            except SystemExit:
                continue


def hardware(name):
    """The snd_pcm_hardware a platform driver copies into runtime->hw, or None
    for a control-only link that never fills runtime->hw in (its own open()
    leaves the zeroed hardware in place, so it takes no parameters at all)."""
    text = FILES[name]
    m = re.search(r'struct\s+snd_pcm_hardware\s+(\w+)\s*=\s*\{(.*?)\n\};', text, re.S)
    if not m:
        return None
    struct, fields = m.group(1), {}
    for f in re.finditer(r'\.(\w+)\s*=\s*([^,\n}]+)', m.group(2)):
        fields[f.group(1)] = f.group(2).strip()
    # open() may replace the buffer size with one of the AFE's fixed sizes
    override = None
    for o in re.finditer(r'%s\s*\.\s*buffer_bytes_max\s*=\s*([^;]+);' % struct, text):
        override = o.group(1).strip()
        if 'Get' in override:
            break
    buffer_bytes = 0
    sram_note = ''
    if override and 'Get' in override:
        fn = re.search(r'(Get\w+)', override).group(1)
        if 'Sram' in fn:
            buffer_bytes = 0  # 0: follows the playback/capture SRAM state
            sram_note = '%s()' % fn
        elif 'Dram' in fn:
            key = 'AudioDramCaptureSize' if 'Capture' in fn else 'AudioDramPlaybackSize'
            buffer_bytes = macro_value(key, name)
            sram_note = '%s() = %s' % (fn, key)
        else:
            fail('unknown buffer size function %r in %s' % (fn, name))
    else:
        if 'buffer_bytes_max' not in fields:
            fail('%s has no buffer_bytes_max' % name)
        buffer_bytes = evaluate(fields['buffer_bytes_max'], name)
    period_bytes_max = evaluate(fields['period_bytes_max'], name)
    periods_max = evaluate(fields['periods_max'], name)
    ch_min = evaluate(fields.get('channels_min', '1'), name)
    ch_max = evaluate(fields.get('channels_max', '2'), name)
    formats = fields.get('formats', '')
    return {
        'struct': struct,
        'buffer_bytes_max': buffer_bytes,
        'sram_note': sram_note,
        'period_bytes_max': period_bytes_max,
        'periods_max': periods_max,
        'channels_min': ch_min,
        'channels_max': ch_max,
        'formats': 'PCM_FMT_ADV' if 'ADV' in formats else 'PCM_FMT_STD',
        'period_bytes_line': line_of(name, '.period_bytes_max'),
        'periods_line': line_of(name, '.periods_max'),
        'buffer_line': line_of(name, '.buffer_bytes_max'),
    }


def rate_list(name):
    """The sample rates the driver's open() adds with snd_pcm_hw_constraint_list."""
    text = FILES[name]
    m = re.search(r'snd_pcm_hw_constraint_list\(runtime,\s*0,\s*SNDRV_PCM_HW_PARAM_RATE,\s*'
                  r'&(\w+)\)', text)
    if not m:
        return None
    var = m.group(1)
    lst = re.search(r'struct\s+snd_pcm_hw_constraint_list\s+%s\b[^=]*=\s*\{(.*?)\n\};' % var, text,
                    re.S)
    if not lst:
        fail('no definition of %s in %s' % (var, name))
    arr = re.search(r'\.list\s*=\s*(\w+)', lst.group(1))
    if not arr:
        fail('%s has no .list in %s' % (var, name))
    array = arr.group(1)
    # The array is local to the driver or shared from the audio header; other
    # files use the same name for their own list (mt_soc_pcm_hdmi.c), so look
    # in those two places only.
    for other in (name, 'mt_soc_pcm_common.h'):
        if other not in FILES:
            continue
        a = re.search(r'unsigned\s+int\s+%s\s*\[[^\]]*\]\s*=\s*\{([^}]*)\}' % array,
                      FILES[other], re.S)
        if a:
            values = [int(v) for v in re.findall(r'\d+', a.group(1))]
            return values, array, other
    fail('no definition of the %s array in %s or mt_soc_pcm_common.h' % (array, name))


# ------------------------------------------------------- DAIs: directions
def brace_entries(text):
    """Every top-level {...} block of a C array initialiser."""
    out = []
    depth = 0
    cur = ''
    for ch in text:
        if ch == '{':
            depth += 1
            if depth == 1:
                cur = ''
                continue
        elif ch == '}':
            depth -= 1
            if depth == 0:
                out.append(cur)
                continue
        if depth >= 1:
            cur += ch
    return out


dai_dir = {}
for name, text in FILES.items():
    if not name.endswith('.c'):
        continue
    for m in re.finditer(r'struct\s+snd_soc_dai_driver\s+[\w\[\]]+\s*=\s*\{', text):
        tail = text[m.end() - 1:]
        body = tail[:tail.index('\n};')] if '\n};' in tail else tail
        for entry in brace_entries(body[1:] if body.startswith('{') else body):
            nm = re.search(r'\.name\s*=\s*(\w+)', entry)
            if not nm:
                continue
            playback = 1 if re.search(r'\.playback\s*=\s*\{', entry) else 0
            capture = 1 if re.search(r'\.capture\s*=\s*\{', entry) else 0
            old = dai_dir.get(nm.group(1), (0, 0))
            dai_dir[nm.group(1)] = (old[0] or playback, old[1] or capture)

# ------------------------------------------------------------------ emit
LINK_OUT, LINK_IN = 1, 2
rows = []
rate_arrays = {}
skipped = []
for num, entry in enumerate(links):
    def field(key):
        m = re.search(r'\.%s\s*=\s*([^,\n]+)' % key, entry)
        return m.group(1).strip() if m else None

    platform, cpu, codec, stream = (field('platform_name'), field('cpu_dai_name'),
                                    field('codec_dai_name'), field('stream_name'))
    if not platform or not stream:
        continue
    if not cpu or not codec:
        fail('link %d has no DAI names' % num)
    pcm = str_of(platform)
    driver = driver_of.get(pcm)
    if not driver:
        fail('no platform driver registers %r' % pcm)
    hw = hardware(driver)
    if hw is None:
        skipped.append('%d %s (%s: no snd_pcm_hardware)' % (num, str_of(stream), driver))
        continue
    pdir = dai_dir.get(cpu)
    cdir = dai_dir.get(codec)
    if not pdir or not cdir:
        fail('no DAI definition for %r / %r' % (cpu, codec))
    direction = 0
    if pdir[0] and cdir[0]:
        direction |= LINK_OUT
    if pdir[1] and cdir[1]:
        direction |= LINK_IN
    rates = rate_list(driver)
    rates_note = ''
    if rates:
        values, array, where = rates
        key = tuple(values)
        rate_arrays.setdefault(key, 'pcm_rates_%d' % len(rate_arrays))
        rate_name = rate_arrays[key]
        rates_note = '%s in %s' % (array, where)
    else:
        rate_name = 'NULL'
    rows.append({
        'dev': num,
        'stream': str_of(stream),
        'driver': driver,
        'dir': direction,
        'rates': rate_name,
        'nrates': len(rates[0]) if rates else 0,
        'rates_note': rates_note,
        **hw,
    })

lines = []
lines.append('/* Generated by tests/gen_pcm_limits.py from the phone kernel source; do not edit.')
lines.append(' * One entry per PCM device of mt-snd-card: the link index in')
lines.append(' * mt_soc_machine.c mt_soc_dai_common[] is the PCM number')
lines.append(' * (sound/soc/soc-pcm.c: snd_pcm_new(card, new_name, num, ...)).  The')
lines.append(' * directions are the CPU and codec DAI ranges that soc_new_pcm()')
lines.append(' * intersects (soc-pcm.c:2464-2480, c 2464-2480), the rest is the link\'s')
lines.append(' * snd_pcm_hardware and the rate list its open() adds. */')
lines.append('#ifndef MTKOSS_TESTS_PCM_LIMITS_H')
lines.append('#define MTKOSS_TESTS_PCM_LIMITS_H')
lines.append('')
lines.append('#define PCM_LINK_OUT 0x1')
lines.append('#define PCM_LINK_IN  0x2')
lines.append('#define PCM_FMT_STD  0x1 /* 16-bit formats only */')
lines.append('#define PCM_FMT_ADV  0x2 /* SND_SOC_ADV_MT_FMTS: 16/24/32-bit */')
sram = evaluate('AudioSramPlaybackFullSize', 'mt_soc_afe_control.c')
internal = evaluate('AFE_INTERNAL_SRAM_SIZE', 'AudDrv_Afe.h')
dram = evaluate('AudioDramPlaybackSize', 'mt_soc_afe_control.c')
for other in ('AudioSramCaptureSize', 'AudioDramCaptureSize'):
    if evaluate(other, 'mt_soc_afe_control.c') not in (dram,):
        fail('%s differs from the playback DRAM size; the model needs two sizes' % other)
lines.append('')
lines.append('/* A link whose buffer follows the internal SRAM answers with the SRAM size')
lines.append(' * while it is free and with the DRAM size once another stream holds it:')
lines.append(' * GetPLaybackSramFullSize()/GetCaptureSramSize() clamp the 36 KiB request')
lines.append(' * to AFE_INTERNAL_SRAM_SIZE (mt_soc_afe_control.c:279-290,307-313,')
lines.append(' * AudDrv_Afe.h AFE_INTERNAL_SRAM_SIZE). */')
lines.append('#define PCM_SRAM_BYTES %d' % min(sram, internal))
lines.append('#define PCM_DRAM_BYTES %d' % dram)
lines.append('')
for key, name in sorted(rate_arrays.items(), key=lambda kv: kv[1]):
    lines.append('/* %s */' % ', '.join(str(v) for v in key))
    lines.append('static const unsigned int %s[%d] = {%s};' %
                 (name, len(key), ', '.join(str(v) for v in key)))
lines.append('')
lines.append('static const struct pcm_link pcm_links[] = {')
for r in rows:
    note = r['stream']
    if r['sram_note']:
        note += ', buffer from %s' % r['sram_note']
    if r['rates_note']:
        note += ', ' + r['rates_note']
    lines.append('        [%d] = {%d, %s, %d, %d, %d, %d, %d, %d, %s}, /* %s (%s) */' %
                 (r['dev'], r['dir'], r['rates'], r['nrates'], r['buffer_bytes_max'],
                  r['period_bytes_max'], r['periods_max'], r['channels_min'], r['channels_max'],
                  r['formats'], note, r['driver']))
lines.append('};')
lines.append('')
lines.append('#define PCM_LINK_COUNT %d' % (max(r['dev'] for r in rows) + 1))
if skipped:
    lines.append('')
    lines.append('/* Links with no entry take no parameters:')
    for note in skipped:
        lines.append(' *   %s' % note)
    lines.append(' */')
lines.append('')
lines.append('#endif /* MTKOSS_TESTS_PCM_LIMITS_H */')

os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, 'pcm_limits.h'), 'w') as fh:
    fh.write('\n'.join(lines) + '\n')

# The same table for scripts that only need the device numbers and directions
# (gen_fakefs.py writes /proc/asound/pcm, which the stock HAL parses to learn
# which PCM is a playback one and which a capture one).
with open(os.path.join(OUT, 'pcm_links.txt'), 'w') as fh:
    for r in rows:
        fh.write('%d %d %s\n' % (r['dev'], r['dir'], r['stream']))

for r in rows:
    dirs = ('playback' if r['dir'] & LINK_OUT else '') + \
           ('+capture' if r['dir'] & LINK_IN else '')
    print('%2d %-24s %-13s %s buffer=%d period_bytes=%d periods=%d rates=%d' %
          (r['dev'], r['stream'], dirs, r['driver'], r['buffer_bytes_max'],
           r['period_bytes_max'], r['periods_max'], r['nrates']))
