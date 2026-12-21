#!/usr/bin/env python3
"""mmclean verdict proof.

Builds the loader graph of the stock system tree (DT_NEEDED edges, dlopen
string edges, mtk_omx_core.cfg edges, init-rc service roots), applies the
removals REMOVED.md describes, and checks every verdict in expected.tsv
against the computed graph.  Also re-checks the static claims behind the
verdicts (OMX loading chain, software-decoder proof, AOSP C2 coverage,
MATV absence, Widevine loader, dead daemons, open hwc/gralloc independence).

Usage: mmclean_test.py [--emit] <outdir>
  --emit   print the computed verdict table instead of comparing it with
           expected.tsv (used once to write expected.tsv)

Environment (defaults are the CT07 machine paths):
  MMCLEAN_SYSROOT  stock system tree root (contains system/)   $MTKOSS_SYSROOT
  MMCLEAN_A11      Android 11 source tree                     $MTKOSS_TREE
  MMCLEAN_KERNEL   kernel source of the running kernel         $MTKOSS_KERNEL_SRC
  MMCLEAN_DEVICE   the Android 11 device tree as built today   $MTKOSS_DEVICE_TREE
  MMCLEAN_MTKOSS   this repository                             <parent of components/>

Exit status 0 only if every check passes.
"""
import os, re, subprocess, sys

SYSROOT = os.environ.get('MMCLEAN_SYSROOT', os.environ.get('MTKOSS_SYSROOT', ''))
A11 = os.environ.get('MMCLEAN_A11', os.environ.get('MTKOSS_TREE', ''))
KERNEL = os.environ.get('MMCLEAN_KERNEL', os.environ.get('MTKOSS_KERNEL_SRC', ''))
DEVICE = os.environ.get('MMCLEAN_DEVICE', os.environ.get('MTKOSS_DEVICE_TREE', ''))
MTKOSS = os.environ.get('MMCLEAN_MTKOSS', os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
SYS = os.path.join(SYSROOT, 'system')

fails = []
def check(name, ok, detail=''):
    print(('PASS ' if ok else 'FAIL ') + name + (('  ' + detail) if detail and not ok else ''))
    if not ok:
        fails.append(name)

def run(cmd, timeout=60):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return r.stdout
    except Exception as e:
        return ''

# ---------------------------------------------------------------- ELF scan
# nodes: relpath under system/ -> {'needed': set(basename), 'strings': set(lines)}
nodes = {}
bybase = {}   # basename -> [relpath]

def scan():
    for dirpath, dirs, files in os.walk(SYS):
        for f in files:
            p = os.path.join(dirpath, f)
            try:
                with open(p, 'rb') as fh:
                    if fh.read(4) != b'\x7fELF':
                        continue
            except OSError:
                continue
            rel = os.path.relpath(p, SYS)
            d = run(['readelf', '-d', p], 30)
            needed = set(re.findall(r'\(NEEDED\).*\[([^\]]+)\]', d))
            nodes[rel] = {'needed': needed, 'strings': None, 'path': p}
            bybase.setdefault(f, []).append(rel)

def strings_of(rel):
    n = nodes[rel]
    if n['strings'] is None:
        out = run(['strings', '-a', n['path']], 120)
        n['strings'] = set(l.strip() for l in out.splitlines())
    return n['strings']

def dynsyms(rel, undefined=None):
    out = run(['readelf', '--dyn-syms', nodes[rel]['path']], 30)
    res = set()
    for line in out.splitlines():
        if ' FUNC ' not in line and ' OBJECT ' not in line:
            continue
        parts = line.split()
        if len(parts) < 8:
            continue
        is_und = ' UND ' in line
        if undefined is True and not is_und:
            continue
        if undefined is False and is_und:
            continue
        res.add(parts[7].split('@')[0])
    return res

# ---------------------------------------------------------------- graph
# edge: loader rel -> loaded basename, kind 'hard'|'soft'
U = set('''libMtkOmxCore.so libMtkOmxVdecEx.so libMtkOmxVenc.so libMtkOmxMp3Dec.so
libMtkOmxFlacDec.so libMtkOmxVorbisEnc.so libMtkOmxAdpcmDec.so libMtkOmxAdpcmEnc.so
libMtkOmxAlacDec.so libMtkOmxApeDec.so libMtkOmxG711Dec.so libMtkOmxGsmDec.so
libMtkOmxRawDec.so libstagefrighthw.so MtkCodecService libBnMtkCodec.so
libvp8dec_sa.ca7.so libvp9dec_sa.ca7.so libHEVCdec_sa.ca7.android.so libvc1dec_sa.ca7.so
libmtkjpeg.so libSwJpgCodec.so libJpgDecPipe.so libJpgEncPipe.so libmhalImageCodec.so
libdpframework.so libpq_cust.so libpq_prot.so libpqservice.so pq libgui_ext.so
libmmprofile.so libmtk_mmutils.so mmp libcam_mmp.so
liblic_divx.so liblic_s263.so libmatv_cust.so matv guiext-server
libwvdrm_L3.so libWVStreamControlAPI_L3.so
libvcodecdrv.so libvcodec_utility.so libvcodec_oal.so libvcodec_cap.so
libmp4enc_sa.ca7.so libh264enc_sa.ca7.so libh264enc_sb.ca7.so
libhevce_sb.ca7.android.so libmp4enc_xa.ca7.so libvp8enc_sa.ca7.so libmtk_drvb.so'''.split())

def build_edges():
    """-> (hard, soft): loader rel -> set of loaded rel.

    Soft (dlopen) edges are only tracked into shared libraries: a short
    binary name like "pq" or "mmp" appears inside unrelated strings
    ("a/pq", "/sys/kernel/debug/mmprofile/mmp") and proves nothing.
    """
    hard, soft = {}, {}
    for rel, n in nodes.items():
        base = os.path.basename(rel)
        for need in n['needed']:
            for tgt in bybase.get(need, []):
                hard.setdefault(rel, set()).add(tgt)
        for b, tgts in bybase.items():
            if b == base or not b.endswith('.so'):
                continue
            if b not in U and not b.startswith('libMtkOmx'):
                continue  # only track edges into the analyzed universe
            for line in strings_of(rel):
                if line == b or line.endswith('/' + b):
                    for t in tgts:
                        soft.setdefault(rel, set()).add(t)
                    break
    # mtk_omx_core.cfg edges: libMtkOmxCore.so dlopens the mapped libraries
    cfg = os.path.join(SYS, 'etc/mtk_omx_core.cfg')
    core = bybase.get('libMtkOmxCore.so', [])
    if core and os.path.exists(cfg):
        for line in open(cfg):
            f = line.split()
            if len(f) >= 3 and f[2].endswith('.so'):
                for tgt in bybase.get(f[2], []):
                    soft.setdefault(core[0], set()).add(tgt)
    return hard, soft

def loaders_of(target_rel, hard, soft, removed):
    """loaders of target after removing the files in `removed` (relpaths)."""
    hl, sl = set(), set()
    for loader, tgts in hard.items():
        if loader in removed:
            continue
        if target_rel in tgts:
            hl.add(loader)
    for loader, tgts in soft.items():
        if loader in removed:
            continue
        if target_rel in tgts:
            sl.add(loader)
    return hl, sl

# ---------------------------------------------------------------- rc parse
def rc_services(rcfiles):
    """-> {binary basename: 'enabled'|'disabled'} from init rc files."""
    svcs = {}
    for rc in rcfiles:
        if not os.path.exists(rc):
            continue
        cur = None
        for line in open(rc):
            s = line.strip()
            if s.startswith('service '):
                f = s.split()
                cur = os.path.basename(f[1]) if len(f) > 1 else None
                if cur:
                    svcs[cur] = 'enabled'
            elif s.startswith('on ') or (s and not line.startswith((' ', '\t')) and cur and not s[0].islower()):
                cur = None
            elif cur and s == 'disabled':
                svcs[cur] = 'disabled'
    return svcs

# ---------------------------------------------------------------- checks
def main():
    emit = '--emit' in sys.argv
    outdir = [a for a in sys.argv[1:] if not a.startswith('--')][0]
    os.makedirs(outdir, exist_ok=True)

    print('scanning', SYS)
    scan()
    print('  %d ELF files' % len(nodes))
    hard, soft = build_edges()

    rcfiles = ([os.path.join(DEVICE, 'rootdir', f) for f in os.listdir(os.path.join(DEVICE, 'rootdir')) if f.endswith('.rc')]
               + [os.path.join(SYS, 'etc/init', f) for f in os.listdir(os.path.join(SYS, 'etc/init')) if f.endswith('.rc')] if os.path.isdir(os.path.join(SYS, 'etc/init')) else [])
    svcs = rc_services(rcfiles)

    # ---- group OMX: the loading chain as built today
    man = open(os.path.join(DEVICE, 'manifest.xml')).read()
    check('omx.manifest: device manifest declares android.hardware.media.omx',
          'android.hardware.media.omx' in man)
    bvm = open(os.path.join(A11, 'build/make/target/product/base_vendor.mk')).read()
    check('omx.base_vendor: omx@1.0-service is in every build',
          'android.hardware.media.omx@1.0-service' in bvm)
    om = open(os.path.join(A11, 'frameworks/av/media/libstagefright/omx/OMXMaster.cpp')).read()
    check('omx.master: OMXMaster dlopens libstagefrighthw.so',
          'addPlugin("libstagefrighthw.so")' in om)
    check('omx.master: plugin load gated by vendor.media.omx (default 1)',
          'vendor.media.omx' in om)
    mc = open(os.path.join(SYS, 'etc/media_codecs.xml')).read()
    incs = re.findall(r'Include\s+href="([^"]+)"', re.sub(r'<!--.*?-->', '', mc, flags=re.S))
    check('omx.xml: stock media_codecs.xml includes the mediatek lists',
          'media_codecs_mediatek_video.xml' in incs and 'media_codecs_mediatek_audio.xml' in incs,
          str(incs))
    core_rel = bybase.get('libMtkOmxCore.so', [None])[0]
    check('omx.core: libMtkOmxCore.so reads /system/etc/mtk_omx_core.cfg',
          core_rel and '/system/etc/mtk_omx_core.cfg' in strings_of(core_rel))
    sfhw_rel = bybase.get('libstagefrighthw.so', [None])[0]
    check('omx.sfhw: libstagefrighthw.so dlopens libMtkOmxCore.so',
          sfhw_rel and 'libMtkOmxCore.so' in strings_of(sfhw_rel))
    check('omx.rc: MtkCodecService is an enabled init service',
          svcs.get('MtkCodecService') == 'enabled', str(svcs.get('MtkCodecService')))
    mc_rel = bybase.get('MtkCodecService', [None])[0]
    check('omx.rc: MtkCodecService needs libBnMtkCodec.so',
          mc_rel and 'libBnMtkCodec.so' in nodes[mc_rel]['needed'])
    bc = open(os.path.join(DEVICE, 'BoardConfig.mk')).read()
    check('omx.shim: BoardConfig shims libMtkOmxVdecEx.so (stack expected to load on A11)',
          'libMtkOmxVdecEx.so' in bc)

    # ---- group SWDEC: the four "sa" decoders are software
    for b in ['libvp8dec_sa.ca7.so', 'libvp9dec_sa.ca7.so',
              'libHEVCdec_sa.ca7.android.so', 'libvc1dec_sa.ca7.so']:
        rel = bybase.get(b, [None])[0]
        if not rel:
            check('swdec.%s: present' % b, False, 'missing from tree')
            continue
        und = dynsyms(rel, undefined=True)
        nohal = not any(s.startswith(('eHal', 'eVal')) for s in und)
        sw = dynsyms(rel, undefined=False)
        swproof = any('SwDec' in s for s in sw) or any('SwDec' in l or 'armcc' in l for l in strings_of(rel))
        check('swdec.%s: no eHal*/eVal* imports (never programs VDEC registers)' % b, nohal)
        check('swdec.%s: software decoder evidence (SwDec symbols/build lines)' % b, swproof)
    drv_rel = bybase.get('libvcodecdrv.so', [None])[0]
    drv_und = dynsyms(drv_rel, undefined=True) if drv_rel else set()
    check('swdec.drv: libvcodecdrv.so is the only lib importing eHalInit/eHalCmdProc',
          drv_rel and {'eHalInit', 'eHalCmdProc'} <= drv_und)

    # ---- group C2: coverage of the MTK-advertised formats by AOSP
    def comps(path):
        s = open(path).read()
        s = re.sub(r'<!--.*?-->', '', s, flags=re.S)
        s = re.sub(r'<!DOCTYPE[^>]*(\[[^\]]*\])?[^>]*>', '', s, flags=re.S)
        import xml.etree.ElementTree as ET
        try:
            root = ET.fromstring(s)
        except Exception:
            return []
        out = []
        for sec in ('Decoders', 'Encoders'):
            for e in root.iter(sec):
                for m in e:
                    if m.tag != 'MediaCodec':
                        continue
                    types = [t.get('name') for t in m.iter('Type')]
                    if m.get('type'):
                        types.append(m.get('type'))
                    out.append((sec, m.get('name'), types))
        return out

    mtk = []
    for f in ['media_codecs_mediatek_video.xml', 'media_codecs_mediatek_audio.xml']:
        mtk += comps(os.path.join(SYS, 'etc', f))
    c2 = []
    data = os.path.join(A11, 'frameworks/av/media/libstagefright/data')
    for f in ['media_codecs_google_c2.xml', 'media_codecs_google_c2_audio.xml',
              'media_codecs_google_c2_video.xml', 'media_codecs_sw.xml',
              'media_codecs_google_audio.xml', 'media_codecs_google_video_le.xml']:
        p = os.path.join(data, f)
        if os.path.exists(p):
            c2 += comps(p)
    cov = {'Decoders': set(), 'Encoders': set()}
    names = set()
    for sec, n, ts in c2:
        names.add(n)
        for t in ts:
            cov[sec].add(t)
    sw = open(os.path.join(data, 'media_codecs_sw.xml')).read()
    names.update(re.findall(r'<Alias name="([^"]+)"', sw))
    EXPECT_LOST = {
        ('Decoders', 'OMX.MTK.VIDEO.DECODER.VC1'), ('Decoders', 'OMX.MTK.VIDEO.DECODER.DIVX'),
        ('Decoders', 'OMX.MTK.VIDEO.DECODER.DIVX3'), ('Decoders', 'OMX.MTK.VIDEO.DECODER.XVID'),
        ('Decoders', 'OMX.MTK.VIDEO.DECODER.S263'),
        ('Decoders', 'OMX.MTK.AUDIO.DECODER.ADPCM.MS'), ('Decoders', 'OMX.MTK.AUDIO.DECODER.ADPCM.DVI'),
        ('Decoders', 'OMX.MTK.AUDIO.DECODER.WMA'), ('Decoders', 'OMX.MTK.AUDIO.DECODER.WMAPRO'),
        ('Decoders', 'OMX.MTK.AUDIO.DECODER.APE'), ('Decoders', 'OMX.MTK.AUDIO.DECODER.ALAC'),
        ('Decoders', 'OMX.dolby.ac3.decoder'), ('Decoders', 'OMX.dolby.ec3.decoder'),
        ('Encoders', 'OMX.MTK.AUDIO.ENCODER.VORBIS'),
        ('Encoders', 'OMX.MTK.AUDIO.ENCODER.ADPCM.MS'), ('Encoders', 'OMX.MTK.AUDIO.ENCODER.ADPCM.DVI'),
    }
    lost = set()
    for sec, n, ts in mtk:
        if not (n.startswith('OMX.MTK') or n.startswith('OMX.dolby')):
            continue
        if n not in names and not any(t in cov[sec] for t in ts):
            lost.add((sec, n))
    check('c2.coverage: lost formats are exactly the documented set',
          lost == EXPECT_LOST, 'computed %s' % sorted(lost))
    check('c2.coverage: c2.android.vp8/vp9/hevc/mpeg2 decoders exist (replace the sa libs)',
          {'c2.android.vp8.decoder', 'c2.android.vp9.decoder', 'c2.android.hevc.decoder',
           'c2.android.mpeg2.decoder'} <= names)
    # advertised but unmapped in mtk_omx_core.cfg (broken already on stock)
    cfg = open(os.path.join(SYS, 'etc/mtk_omx_core.cfg')).read()
    mapped = set(re.findall(r'^(OMX\.[^\s]+)', cfg, re.M))
    advertised = {n for sec, n, ts in mtk if n.startswith(('OMX.MTK', 'OMX.dolby'))}
    unmapped = advertised - mapped
    check('c2.cfg: advertised-but-unmapped components are only the dolby pair (no lib on stock either)',
          unmapped == {'OMX.dolby.ac3.decoder', 'OMX.dolby.ec3.decoder'}, str(sorted(unmapped)))

    # ---- group MATV
    matv_rel = bybase.get('libmatv_cust.so', [None])[0]
    check('matv.present: stock libmatv_cust.so is in the tree', bool(matv_rel))
    if matv_rel:
        exp = dynsyms(matv_rel, undefined=False)
        users = {}
        for rel in nodes:
            if rel == matv_rel:
                continue
            u = dynsyms(rel, undefined=True) & exp
            if u:
                users[rel] = sorted(u)
        check('matv.symbols: no ELF in the tree imports any libmatv_cust export', not users, str(users))
        camdrv = bybase.get('libcamdrv.so', [None])[0]
        check('matv.camdrv: libcamdrv.so has DT_NEEDED libmatv_cust.so but imports no symbol',
              camdrv and 'libmatv_cust.so' in nodes[camdrv]['needed'] and not users.get(camdrv))
        ver = run(['readelf', '-V', nodes[camdrv]['path']], 30) if camdrv else ''
        check('matv.camdrv: libcamdrv.so needs no symbol version from libmatv_cust.so',
              'File: libmatv_cust.so' not in ver)
    defconfig = open(os.path.join(KERNEL, 'arch/arm64/configs/ct07_go_defconfig')).read()
    check('matv.kernel: no MATV config in ct07_go_defconfig', 'MATV' not in defconfig.upper())
    mk = open(os.path.join(KERNEL, 'drivers/misc/mediatek/Makefile')).read() + \
         open(os.path.join(KERNEL, 'drivers/misc/mediatek/Kconfig')).read()
    check('matv.kernel: no matv driver in drivers/misc/mediatek Makefile/Kconfig', 'matv' not in mk.lower())
    found = run(['find', os.path.join(KERNEL, 'drivers'), '-maxdepth', '4', '-iname', '*matv*'], 60)
    check('matv.kernel: no matv file anywhere under drivers/', not found.strip(), found)
    devrc = ''
    for f in rcfiles:
        if os.path.exists(f):
            devrc += open(f).read()
    check('matv.rc: no init service or start trigger for bin/matv',
          not re.search(r'(service|start)\s+\S*matv', devrc, re.I))
    check('matv.rc: /dev/MATV chmod lines exist but the node has no driver',
          '/dev/MATV' in devrc)

    # ---- group WVDRM
    mediadrm = os.path.join(SYS, 'vendor/lib/mediadrm')
    md = os.listdir(mediadrm) if os.path.isdir(mediadrm) else []
    check('wvdrm.path: /vendor/lib/mediadrm holds only clearkey', md == ['libdrmclearkeyplugin.so'], str(md))
    wv = bybase.get('libwvdrm_L3.so', [None])[0]
    check('wvdrm.path: libwvdrm_L3.so sits in vendor/lib, not vendor/lib/mediadrm',
          wv == 'vendor/lib/libwvdrm_L3.so', str(wv))
    lp = open(os.path.join(A11, 'hardware/interfaces/drm/1.0/default/LegacyPluginPath.cpp')).read()
    check('wvdrm.loader: drm@1.0 default service scans only /vendor/lib/mediadrm',
          '"/vendor/lib/mediadrm"' in lp)
    dm = open(os.path.join(DEVICE, 'device.mk')).read()
    check('wvdrm.loader: device builds android.hardware.drm@1.0-service (which would load plugins)',
          'android.hardware.drm@1.0-service' in dm)
    wvusers = []
    for rel in nodes:
        if os.path.basename(rel) in ('libwvdrm_L3.so', 'libWVStreamControlAPI_L3.so'):
            continue
        if 'libwvdrm_L3.so' in nodes[rel]['needed'] or 'libWVStreamControlAPI_L3.so' in nodes[rel]['needed']:
            wvusers.append(rel + ' (NEEDED)')
        else:
            st = strings_of(rel)
            if 'libwvdrm_L3.so' in st or 'libWVStreamControlAPI_L3.so' in st:
                wvusers.append(rel + ' (string)')
    check('wvdrm.loader: no other ELF references the widevine libs', not wvusers, str(wvusers))

    # ---- group DAEMONS
    check('daemon.pq: pq service exists but is disabled', svcs.get('pq') == 'disabled', str(svcs.get('pq')))
    check('daemon.pq: nothing starts pq', not re.search(r'start\s+pq\b', devrc))
    for b in ['mmp', 'guiext-server', 'matv']:
        check('daemon.%s: no init service starts it' % b, b not in svcs, str(svcs.get(b)))
    pq_rel = bybase.get('pq', [None])[0]
    check('daemon.pq: bin/pq needs libdpframework/libpq_cust/libpqservice (pq libs stay while dpframework stays)',
          pq_rel and {'libdpframework.so', 'libpq_cust.so', 'libpqservice.so'} <= nodes[pq_rel]['needed'])

    # ---- group OPENHWC: the open hwc/gralloc do not use dpframework
    bad = []
    for comp in ['hwc', 'graphics']:
        srcdir = os.path.join(MTKOSS, 'components', comp)
        for dirpath, dirs, files in os.walk(srcdir):
            if '/tests' in dirpath or dirpath.endswith('/tests'):
                continue
            for f in files:
                if not f.endswith(('.c', '.h', '.cpp')):
                    continue
                s = open(os.path.join(dirpath, f)).read()
                if re.search(r'dpframework|DpBlitStream|libpq', s):
                    bad.append(os.path.join(dirpath, f))
    check('openhwc: no dpframework/DpBlitStream/libpq reference in open hwc/graphics sources',
          not bad, str(bad))

    # ---- group GRAPH: verdicts against the computed loader graph
    # Removals REMOVED.md applies directly (files deleted from the image);
    # everything else in the drop set goes because nothing loads it anymore.
    R0 = {'lib/libstagefrighthw.so', 'bin/MtkCodecService'}
    expected = {}
    exppath = os.path.join(HERE, 'expected.tsv')
    if os.path.exists(exppath):
        for line in open(exppath):
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            f = line.split('\t')
            expected[f[0]] = f[1:]
    # delete-* verdicts drop the file; stub/keep-* verdicts keep a file of
    # that soname in the image (the stub replaces the content, not the name)
    D = {b for b, v in expected.items() if v and v[0].startswith('delete')}

    rows = []
    for base in sorted(U):
        tgts = bybase.get(base, [])
        if not tgts:
            rows.append((base, 'ABSENT', '-', '-'))
            continue
        rel = tgts[0]
        removed = set(R0) | {r for r in nodes if os.path.basename(r) in D}
        hl, sl = loaders_of(rel, hard, soft, removed)
        hl = {l for l in hl if os.path.basename(l) not in D}
        sl = {l for l in sl if os.path.basename(l) not in D}
        rows.append((base, rel, ','.join(sorted(hl)) or '-', ','.join(sorted(sl)) or '-'))

    if emit:
        for base, rel, hl, sl in rows:
            ver = expected.get(base, ['?'])[0] if expected else '?'
            risk = sl if ver.startswith('delete') else '-'
            print('%s\t%s\t%s\t%s\t%s' % (base, ver, hl, sl, risk))
        return 0

    # verify: computed loaders match expected.tsv exactly on every row.
    # delete-* rows additionally prove the closure (no hard loader outside
    # the drop set) and that every soft loader outside the drop set is a
    # documented risk (column 5).  keep-unknown rows document that no
    # referencer was found at all.
    for base, cols in expected.items():
        verdict = cols[0]
        row = next((r for r in rows if r[0] == base), None)
        if row is None:
            check('graph.%s: in scan' % base, False, 'not in U')
            continue
        _, rel, hl, sl = row
        ehl = cols[1] if len(cols) > 1 else '?'
        esl = cols[2] if len(cols) > 2 else '?'
        check('graph.%s: hard loaders match expected.tsv' % base, hl == ehl,
              'computed %r expected %r' % (hl, ehl))
        check('graph.%s: soft loaders match expected.tsv' % base, sl == esl,
              'computed %r expected %r' % (sl, esl))
        if verdict.startswith('delete'):
            check('graph.%s: no hard loader outside the drop set' % base, hl == '-',
                  '%s -> %s' % (base, hl))
            risklist = cols[3] if len(cols) > 3 else '-'
            check('graph.%s: every soft loader outside the drop set is a documented risk' % base,
                  sl == risklist, 'computed %r risk list %r' % (sl, risklist))
        elif verdict == 'keep-unknown':
            check('graph.%s: no referencer found (that is the documented unknown)' % base,
                  hl == '-' and sl == '-', 'computed %r / %r' % (hl, sl))
        else:
            check('graph.%s: still has a loader outside the drop set (verdict %s)' % (base, verdict),
                  hl != '-' or sl != '-', 'no loader found; verdict says keep')

    # ---- group STUB: differential load test of the libmatv_cust stub
    # In a symlink-forest copy of the tree with the stock libmatv_cust.so
    # removed, dlopen("libcamdrv.so") must fail without the stub and succeed
    # with the open stub installed in its place (and with the stock file
    # restored, as a control).  Needs armcc and qemu-arm.
    armcc = os.environ.get('MMCLEAN_ARMCC', os.environ.get('ARMCC', 'armcc'))
    if os.environ.get('MMCLEAN_SKIP_DLTEST') == '1':
        print('SKIP stub.differential: MMCLEAN_SKIP_DLTEST=1')
    elif not (os.path.exists(armcc) and run(['which', 'qemu-arm']).strip()):
        check('stub.differential: armcc and qemu-arm available', False,
              'set MMCLEAN_SKIP_DLTEST=1 to skip explicitly')
    else:
        forest = os.path.join(outdir, 'matvroot')
        dltest_c = os.path.join(outdir, 'dltest.c')
        dltest = os.path.join(outdir, 'dltest')
        stub = os.path.join(outdir, 'libmatv_cust.so')
        with open(dltest_c, 'w') as fh:
            fh.write('#include <dlfcn.h>\n#include <stdio.h>\n'
                     'int main(void) {\n'
                     '    void *h = dlopen("libcamdrv.so", RTLD_NOW);\n'
                     '    if (!h) { printf("DLOPEN FAILED: %s\\n", dlerror()); return 1; }\n'
                     '    printf("DLOPEN OK\\n");\n    return 0;\n}\n')
        ok_build = (run([armcc, dltest_c, '-o', dltest, '-ldl']) == ''
                    and run([armcc, '--so', os.path.join(HERE, '..', 'src', 'matv_cust.c'),
                             '-o', stub]) == '' and os.path.exists(dltest) and os.path.exists(stub))
        check('stub.differential: test program and stub build with armcc', ok_build)
        if ok_build:
            run(['rm', '-rf', forest])
            os.makedirs(forest)
            run(['cp', '-rs', SYS, os.path.join(forest, 'system')], 120)
            stock_link = os.path.join(forest, 'system', 'lib', 'libmatv_cust.so')
            if os.path.lexists(stock_link):
                os.remove(stock_link)
            env = ['-E', 'LD_LIBRARY_PATH=/system/lib:/system/vendor/lib']
            def dlrun():
                r = subprocess.run(['qemu-arm', '-L', forest] + env + [dltest],
                                   capture_output=True, text=True, timeout=120)
                return r.returncode, (r.stdout + r.stderr)
            rc_a, out_a = dlrun()
            check('stub.differential: without the file, libcamdrv.so does not load '
                  '(the DT_NEEDED is mandatory)', rc_a != 0 and 'libmatv_cust.so' in out_a,
                  out_a.strip().splitlines()[-1] if out_a.strip() else 'rc=%d' % rc_a)
            tgt = os.path.join(forest, 'system', 'lib', 'libmatv_cust.so')
            with open(stub, 'rb') as s, open(tgt, 'wb') as d:
                d.write(s.read())
            rc_b, out_b = dlrun()
            check('stub.differential: with the open stub in place, libcamdrv.so loads',
                  rc_b == 0 and 'DLOPEN OK' in out_b, out_b.strip()[-200:])
            os.remove(tgt)
            os.symlink(os.path.join(SYS, 'lib', 'libmatv_cust.so'), tgt)
            rc_c, out_c = dlrun()
            check('stub.differential: control — the stock file also loads', rc_c == 0,
                  out_c.strip()[-200:])

    print()
    if fails:
        print('%d CHECKS FAILED:' % len(fails))
        for f in fails:
            print('  ' + f)
        return 1
    print('ALL CHECKS PASSED')
    return 0

if __name__ == '__main__':
    sys.exit(main())
