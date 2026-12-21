#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Audit the emulated kernel world and the composer's use of it.

    audit.py <logdir> <device_hwc_dir>

<logdir> holds world.log/world.tap.log from worldprobe, the composer logs
<scenario>.repl.log and <scenario>.repl.tap.log, and strict.txt from the strict
build.  W* checks compare the tap's answers with the kernel source; C* checks
compare the composer with the same kernel contract.  Exit status is 1 if any
check failed.
"""

import os
import re
import sys

from platformdir import platform_dir

FAILED = 0
CHECKS = 0


REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__)))))


def load_platform(path):
    out = {}
    for line in open(path, "r", errors="replace"):
        parts = line.split()
        if len(parts) >= 3 and parts[0] == "#define":
            name, value = parts[1], parts[2]
            if value.startswith('"') and value.endswith('"'):
                out[name] = value.strip('"')
            else:
                try:
                    out[name] = int(value, 0)
                except ValueError:
                    pass
    return out


def parse_conf(path):
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path, "r", errors="replace"):
        s = line.strip()
        if not s or s.startswith("#") or "=" not in s:
            continue
        k, v = s.split("=", 1)
        out[k.strip()] = v.strip()
    return out


def load_device(device_path):
    out = {}
    if device_path and os.path.isdir(device_path):
        defaults = load_platform(
            os.path.join(platform_dir(REPO), "hwc_defaults.h"))
        conf = parse_conf(os.path.join(device_path, "hwc.conf"))
        def val(key, dkey):
            if key in conf:
                return int(conf[key], 0)
            v = defaults.get(dkey, 0)
            return v if isinstance(v, int) else int(v, 0)
        out["HWC_OVL_LAYER_NUM"] = 4
        out["HWC_DEVICE_PANEL_WIDTH"] = val("panel_width", "HWC_DEFAULT_PANEL_WIDTH")
        out["HWC_DEVICE_PANEL_HEIGHT"] = val("panel_height", "HWC_DEFAULT_PANEL_HEIGHT")
        out["HWC_DEVICE_PANEL_FPS"] = val("panel_fps", "HWC_DEFAULT_PANEL_FPS")
        out["HWC_DEVICE_PANEL_MM_WIDTH"] = val("panel_mm_width", "HWC_DEFAULT_PANEL_MM_WIDTH")
        out["HWC_DEVICE_PANEL_MM_HEIGHT"] = val("panel_mm_height", "HWC_DEFAULT_PANEL_MM_HEIGHT")
        out["HWC_DEVICE_PANEL_IF_TYPE"] = val("panel_if_type", "HWC_DEFAULT_PANEL_IF_TYPE")
        out["HWC_DEVICE_PANEL_IF_MODE"] = val("panel_if_mode", "HWC_DEFAULT_PANEL_IF_MODE")
        out["HWC_DEVICE_PANEL_FORMAT"] = 2
        out["HWC_DEVICE_PANEL_HW_VSYNC"] = 1
    elif device_path and os.path.exists(device_path):
        out = load_platform(device_path)
    return out


DEV_PATH = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("HWC_DEVICE_H")
DEV = load_device(DEV_PATH) if DEV_PATH else {}


def check(ok, text):
    global FAILED, CHECKS
    CHECKS += 1
    if not ok:
        FAILED += 1
    print("  [%s] %s" % ("ok" if ok else "NO", text))


def read(path):
    try:
        return open(path, "r", errors="replace").read().splitlines()
    except OSError:
        return []


def kv(lines):
    """key=value lines -> dict; last one wins"""
    out = {}
    for line in lines:
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def num(d, key, default=None):
    try:
        return int(d[key])
    except (KeyError, ValueError):
        return default


# --------------------------------------------------------------- the world

# Each expectation is (key, value, kernel line, why).  The value is what the
# phone's kernel answers, read from the file:line; the tap must answer the same
# or the composer is being tested against a phone that does not exist.
WORLD = [
    ("create.ret", 0,
     "mtk_disp_mgr.c:227-291 disp_create_session -> config->session_id",
     "a primary session is created"),
    ("create.session", 0x10000,
     "disp_session.h:14 MAKE_DISP_SESSION(1,0), disp_mgr.c:231",
     "session id is (type<<16)|dev"),
    ("info.ret", 0,
     "mtk_disp_mgr.c:1692-1727 _ioctl_get_info -> primary_display_get_info",
     "GET_SESSION_INFO succeeds"),
    ("info.maxLayerNum", DEV.get("HWC_OVL_LAYER_NUM", 4),
     "primary_display.c:7419-7422 (is_DAL_Enabled()==0, disp_assert_layer.c:45) "
     "with OVL_LAYER_NUM=4 (ddp_ovl.h:12)",
     "four overlay inputs while no assert layer is up"),
    ("info.isHwVsyncAvailable", DEV.get("HWC_DEVICE_PANEL_HW_VSYNC", 1),
     "primary_display.c:7445-7457",
     "the DSI path reports hardware vsync"),
    ("info.displayType", DEV.get("HWC_DEVICE_PANEL_IF_TYPE", 2),
     "panel LCM params LCM_TYPE_DSI -> primary_display.c:7443-7456 DISP_IF_TYPE_DSI0",
     "the session describes the DSI path, not the SPI transport"),
    ("info.displayMode", DEV.get("HWC_DEVICE_PANEL_IF_MODE", 0),
     "panel BURST_VDO_MODE -> primary_display.c:7451 DISP_IF_MODE_VIDEO",
     "BURST_VDO_MODE is a video mode"),
    ("info.displayFormat", DEV.get("HWC_DEVICE_PANEL_FORMAT", 2),
     "primary_display.c:7463 DISP_IF_FORMAT_RGB888",
     "the driver reports RGB888 whatever the panel takes"),
    ("info.displayWidth", DEV.get("HWC_DEVICE_PANEL_WIDTH", 240), "primary_display.c:7465",
     "panel width"),
    ("info.displayHeight", DEV.get("HWC_DEVICE_PANEL_HEIGHT", 320), "primary_display.c:7466",
     "panel height"),
    ("info.vsyncFPS", DEV.get("HWC_DEVICE_PANEL_FPS", 6000),
     "primary_display.c:7472 pgc->lcm_fps; mtkfb.c:2497-2499 lcd_fps = 6000 "
     "(hundredths of a hertz, as mtkfb.c:2033 divides by it)",
     "the fps field is centihertz, not hertz"),
    ("info.physicalWidth", DEV.get("HWC_DEVICE_PANEL_MM_WIDTH", 0),
     "lcm_get_params() memsets the struct and never sets physical_width; primary_display.c:7468, 7949-7974",
     "the panel size in millimetres is not known to the driver"),
    ("info.physicalHeight", DEV.get("HWC_DEVICE_PANEL_MM_HEIGHT", 0),
     "same lines as physicalWidth",
     "so the DPI cannot be computed from the driver's answer"),
    ("info.isConnected", 1, "primary_display.c:7473 isConnected = 1",
     "always one"),
    ("info.updateFPS", 0,
     "primary_display.c:7402 memset, never written",
     "the field is zero"),
    ("info.is_updateFPS_stable", 0,
     "primary_display.c:7402 memset, never written",
     "the field is zero"),
    ("info.session_id", 0,
     "primary_display.c:7402 memsets the caller's struct and never restores it",
     "the session id is not echoed back"),
    ("caps.ret", 0, "mtk_disp_mgr.c:1744-1786", "GET_DISPLAY_CAPS succeeds"),
    ("caps.output_mode", 0,
     "disp_session.h:329 DISP_OUTPUT_CAP_DIRECT_LINK, mtk_disp_mgr.c:1755-1759",
     "direct link is the only output mode"),
    ("caps.output_pass", 0,
     "disp_drv_platform.h:188 DISP_HW_PASS_MODE = DISP_OUTPUT_CAP_SINGLE_PASS",
     "single pass"),
    ("caps.max_layer_num", 4,
     "disp_drv_platform.h:172 DISP_HW_MAX_LAYER 4, mtk_disp_mgr.c:1767-1769",
     "four OVL inputs"),
    ("caps.disp_feature", 1,
     "disp_drv_platform.h:62 OVL_TIME_SHARING -> mtk_disp_mgr.c:1773-1775 "
     "DISP_FEATURE_TIME_SHARING (disp_session.h:340)",
     "time sharing between the primary and memory sessions is advertised"),
    ("get_session_mode.ret", -1,
     "mtk_disp_mgr.c:2032-2094 has no case for nr 210; default at :2097-2100 "
     "leaves ret = -1 (:2027)",
     "this kernel does not implement GET_SESSION_MODE"),
    ("get_session_mode.errno", 1,
     "returning -1 from unlocked_ioctl is EPERM",
     "and it says so"),
    ("set_session_type.ret", -1,
     "no case for nr 211 in mtk_disp_mgr.c:2032-2094",
     "not implemented"),
    ("get_session_type.ret", -1,
     "no case for nr 212 in mtk_disp_mgr.c:2032-2094",
     "not implemented"),
    ("set_max_layer_num.ret", -1,
     "no case for nr 214 in mtk_disp_mgr.c:2032-2094",
     "the max layer count cannot be changed from user space on this kernel"),
    ("set_max_layer_num.errno", 1, "as above", "EPERM"),
    ("unknown_ioctl.ret", -1,
     "mtk_disp_mgr.c:2097-2100 default arm",
     "an ioctl the driver does not know fails"),
    ("unknown_ioctl.errno", 1, "as above", "EPERM, not 0"),
    ("vsync_awake.ret", 0, "mtk_disp_mgr.c:1788-1823", "the wait succeeds"),
    ("vsync_awake.cnt_out", 1,
     "primary_display.c:5549-5550 c->vsync_cnt++ on the caller's struct",
     "the count is the caller's value plus one, not an absolute count"),
    ("vsync_awake2.cnt_out", 8,
     "primary_display.c:5549-5550",
     "a caller that passes 7 gets 8 back"),
    ("vsync_awake.lcm_fps", 0,
     "mtk_disp_mgr.c:1788-1823 never writes lcm_fps",
     "the field is left as the caller passed it"),
    ("present.ret", 0, "mtk_disp_mgr.c:597-651", "a primary session gets a fence"),
    ("present.signalled_before_trigger", 1,
     "mtk_disp_mgr.c:611-624 fence_create, signalled by primary_display_update_present_fence",
     "the fence is not signalled before the trigger"),
    ("trigger_awake.ret", 0, "mtk_disp_mgr.c:494-556", "the trigger succeeds"),
    ("trigger_awake.present_signalled", 1,
     "mtk_disp_mgr.c:518-521 only records the index, "
     "primary_display_update_present_fence (primary_display.c:6192-6196); the "
     "timeline is advanced at the interface vsync (:4816-4822)",
     "a trigger does not signal the present fence by itself"),
    ("present_nomode.vsync_ret", 0, "primary_display.c:5519-5558",
     "the vsync wait returns"),
    ("present_nomode.vsync_signalled", 1,
     "primary_display.c:4799-4805: with pgc->session_id still 0 the present "
     "fence is not released, however many vsyncs pass",
     "nobody told the driver which session owns the primary path, so no present "
     "fence is ever signalled"),
    ("set_session_mode.ret", 0,
     "mtk_disp_mgr.c:1916-1939 set_session_mode -> primary_display_switch_mode "
     "(primary_display.c:7071-7197), which assigns pgc->session_id at :7188",
     "SET_SESSION_MODE is the only way to name that session"),
    ("set_session_mode.errno", 0, "as above", "and it succeeds"),
    ("present_mode.ret", 0, "mtk_disp_mgr.c:597-651", "another present fence"),
    ("present_mode.trigger_ret", 0, "mtk_disp_mgr.c:494-556", "the trigger succeeds"),
    ("present_mode.trigger_signalled", 1,
     "same two lines as trigger_awake: the trigger records, the vsync releases",
     "still not signalled by the trigger"),
    ("present_mode.vsync_ret", 0, "primary_display.c:5519-5558", "the vsync wait returns"),
    ("present_mode.vsync_signalled", 0,
     "primary_display.c:4807-4822: fence_increment = gPresentFenceIndex - "
     "timeline->value > 0 -> timeline_inc(), so the fence of that index fires",
     "with the session known, the next vsync releases the present fence"),
    ("blank.0.ret", 0,
     "mtkfb.c:2024-2041 FB_BLANK_UNBLANK -> mtkfb_blank_resume",
     "unblank is accepted"),
    ("blank.4.ret", 0,
     "mtkfb.c:2038-2040 FB_BLANK_POWERDOWN -> mtkfb_blank_suspend",
     "blank is accepted"),
    ("blank.5.ret", -1,
     "fbmem fb_blank() rejects a mode above FB_BLANK_POWERDOWN",
     "a mode the interface does not define is refused"),
    ("blank.5.errno", 22, "as above", "EINVAL"),
    ("vsync_asleep.ret", 0,
     "primary_display.c:5526-5532 returns 0 when the path is asleep",
     "the wait answers at once while blanked"),
    ("vsync_asleep.cnt_out", 3,
     "primary_display.c:5526-5532 returns before the increment at :5549",
     "no vsync is counted while blanked"),
    ("vsync_asleep.ts_unchanged", 1,
     "primary_display.c:5526-5532 returns before :5549",
     "and no timestamp is produced"),
    ("trigger_asleep.ret", 0,
     "primary_display.c:6209-6211 skips the frame but the ioctl answers 0",
     "a trigger while blanked looks successful"),
    ("trigger_asleep.present_signalled", 1,
     "primary_display.c:6209-6211 jumps to done: no frame, no fence release",
     "and it signals nothing, so the fence of that frame never fires"),
    ("destroy.ret", 0, "mtk_disp_mgr.c:295-345", "the session is destroyed"),
]

# the two answers that are not fixed values but shapes
INFO_FACTS = [
    ("info.ts", "realtime-us-12bit",
     "primary_display.c:1586-1592 get_current_time_us(): CLOCK_REALTIME "
     "microseconds, seconds masked to 12 bits, in a 32-bit unsigned long"),
]


def check_world(logdir):
    print("== the world (tests/tap) against kernel")
    lines = read(os.path.join(logdir, "world.log"))
    if not lines:
        check(False, "the world probe produced no output (%s)" % logdir)
        return
    d = kv(lines)
    for key, want, where, why in WORLD:
        got = num(d, key)
        check(got == want, "W %s: %s - want %s got %s (%s; %s)"
              % (key, why, want, got, where, "kernel"))
    ts = d.get("vsync_awake.ts")
    check(ts == "realtime-us-12bit",
          "W vsync_awake.ts: %s - got %s (%s)" % (INFO_FACTS[0][1], ts, INFO_FACTS[0][2]))
    check(d.get("done") == "1", "W the probe ran to the end")


# ------------------------------------------------------------- the composer

ATTR = re.compile(r"^getDisplayAttributes cfg=(\d+) \(with colour\) err=(-?\d+)$")
VALUES = re.compile(r"^  width=(-?\d+) height=(-?\d+) vsync=(-?\d+) dpix=(-?\d+) "
                    r"dpiy=(-?\d+) colortransform=(-?\d+)$")
QUERY = re.compile(r"^query (\w+) -> err=(-?\d+) value=(-?\d+)$")
FRAME = re.compile(r"^== frame (\S+) scene=(\S+)$")
AFTER_SET = re.compile(r"^after set numHwLayers=(\d+) retireFence=(\S+) outbuf=(\w+) "
                       r"outbufAcq=(-?\d+)$")
LAYER = re.compile(r"^  layer(\d+) (\w+) .* acq=(-?\d+) rel=(\S+)$")
POWER = re.compile(r"^setPowerMode (\w+) -> (-?\d+)$")
IDLE = re.compile(r"^vsync-idle: context switches in 300 ms with vsync off = (-?\d+) "
                  r"\(from -?\d+ to -?\d+\), callbacks after the disable = (-?\d+)$")
CFG = re.compile(r"^    cfg\[(\d+)\] id=(\d+) en=(\d+)")
TRIGGER = re.compile(r"^    in session=0x\w+ mode=(\d+) pfi=(-?\d+)")


def hal_attrs(path):
    """{'vsync': n, 'dpix': n, ...} from the first successful config block"""
    out = {}
    lines = read(path)
    for i, line in enumerate(lines):
        m = ATTR.match(line)
        if m and int(m.group(2)) == 0 and i + 1 < len(lines):
            v = VALUES.match(lines[i + 1])
            if v:
                out = {
                    "vsync": int(v.group(3)),
                    "dpix": int(v.group(4)),
                    "dpiy": int(v.group(5)),
                    "width": int(v.group(1)),
                    "height": int(v.group(2)),
                }
                break
    return out


def queries(path):
    out = {}
    for line in read(path):
        m = QUERY.match(line)
        if m:
            out[m.group(1)] = (int(m.group(2)), int(m.group(3)))
    return out


def frames(path):
    """{frame id: {'retire': tag, 'layers': [(ctype, rel), ...]}} after set"""
    out = {}
    cur = None
    want_after = False
    for line in read(path):
        m = FRAME.match(line)
        if m:
            cur = m.group(1)
            out.setdefault(cur, {"retire": None, "layers": [], "outbuf": None})
            want_after = False
            continue
        if cur is None:
            continue
        if line.startswith("after set "):
            a = AFTER_SET.match(line)
            if a:
                out[cur]["retire"] = a.group(2)
                out[cur]["outbuf"] = a.group(3)
                want_after = True
            continue
        if want_after:
            l = LAYER.match(line)
            if l:
                out[cur]["layers"].append((l.group(2), l.group(4)))
            elif line.startswith("  expect-overlay") or line.startswith("  acquire") or \
                    line.startswith("  client target") or line.startswith("  fds"):
                want_after = False
    return out


def tap_lines(logdir, sc):
    return read(os.path.join(logdir, sc + ".repl.tap.log"))


def between_marks(lines, start_marker, end_marker):
    """the tap log lines between the first line containing start and end"""
    out = []
    inside = False
    for line in lines:
        if not inside and start_marker in line:
            inside = True
            continue
        if inside and end_marker in line:
            break
        if inside:
            out.append(line)
    return out


# the harness prints a fence it does not have as "-" (hwctap_fence_tag returns 0
# for a negative descriptor); "-1" is accepted too, for a log written by hand
NO_FENCE = ("-", "-1")

BLANK = re.compile(r"^FBIOBLANK (\d+) -> ")
POWERMODE = re.compile(r"^setPowerMode (\w+) -> (-?\d+)$")


def blanks(logdir, sc):
    return [int(m.group(1)) for m in (BLANK.match(l) for l in tap_lines(logdir, sc)) if m]


def powermodes(logdir, sc):
    return [m.group(1) for m in (POWERMODE.match(l) for l in read(os.path.join(logdir, sc + ".repl.log")))
            if m]


def check_composer(logdir):
    print("== the composer against the same kernel lines")

    # ---- C0: Android.mk builds it with -Wall -Wextra -Werror, so it has to
    # compile cleanly with those flags and not only with the test builder's
    strict = read(os.path.join(logdir, "strict.txt"))
    check("strict-build=ok" in strict,
          "C0 the composer builds with the flags Android.mk sets "
          "(-Wall -Wextra -Wno-unused-parameter -Werror) - %s"
          % (strict[-1] if strict else "no strict build was run",))

    # ---- C1: the refresh period, in nanoseconds, from a centihertz fps
    basic = os.path.join(logdir, "basic.repl.log")
    a = hal_attrs(basic)
    q = queries(basic)
    want_period = 100000000000 // DEV.get("HWC_DEVICE_PANEL_FPS", 6000)  # 1e9 / (fps/100)
    check(a.get("vsync") == want_period,
          "C1 VsyncPeriod: 1e9/(vsyncFPS/100) = %d ns for vsyncFPS=6000 "
          "(primary_display.c:7472, mtkfb.c:2497-2499; SurfaceFlinger.cpp:926 "
          "computes 1e9/period) - got %s" % (want_period, a.get("vsync")))
    check(q.get("VSYNC_PERIOD", (None, None))[1] == want_period,
          "C1 query(HWC_DISPLAY_VSYNC_PERIOD) agrees - got %s"
          % (q.get("VSYNC_PERIOD", (None, None))[1],))

    # ---- C2: the DPI unit (thousandths), and 0 when the size is unknown
    check(a.get("dpix") == 0 and a.get("dpiy") == 0,
          "C2 with physicalWidth/Height 0 from the driver, DPI must be 0 "
          "(hwcomposer_defs.h:272-280: 'unavailable ... set these attributes to "
          "zero') - got dpix=%s dpiy=%s" % (a.get("dpix"), a.get("dpiy")))
    b = hal_attrs(os.path.join(logdir, "config.repl.log"))
    want_x = DEV.get("HWC_DEVICE_PANEL_WIDTH", 240) * 25400 // 34
    want_y = DEV.get("HWC_DEVICE_PANEL_HEIGHT", 320) * 25400 // 46
    check(b.get("dpix") == want_x and b.get("dpiy") == want_y,
          "C2 with a 34x46 mm panel, DPI is in thousandths of an inch "
          "(HWC2.h:112 divides by 1000): want %d/%d got %s/%s"
          % (want_x, want_y, b.get("dpix"), b.get("dpiy")))

    # ---- C3: a frame while the panel is off
    off = frames(os.path.join(logdir, "offframe.repl.log"))
    t = tap_lines(logdir, "offframe")
    off_tap = between_marks(t, "FBIOBLANK 4", "FBIOBLANK 0")
    programmed = [l for l in off_tap if "SET_INPUT_BUFFER" in l or "TRIGGER_SESSION" in l]
    check(not programmed,
          "C3 no SET_INPUT_BUFFER and no TRIGGER_SESSION while the path is asleep "
          "(primary_display.c:6209-6211 drops the frame) - saw %d" % len(programmed))
    f = off.get("off", {"retire": None, "layers": []})
    check(f["retire"] in NO_FENCE,
          "C3 the frame that arrives while blanked has no retire fence - got %s"
          % (f["retire"],))
    handed = [l for l in f["layers"] if l[1] not in NO_FENCE]
    check(not handed,
          "C3 and no release fences: nothing was read, so nothing may be handed "
          "over - %s" % (handed or "none",))
    on = off.get("on", {"retire": None})
    check(on["retire"] not in (None,) + NO_FENCE,
          "C3 the frame after the unblank is displayed and does get a retire "
          "fence - got %s" % (on["retire"],))

    # ---- C4: the present fence index when there is no present fence
    t = tap_lines(logdir, "nopresent")
    trig = [TRIGGER.match(l) for l in t]
    trig = [m.group(2) for m in trig if m]
    check(trig and all(v == "-1" for v in trig),
          "C4 TRIGGER_SESSION carries present_fence_idx -1 when GET_PRESENT_FENCE "
          "failed (mtk_disp_mgr.c:518-521 only treats -1 as 'no present fence') - "
          "got %s" % (trig,))

    # ---- C5: a layer the kernel declined to prepare
    t = tap_lines(logdir, "preparenull")
    declined = [l for l in t if "prepare declined" in l]
    programmed = [CFG.match(l) for l in t]
    programmed = [(m.group(1), m.group(2), m.group(3)) for m in programmed if m]
    bad = [c for c in programmed if c[1] == "0" and c[2] == "1"]
    check(declined and not bad,
          "C5 a layer whose PREPARE returned index 0/fence -1 is not programmed: "
          "the kernel would disable it anyway because there is no mva for index 0 "
          "(mtk_disp_mgr.c:1394-1401) - declined %d, programmed anyway %s"
          % (len(declined), bad or "none"))

    # ---- C6: vsync off must not poll the driver's wait
    idle = None
    for line in read(os.path.join(logdir, "vsyncidle.repl.log")):
        m = IDLE.match(line)
        if m:
            idle = (int(m.group(1)), int(m.group(2)))
    check(idle is not None and idle[0] < 10,
          "C6 with vsync off the composer sleeps instead of polling: voluntary "
          "context switches in 300 ms (a usleep(5000) loop is about 60) - got %s"
          % (idle[0] if idle else "no line",))
    check(idle is not None and idle[1] == 0,
          "C6 and no vsync callback arrives after eventControl(0) - got %s"
          % (idle[1] if idle else "no line",))

    # ---- C8: what setPowerMode does to the panel
    # hwcomposer.h puts blank() and setPowerMode() in one union, and the modes
    # are HWC_POWER_MODE_OFF = 0, DOZE = 1, NORMAL = 2, DOZE_SUSPEND = 3
    # (hwcomposer_defs.h:326-346).  blank(nonzero) means off, so the two
    # conventions disagree on every value except zero: a composer that puts
    # blank() in the union slot answers setPowerMode(NORMAL) by blanking.
    want = {"OFF": 4, "NORMAL": 0, "DOZE": 0}
    for sc in ("power", "blankflight"):
        modes = powermodes(logdir, sc)
        got = blanks(logdir, sc)
        exp = [want[m] for m in modes if m in want]
        check(got == exp,
              "C8 %s: setPowerMode %s must send FBIOBLANK %s (mtkfb.c:2024-2041; "
              "HWC_POWER_MODE_* in hwcomposer_defs.h:326-346) - got %s"
              % (sc, modes, exp, got))

    # ---- C9: no scenario may leave a descriptor behind
    # The harness counts /proc/self/fd after it has opened the composer and the
    # stock gralloc ("after setup") and again after close().  The composer owns
    # nothing but its device struct, its session and its thread, so the two
    # numbers must be equal.  A fence the HAL forgot to close, or a present fence
    # asked for and never used, shows up here.
    FDS = re.compile(r"^fds (.*?): open=(\d+) ")
    for sc in ("basic", "offframe", "nopresent", "preparenull", "vsyncidle",
               "closewait", "power", "blankflight"):
        counts = {}
        for line in read(os.path.join(logdir, sc + ".repl.log")):
            m = FDS.match(line)
            if m:
                counts[m.group(1)] = int(m.group(2))
        if "after setup" not in counts or "after close" not in counts:
            check(False, "C9 %s: the harness did not report its descriptors" % sc)
            continue
        opened = any(l.startswith("open -> 0") for l in read(os.path.join(logdir, sc + ".repl.log")))
        want = counts["after setup"] - 1 if opened else counts["after setup"]
        check(counts["after close"] == want,
              "C9 %s: close() gives back exactly what open() took and nothing is "
              "left behind - after setup %d, after close %d, want %d"
              % (sc, counts["after setup"], counts["after close"], want))

    # ---- C7: close() must not close the descriptor under a blocked wait
    t = tap_lines(logdir, "closewait")
    bad = [l for l in t if "while WAIT_FOR_VSYNC is in flight" in l]
    check(not bad,
          "C7 close() waits for the vsync thread before closing /dev/mtk_disp_mgr "
          "- %s" % (bad[0] if bad else "no close with a wait in flight"))


def main():
    global DEV
    if len(sys.argv) < 3:
        print("usage: audit.py <logdir> <device_hwc_dir>", file=sys.stderr)
        return 2
    logdir = sys.argv[1]
    DEV = load_device(sys.argv[2])
    check_world(logdir)
    check_composer(logdir)
    print("%s: %d check(s) failed" % ("FAILED" if FAILED else "PASSED", FAILED))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
