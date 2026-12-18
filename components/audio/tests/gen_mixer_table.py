#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate mixer_table.h for the audio tests from the phone's kernel source.

Parses the ALSA control registrations under sound/soc/mediatek/mt_soc_audio_v3
and emits the control name, type, enum values and integer range, so the
emulated tinyalsa can answer mixer_ctl_get_type() and reject an enum string
the kernel would not accept.

usage: gen_mixer_table.py <kernel audio dir> <defconfig> > mixer_table.h

Controls compiled out by the board's defconfig (for example Audio_Speaker_*
under CONFIG_MTK_SPEAKER) must not be in the table: a HAL that finds a control
the phone does not register must see NULL, not a working enum.
"""
import os
import re
import sys

if len(sys.argv) != 3:
    raise SystemExit('usage: gen_mixer_table.py <kernel audio dir> <defconfig>')
d = sys.argv[1]
defconfig = sys.argv[2]

enabled = set()
disabled = set()
if os.path.exists(defconfig):
    for line in open(defconfig, errors='replace'):
        line = line.strip()
        if line.startswith('CONFIG_') and '=' in line:
            k, v = line.split('=', 1)
            if v == 'y':
                enabled.add(k)
            else:
                disabled.add(k)
        elif line.startswith('# CONFIG_') and line.endswith('is not set'):
            k = line[2:-len(' is not set')].strip()
            disabled.add(k)


def condition_state(cond):
    """"true", "false" or None (cannot tell from the defconfig)."""
    cond = cond.strip()
    m = re.match(r'^(!)?\s*defined\s*\(?\s*(CONFIG_\w+)\s*\)?', cond)
    if m:
        name = m.group(2)
        val = name in enabled
        return (not val) if m.group(1) else val
    m = re.match(r'^(CONFIG_\w+)\s*$', cond)
    if m:
        return m.group(1) in enabled
    if re.match(r'^0$', cond):
        return False
    if re.match(r'^1$', cond):
        return True
    return None


def filter_file(raw):
    out = []
    stack = []  # (parent_active, branch_active)
    for line in raw.splitlines(True):
        s = line.strip()
        m = re.match(r'#\s*(ifdef|ifndef|if|else|elif|endif)\b(.*)', s)
        if m:
            kind, rest = m.group(1), m.group(2).strip()
            if kind in ('ifdef', 'ifndef', 'if'):
                parent = stack[-1][1] if stack else True
                if kind == 'ifdef':
                    st = condition_state(rest)
                elif kind == 'ifndef':
                    v = condition_state(rest)
                    st = None if v is None else (not v)
                else:
                    st = condition_state(rest)
                active = parent and (st is not False)
                stack.append((parent, active))
            elif kind == 'else' and stack:
                parent, active = stack.pop()
                # only useful for a single condition; keep conservative
                stack.append((parent, parent and not active))
            elif kind == 'elif' and stack:
                parent, active = stack.pop()
                st = condition_state(rest)
                stack.append((parent, parent and not active and (st is not False)))
            elif kind == 'endif' and stack:
                stack.pop()
            out.append(line)
            continue
        if all(a for _, a in stack):
            out.append(line)
    return ''.join(out)


files = [os.path.join(d, f) for f in sorted(os.listdir(d)) if f.endswith(('.c', '.h'))]
text = ''
for f in files:
    with open(f, errors='replace') as fh:
        text += filter_file(fh.read()) + '\n'

# ---- string arrays:  name[] = { "a", "b", ... };
str_arrays = {}
for m in re.finditer(r'(\w+)\s*\[\s*\]\s*=\s*\{([^}]*)\}', text):
    name, body = m.group(1), m.group(2)
    vals = re.findall(r'"([^"]*)"', body)
    if vals and 'SOC_' not in body:
        str_arrays.setdefault(name, vals)

# ---- soc_enum arrays: name[] = { SOC_ENUM_SINGLE_EXT(ARRAY_SIZE(x), x), ... }
enum_arrays = {}
for m in re.finditer(r'(\w+)\s*\[\s*\]\s*=\s*\{([^}]*SOC_ENUM[^}]*)\}', text):
    name, body = m.group(1), m.group(2)
    refs = re.findall(r'SOC_ENUM_SINGLE(?:_EXT)?\s*\(\s*ARRAY_SIZE\s*\(\s*(\w+)\s*\)\s*,\s*\1', body)
    if refs:
        enum_arrays.setdefault(name, refs)

ctl_re = re.compile(
    r'SOC_(ENUM_EXT|ENUM_SINGLE_DECL|ENUM|SINGLE_EXT|SINGLE|DOUBLE_R_S_TLV)\s*\(',
)

ctls = {}
# SOC_ENUM_EXT("name", ARR[i], get, put)
for m in re.finditer(r'SOC_ENUM_EXT\s*\(\s*"([^"]+)"\s*,\s*(\w+)\s*(?:\[\s*(\d+)\s*\])?', text):
    name, arr, idx = m.group(1), m.group(2), m.group(3)
    idx = int(idx) if idx else 0
    vals = []
    if arr in enum_arrays and idx < len(enum_arrays[arr]):
        vals = str_arrays.get(enum_arrays[arr][idx], [])
    elif arr in str_arrays:
        vals = str_arrays[arr]
    ctls[name] = ('ENUM', vals, 0, 0)

# SOC_ENUM("name", ARR[i]) / SOC_ENUM_SINGLE_DECL handled the same way
for m in re.finditer(r'SOC_ENUM\s*\(\s*"([^"]+)"\s*,\s*(\w+)\s*(?:\[\s*(\d+)\s*\])?', text):
    name, arr, idx = m.group(1), m.group(2), m.group(3)
    idx = int(idx) if idx else 0
    vals = []
    if arr in enum_arrays and idx < len(enum_arrays[arr]):
        vals = str_arrays.get(enum_arrays[arr][idx], [])
    elif arr in str_arrays:
        vals = str_arrays[arr]
    ctls.setdefault(name, ('ENUM', vals, 0, 0))

# SOC_SINGLE_EXT("name", reg, shift, max, invert, get, put) -> int control
for m in re.finditer(r'SOC_SINGLE_EXT\s*\(\s*"([^"]+)"\s*,[^,]+,[^,]+,\s*([0-9xa-fA-F]+)\s*,', text):
    name, mx = m.group(1), m.group(2)
    mx = int(mx, 0)
    ctls[name] = ('INT', [], 0, mx)

# SOC_SINGLE("name", reg, shift, max, invert)
for m in re.finditer(r'SOC_SINGLE\s*\(\s*"([^"]+)"\s*,[^,]+,[^,]+,\s*([0-9xa-fA-F]+)\s*,', text):
    name, mx = m.group(1), m.group(2)
    ctls.setdefault(name, ('INT', [], 0, int(mx, 0)))

print('/* Generated by tests/gen_mixer_table.py from the phone kernel source; do not edit. */')
print('#ifndef MIXER_TABLE_H')
print('#define MIXER_TABLE_H')
print()
REC_MAX_ENUM = 24
print('#define REC_MAX_ENUM %d' % REC_MAX_ENUM)
REC_STR = 32
print('#define REC_STR %d' % REC_STR)
print()
print('struct rec_ctl {')
print('    const char *name;')
print('    int type;            /* 0 bool, 1 int, 2 enum */')
print('    int num_enums;')
print('    const char *enums[REC_MAX_ENUM];')
print('    int min, max;')
print('};')
print()
print('static const struct rec_ctl rec_ctls[] = {')
for name in sorted(ctls):
    typ, vals, mn, mx = ctls[name]
    if typ == 'ENUM':
        if len(vals) > REC_MAX_ENUM:
            vals = vals[:REC_MAX_ENUM]
        v = ', '.join('"%s"' % x.replace('"', '') for x in vals)
        print('    { "%s", 2, %d, { %s }, 0, %d },' % (name, len(vals), v, len(vals) - 1))
    else:
        print('    { "%s", 1, 0, { 0 }, 0, %d },' % (name, mx))
print('};')
print()
print('#define REC_NUM_CTLS ((int)(sizeof(rec_ctls)/sizeof(rec_ctls[0])))')
print()
print('#endif')
