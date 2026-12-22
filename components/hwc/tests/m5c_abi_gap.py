#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""ABI-gap proof for the hwc component on mt6735-k4.9 (Meizu M5c).

The phone's own stock hwcomposer cannot be differentially tested against
any replacement on this kernel: the blob speaks the 3.18 display ABI and
the k4.9 kernel serves that ABI only partially.  This script proves the
gap mechanically instead of comparing runs:

1. scans the stock ELF64 blob's ioctl() call sites with
   tools/hwc-scan-calls.py (content-based, no offsets) and checks the
   vocabulary against the table documented in components/hwc/SPEC.md;
2. compiles a small program against platform/mt6735-k4.9/hwc_disp.h with
   the host C compiler in LP64 mode and reads off the ioctl words the
   kernel's mtk_disp_mgr_ioctl() switch can match (native labels plus the
   legacy shim labels - both compiled LP64, the kernel being arm64) and
   the member offsets of the present-fence structs;
3. asserts the served / unserved / served-with-swapped-outputs table.

The host compiler is used only to evaluate struct layouts; LP64 layout of
these fixed-width POD types is identical on x86-64 and aarch64, and the
header's own LP64 static asserts pin every size.  Exit status 0 only if
every assertion holds.

Usage: m5c_abi_gap.py <repo> <sysroot> <platform-dir> <outdir>
"""

import os
import re
import subprocess
import sys

# The stock blob's disp_mgr vocabulary, from the call-site scan; the VAs
# are evidence citations (components/hwc/SPEC.md, mt6735-k4.9 section).
# word -> (meaning in the 3.18 numbering the blob was built against)
EXPECTED_WORDS = {
    0x40244fc9: 'CREATE_SESSION (201)',
    0x40244fca: 'DESTROY_SESSION (202)',
    0x40244fcb: 'TRIGGER_SESSION (203)',
    0x40244fcc: 'PREPARE_INPUT_BUFFER (204)',
    0x40244fcd: 'PREPARE_OUTPUT_BUFFER (205)',
    0x44904fce: 'SET_INPUT_BUFFER (206, LP64 3.18 size 1168)',
    0x40484fcf: 'SET_OUTPUT_BUFFER (207, LP64 3.18 size 72)',
    0x40484fd0: 'GET_SESSION_INFO (208, 3.18 18-word info)',
    0x40244fd1: 'SET_SESSION_MODE (209)',
    0x40184fd5: 'WAIT_FOR_VSYNC (213)',
    0x400c4fd8: 'GET_PRESENT_FENCE (216 in 3.18 numbering)',
    0x40184fda: 'GET_DISPLAY_CAPS (218 in 3.18 numbering)',
    0x40104fdb: 'INSERT_SESSION_BUFFERS (219 in 3.18 numbering)',
}
FBIOBLANK = 0x4611  # _IO('F',17) on /dev/graphics/fb0, from setPowerMode

# Words the kernel's switch serves through the legacy shim cases
# (mtk_disp_mgr.c:2473-2487), as opposed to the native labels.
SHIM_SERVED = {0x44904fce, 0x40484fd0, 0x400c4fd8, 0x40184fda}
# Words no case label matches: mtk_disp_mgr_ioctl's default case returns
# its initial ret = -1 (mtk_disp_mgr.c:2439, default at :2530).
UNSERVED = {0x40484fcf, 0x40104fdb}

LABELS_C = r'''
#include <stdbool.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stddef.h>
#include "hwc_disp.h"
#define W(name) printf("word %s 0x%08lx\n", #name, (unsigned long)(name))
int main(void) {
    W(DISP_IOCTL_CREATE_SESSION); W(DISP_IOCTL_DESTROY_SESSION);
    W(DISP_IOCTL_TRIGGER_SESSION); W(DISP_IOCTL_PREPARE_INPUT_BUFFER);
    W(DISP_IOCTL_PREPARE_OUTPUT_BUFFER); W(DISP_IOCTL_SET_INPUT_BUFFER);
    W(DISP_IOCTL_SET_OUTPUT_BUFFER); W(DISP_IOCTL_GET_SESSION_INFO);
    W(DISP_IOCTL_SET_SESSION_MODE); W(DISP_IOCTL_GET_SESSION_MODE);
    W(DISP_IOCTL_SET_SESSION_TYPE); W(DISP_IOCTL_GET_SESSION_TYPE);
    W(DISP_IOCTL_WAIT_FOR_VSYNC); W(DISP_IOCTL_SET_MAX_LAYER_NUM);
    W(DISP_IOCTL_GET_VSYNC_FPS); W(DISP_IOCTL_SET_VSYNC_FPS);
    W(DISP_IOCTL_GET_PRESENT_FENCE); W(DISP_IOCTL_GET_IS_DRIVER_SUSPEND);
    W(DISP_IOCTL_GET_DISPLAY_CAPS); W(DISP_IOCTL_INSERT_SESSION_BUFFERS);
    W(DISP_IOCTL_FRAME_CONFIG); W(DISP_IOCTL_QUERY_VALID_LAYER);
    W(DISP_IOCTL_SET_SCENARIO); W(DISP_IOCTL_WAIT_ALL_JOBS_DONE);
    W(DISP_IOCTL_SCREEN_FREEZE);
    W(DISP_IOCTL_SET_INPUT_BUFFER_LEGACY);
    W(DISP_IOCTL_GET_SESSION_INFO_LEGACY);
    W(DISP_IOCTL_GET_PRESENT_FENCE_LEGACY);
    W(DISP_IOCTL_GET_DISPLAY_CAPS_LEGACY);
    printf("off native_fd %zu\n", offsetof(disp_present_fence, present_fence_fd));
    printf("off native_index %zu\n", offsetof(disp_present_fence, present_fence_index));
    printf("off legacy_fd %zu\n", offsetof(disp_present_fence_legacy, fence_fd));
    printf("off legacy_index %zu\n", offsetof(disp_present_fence_legacy, index));
    return 0;
}
'''


def fail(msg):
    print(f"FAIL: {msg}")
    sys.exit(1)


def main(repo, sysroot, platdir, outdir):
    platform = os.environ.get('MTKOSS_PLATFORM', 'mt6737m')
    blob = os.path.join(sysroot, 'system', 'lib64', 'hw',
                        f'hwcomposer.{platform}.so')
    if not os.path.isfile(blob):
        fail(f"stock blob not found: {blob}")

    # 1. call-site scan of the stock blob
    scan = subprocess.run(
        [sys.executable, os.path.join(repo, 'tools', 'hwc-scan-calls.py'), blob],
        capture_output=True, text=True)
    if scan.returncode != 0:
        fail(f"scanner failed: {scan.stderr.strip()}")
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, 'm5c-scan.txt'), 'w') as f:
        f.write(scan.stdout)
    found = {}
    for line in scan.stdout.splitlines():
        m = re.match(r'(0x[0-9a-f]+) ioctl cmd=(0x[0-9a-f]+) ', line)
        if m:
            found.setdefault(int(m.group(2), 16), []).append(m.group(1))
    owords = {w for w in found if (w >> 8) & 0xff == 0x4f}
    if owords != set(EXPECTED_WORDS):
        fail(f"vocabulary changed: missing "
             f"{sorted(hex(w) for w in set(EXPECTED_WORDS) - owords)}, extra "
             f"{sorted(hex(w) for w in owords - set(EXPECTED_WORDS))}")
    if FBIOBLANK not in found:
        fail("FBIOBLANK call site not found")
    print(f"ok: stock blob vocabulary matches SPEC ({len(owords)} disp_mgr "
          f"words + FBIOBLANK at {len(found[FBIOBLANK])} call sites)")

    # 2. kernel label words from the platform header (LP64)
    src = os.path.join(outdir, 'm5c-labels.c')
    exe = os.path.join(outdir, 'm5c-labels')
    with open(src, 'w') as f:
        f.write(LABELS_C)
    cc = os.environ.get('HOSTCC', 'cc')
    build = subprocess.run([cc, '-I', platdir, '-o', exe, src],
                           capture_output=True, text=True)
    if build.returncode != 0:
        fail(f"labels build failed (host C compiler in LP64 mode needed): "
             f"{build.stderr.strip()[:400]}")
    run = subprocess.run([exe], capture_output=True, text=True)
    if run.returncode != 0:
        fail("labels program failed")
    with open(os.path.join(outdir, 'm5c-labels.txt'), 'w') as f:
        f.write(run.stdout)
    native, legacy, offs = set(), set(), {}
    for line in run.stdout.splitlines():
        m = re.match(r'word (\S+) (0x[0-9a-f]+)', line)
        if m:
            (legacy if m.group(1).endswith('_LEGACY') else native
             ).add(int(m.group(2), 16))
            continue
        m = re.match(r'off (\S+) (\d+)', line)
        if m:
            offs[m.group(1)] = int(m.group(2))
    labels = native | legacy

    # 3. the served / unserved / swapped table
    served = owords & labels
    unserved = owords - labels
    if unserved != UNSERVED:
        fail(f"unserved set changed: {sorted(hex(w) for w in unserved)}")
    if served & SHIM_SERVED != SHIM_SERVED:
        fail("shim-served set changed")
    print(f"ok: {len(served)} of {len(owords)} disp_mgr words are served; "
          f"unserved: {', '.join(EXPECTED_WORDS[w] for w in sorted(unserved))}")
    for w in sorted(SHIM_SERVED):
        print(f"     shim-served: {EXPECTED_WORDS[w]}")
    coincident = served - SHIM_SERVED
    print(f"     native-label-coincident: {len(coincident)} words "
          f"(3.18 and 4.9 layouts of these structs are identical)")

    # the present fence comes back with swapped members
    if not (offs.get('native_fd') == 4 and offs.get('native_index') == 8
            and offs.get('legacy_fd') == 8 and offs.get('legacy_index') == 4):
        fail(f"present-fence offsets changed: {offs}")
    print("ok: GET_PRESENT_FENCE is shim-served but with swapped outputs "
          "(blob reads fd@4/index@8, shim writes index@4/fd@8)")

    print("OK: mt6735-k4.9 hwc ABI gap proven "
          "(2 words unserved, present fence swapped; see SPEC.md)")


if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
