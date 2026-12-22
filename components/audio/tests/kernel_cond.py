# SPDX-License-Identifier: Apache-2.0
"""Drop the parts of a kernel source file the phone's defconfig compiles out.

Shared by the generators of the audio test world: a control or a PCM link under
"#if 0" or under an option that is not set does not exist on the phone.
"""
import re


def read_defconfig(path):
    """The options the defconfig sets to y."""
    enabled = set()
    with open(path, errors='replace') as fh:
        for line in fh:
            key, sep, value = line.strip().partition('=')
            if sep and value == 'y' and key.startswith('CONFIG_'):
                enabled.add(key)
    return enabled


def condition_state(cond, enabled):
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


def drop_comments(text):
    """Blank the comments, keep strings and line numbers."""
    return re.sub(r'"(?:[^"\\\\\n]|\\\\.)*"|/\*.*?\*/|//[^\n]*',
                  lambda m: m.group(0) if m.group(0)[0] == '"' else '\n' * m.group(0).count('\n') or ' ',
                  text, flags=re.S)


def filter_file(raw, enabled):
    out = []
    stack = []  # (parent_active, branch_active)
    for line in drop_comments(raw).splitlines(True):
        s = line.strip()
        m = re.match(r'#\s*(ifdef|ifndef|if|else|elif|endif)\b(.*)', s)
        if m:
            kind, rest = m.group(1), m.group(2).strip()
            if kind in ('ifdef', 'ifndef', 'if'):
                parent = stack[-1][1] if stack else True
                if kind == 'ifdef':
                    st = condition_state(rest, enabled)
                elif kind == 'ifndef':
                    v = condition_state(rest, enabled)
                    st = None if v is None else (not v)
                else:
                    st = condition_state(rest, enabled)
                active = parent and (st is not False)
                stack.append((parent, active))
            elif kind == 'else' and stack:
                parent, active = stack.pop()
                # only useful for a single condition; keep conservative
                stack.append((parent, parent and not active))
            elif kind == 'elif' and stack:
                parent, active = stack.pop()
                st = condition_state(rest, enabled)
                stack.append((parent, parent and not active and (st is not False)))
            elif kind == 'endif' and stack:
                stack.pop()
            out.append(line)
            continue
        if all(a for _, a in stack):
            out.append(line)
    return ''.join(out)
