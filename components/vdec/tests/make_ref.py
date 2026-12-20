#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Reference pictures for the picture-layout and display-order checks.

  make_ref.py make <dir>          encode the clips with ffmpeg/libx264 and decode
                                  them with ffmpeg's own H.264 decoder
  make_ref.py check <ref.yuv> <out.yuv> <w> <h>
                                  compare two I420 files, all three planes

`make` writes, per clip: <name>.h264 (Annex B), <name>.dec.yuv (the reference
pictures in decode order, what tests/emu.c paints at each decoder interrupt
through EMU_PIXELS), <name>.disp.yuv (the same pictures in display order, what
the engine must hand out) and <name>.size ("<w> <h>").  The decode-to-display
mapping comes from the MP4's packet timestamps, so nothing here assumes how the
stream reorders.  No stock artifact is involved.
"""
import os
import subprocess
import sys

# name: (width, height, frames, x264 options).  320x240 has a height that is not
# a multiple of 32 (256 rows of tiles); 200x120 is cropped from 208x128 and ends
# in a partial tile column; the B-frame clips reorder with and without
# reference B pictures and cross an IDR.
CLIPS = {
    'ref-b320x240': (320, 240, 40, 'main', 'bframes=3:b-pyramid=normal:ref=3:'
                                           'keyint=20:min-keyint=20:scenecut=0'),
    'ref-b200x120': (200, 120, 24, 'main', 'bframes=2:b-pyramid=none:ref=2:'
                                           'keyint=48:scenecut=0'),
    'ref-p240x320': (240, 320, 20, 'baseline', 'ref=3:keyint=48:scenecut=0'),
}


def run(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def make(out):
    os.makedirs(out, exist_ok=True)
    for name, (w, h, n, profile, opts) in CLIPS.items():
        mp4 = os.path.join(out, name + '.mp4')
        run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i',
             'testsrc2=size=%dx%d:rate=25' % (w, h), '-frames:v', str(n),
             '-pix_fmt', 'yuv420p', '-c:v', 'libx264', '-profile:v', profile,
             '-x264-params', opts, mp4])
        run(['ffmpeg', '-v', 'error', '-y', '-i', mp4, '-c', 'copy',
             '-bsf:v', 'h264_mp4toannexb', '-f', 'h264', os.path.join(out, name + '.h264')])
        disp = os.path.join(out, name + '.disp.yuv')
        run(['ffmpeg', '-v', 'error', '-y', '-i', mp4, '-fps_mode', 'passthrough',
             '-pix_fmt', 'yuv420p', '-f', 'rawvideo', disp])
        pts = [int(x) for x in run(['ffprobe', '-v', 'error', '-select_streams', 'v:0',
                                    '-show_entries', 'packet=pts', '-of', 'csv=p=0',
                                    mp4]).split()]
        size = w * h + 2 * ((w + 1) // 2) * ((h + 1) // 2)
        data = open(disp, 'rb').read()
        if len(data) != size * len(pts):
            sys.exit('%s: %d pictures decoded, %d packets' % (name, len(data) // size, len(pts)))
        rank = {p: i for i, p in enumerate(sorted(pts))}
        with open(os.path.join(out, name + '.dec.yuv'), 'wb') as f:
            for p in pts:
                f.write(data[rank[p] * size:(rank[p] + 1) * size])
        open(os.path.join(out, name + '.size'), 'w').write('%d %d\n' % (w, h))
        os.remove(mp4)


def check(ref, out, w, h):
    cw, ch = (w + 1) // 2, (h + 1) // 2
    size = w * h + 2 * cw * ch
    a = open(ref, 'rb').read()
    b = open(out, 'rb').read()
    if len(a) != len(b):
        print('pictures: reference %d, output %d' % (len(a) // size, len(b) // size))
        return 1
    planes = (('Y', 0, w * h), ('Cb', w * h, cw * ch), ('Cr', w * h + cw * ch, cw * ch))
    bad = 0
    for i in range(len(a) // size):
        for pname, off, n in planes:
            s = i * size + off
            if a[s:s + n] != b[s:s + n]:
                diff = sum(1 for x, y in zip(a[s:s + n], b[s:s + n]) if x != y)
                print('picture %d %s: %d of %d samples differ' % (i, pname, diff, n))
                bad += 1
    print('%d pictures, %s' % (len(a) // size, 'identical' if not bad else '%d planes differ' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'make':
        make(sys.argv[2])
    elif len(sys.argv) == 6 and sys.argv[1] == 'check':
        sys.exit(check(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5])))
    else:
        sys.exit(__doc__)
