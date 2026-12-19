#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Per-property checks over one implementation's scenario logs.

    findings.py <logdir> [<scenario> ...]

The logs are `<scenario>.repl.log` (the HAL answers) and
`<scenario>.repl.tap.log` (every ioctl, parsed by the interposed tap).  The
checks cover the handle layout, vsync, composition policy, alpha programming,
stale inputs, overlay eligibility, maximum layer count, fence and descriptor
bookkeeping, and the caller's call sequence.  Each check prints [ok] or [NO];
exit status is 1 if any check failed.
"""

import os
import re
import sys

# ---------------------------------------------------------------- parsing

FRAME = re.compile(r"^== frame (\S+) scene=(\S+)$")
LAYER = re.compile(
    r"^  layer(\d+) (\w+) hints=(0x[0-9a-f]+) flags=(0x[0-9a-f]+) blend=(\w+) alpha=(\d+) "
    r"xform=(-?\d+) handle=(\w+) cropf=([-\d.,]+) frame=([-\d,]+) acq=(-?\d+) rel=(\S+)$")
EXPECT = re.compile(r"^  expect-overlay (.*)$")
CFG = re.compile(r"^    cfg\[(\d+)\] (.*)$")
FDS = re.compile(r"^fds (.*?): open=(\d+) fences created=(\d+) closed=(\d+) "
                 r"open-signalled=(\d+) open-unsignalled=(\d+)$")
CALLBACKS = re.compile(r"^callbacks invalidate=(\d+) vsync=(\d+) hotplug=(\d+) "
                       r"vsync-timestamp=(\S+)$")


def read(path):
    try:
        return open(path, "r", errors="replace").read().splitlines()
    except OSError:
        return []


def kv(text):
    """'a=1 b=2,3 c=x' -> {'a': '1', 'b': '2,3', 'c': 'x'}"""
    out = {}
    for part in text.split():
        if "=" in part:
            k, v = part.split("=", 1)
            out[k] = v
    return out


def parse_hal(path):
    """The HAL-side log: the preamble, then one dict per frame."""
    pre, frames, cur = [], [], None
    for line in read(path):
        m = FRAME.match(line)
        if m:
            cur = {"id": m.group(1), "scene": m.group(2), "prepare": None, "set": None,
                   "layers": [], "expect": [], "acq_closed": None, "fbt_alloc": False}
            frames.append(cur)
            continue
        if cur is None:
            pre.append(line)
            continue
        if line.startswith("after prepare"):
            cur["block"] = "prepare"
            cur["outbuf"] = "outbuf=null" not in line
            continue
        if line.startswith("after set"):
            cur["block"] = "set"
            cur["outbuf"] = "outbuf=null" not in line
            continue
        m = LAYER.match(line)
        if m:
            if cur.get("block") != "set":
                continue
            cur["layers"].append({
                "n": int(m.group(1)), "ctype": m.group(2), "flags": int(m.group(4), 16),
                "blend": m.group(5), "alpha": int(m.group(6)), "xform": int(m.group(7)),
                "handle": m.group(8), "crop": m.group(9), "frame": m.group(10),
                "rel": m.group(12)})
            continue
        m = EXPECT.match(line)
        if m:
            cur["expect"].append(kv(m.group(1)))
            continue
        if line.startswith("prepare -> "):
            cur["prepare"] = int(line.split()[-1])
        elif line.startswith("set -> "):
            cur["set"] = int(line.split()[-1])
        elif line.startswith("  client target: allocated"):
            cur["fbt_alloc"] = True
        elif line.startswith("  acquire fences closed by the HAL:"):
            cur["acq_closed"] = line.split(":")[-1].strip()
    return pre, frames


def parse_tap(path):
    """The kernel side: ioctl groups, and the model lines inside their bodies."""
    groups, cur = [], None
    for line in read(path):
        if line.startswith("DISP "):
            parts = line.split()
            cur = {"name": parts[1], "body": []}
            groups.append(cur)
        elif cur is not None:
            cur["body"].append(line)
    return groups


def groups_named(groups, name):
    return [g for g in groups if g["name"] == name]


def cfgs_of(group):
    out = []
    for line in group["body"]:
        m = CFG.match(line)
        if m:
            c = kv(m.group(2))
            c["_i"] = int(m.group(1))
            out.append(c)
    return out


def model_line(groups, needle):
    for g in groups:
        for line in g["body"]:
            if needle in line:
                return line
    return None


def preps(groups):
    return [kv(line.strip()[3:]) for g in groups_named(groups, "PREPARE_INPUT_BUFFER")
            for line in g["body"] if line.strip().startswith("in session=")]


def fd_lines(path):
    out = {}
    for line in read(path):
        m = FDS.match(line)
        if m:
            out[m.group(1)] = {"open": int(m.group(2)), "created": int(m.group(3)),
                               "closed": int(m.group(4)), "signalled": int(m.group(5)),
                               "unsignalled": int(m.group(6))}
    return out


# ---------------------------------------------------------------- reports

class Report:
    def __init__(self):
        self.failed = 0

    def check(self, finding, ok, what, detail=""):
        tag = "ok" if ok else "NO"
        if not ok:
            self.failed += 1
        print("  [%s] %d: %s%s" % (tag, finding, what, (" - " + detail) if detail else ""))
        return ok


def frame_layers(frame, ctype):
    return [l for l in frame["layers"] if l["ctype"] == ctype]


def got_frame(logdir, sc):
    """(parse_hal, parse_tap) or None when the scenario was not run."""
    if not os.path.exists(os.path.join(logdir, sc + ".repl.log")):
        return None
    return (parse_hal(os.path.join(logdir, sc + ".repl.log")),
            parse_tap(os.path.join(logdir, sc + ".repl.tap.log")))


def need(rep, finding, logdir, sc, scenarios):
    if sc not in scenarios:
        return None
    got = got_frame(logdir, sc)
    if got is None:
        rep.check(finding, False, "%s: no log" % sc, "run tests/run.sh")
    return got


# ------------------------------------------------------------ handle layout

def check_handle_layout(logdir, scenarios, rep):
    """The driver gets the numbers that belong to the buffer.

    The impulse for this check: The harness prints, from the handle the stock gralloc allocated, what each
    overlay layer must become; every one of those lines has to appear in the
    cfg[] record the kernel received.
    """
    total = 0
    for sc in scenarios:
        _g = need(rep, 1, logdir, sc, scenarios)
        if _g is None:
            continue
        (pre, frames), groups = _g
        sets = groups_named(groups, "SET_INPUT_BUFFER")
        right = wrong = 0
        first_bad = ""
        for i, frame in enumerate(frames):
            for exp in frame["expect"]:
                want = (exp["fmt"], exp["pitch"], exp["src_xy"], exp["src_wh"],
                        exp["tgt_xy"], exp["tgt_wh"])
                if i >= len(sets):
                    got = []
                else:
                    got = [(c.get("src"), c.get("pitch"), c.get("src_xy"), c.get("src_wh"),
                            c.get("tgt_xy"), c.get("tgt_wh"))
                           for c in cfgs_of(sets[i]) if c.get("en") == "1"]
                total += 1
                if want in got:
                    right += 1
                else:
                    wrong += 1
                    if not first_bad:
                        first_bad = "frame %s: want %s, got %s" % (list(want), frame["id"], got)
        if right or wrong:
            rep.check(1, wrong == 0, "%s: %d overlay layer(s) programmed with the buffer's "
                      "own format, pitch and rectangle" % (sc, right),
                      "%d wrong, e.g. %s" % (wrong, first_bad) if wrong else "")
        lines = [line.strip() for g in groups_named(groups, "PREPARE_INPUT_BUFFER")
                 for line in g["body"] if "ionfd=" in line]
        bad = [l for l in lines if "(ion)" not in l]
        if lines:
            rep.check(1, not bad, "%s: every buffer prepared for the driver is an ion one"
                      % sc, str(bad[:3]))
    if not total:
        rep.check(1, False, "an overlay input was programmed at all", "no expect-overlay line")


# ------------------------------------------------------------------- vsync

def check_vsync(logdir, scenarios, rep):
    _g = need(rep, 2, logdir, "vsync", scenarios)
    if _g is None:
        return

    (pre, frames), groups = _g
    cb = None
    for line in read(os.path.join(logdir, "vsync.repl.log")):
        m = CALLBACKS.match(line)
        if m:
            cb = m
    ok = cb is not None and int(cb.group(2)) > 0 and cb.group(4) == "monotonic"
    rep.check(2, ok, "a vsync callback reached SurfaceFlinger with a CLOCK_MONOTONIC "
              "timestamp", cb.group(0) if cb else "no callbacks line")
    waits = len(groups_named(groups, "WAIT_FOR_VSYNC"))
    rep.check(2, waits > 0, "the callback comes from the driver's vsync wait, not a timer",
              "%d WAIT_FOR_VSYNC" % waits)


# ------------------------------------------------------------- composition

def check_composition(logdir, scenarios, rep):
    """No frame mixes: all overlay (no client target) or all GPU (only target)."""
    for sc in scenarios:
        _g = need(rep, 3, logdir, sc, scenarios)

        if _g is None:

            continue

        (pre, frames), groups = _g
        sets = groups_named(groups, "SET_INPUT_BUFFER")
        for i, frame in enumerate(frames):
            ovl = frame_layers(frame, "OVL")
            fb = frame_layers(frame, "FB")
            fbt = frame_layers(frame, "FBT")
            if ovl and fb:
                rep.check(3, False, "%s frame %s: no mixing of overlay and GPU layers"
                          % (sc, frame["id"]),
                          "%d overlay, %d framebuffer" % (len(ovl), len(fb)))
                continue
            if ovl:
                rep.check(3, not fbt or fbt[0]["handle"] == "null",
                          "%s frame %s: the client target is not shown on top of overlays"
                          % (sc, frame["id"]),
                          "FBT handle=%s" % (fbt[0]["handle"] if fbt else "-"))
                if i < len(sets):
                    en = [c for c in cfgs_of(sets[i]) if c.get("en") == "1"]
                    rep.check(3, len(en) == len(ovl) and not any(
                        c.get("id") not in [str(n) for n in range(len(ovl))] for c in en),
                        "%s frame %s: only the overlay layers are configured"
                        % (sc, frame["id"]),
                        "%d layers, %d inputs" % (len(ovl), len(en)))
            else:
                rep.check(3, True, "%s frame %s: everything on the GPU, only the target "
                          "is configured" % (sc, frame["id"]))
                if i < len(sets) and fbt and fbt[0]["handle"] == "set":
                    en = [c for c in cfgs_of(sets[i]) if c.get("en") == "1"]
                    rep.check(3, len(en) == 1, "%s frame %s: one input, the client target"
                              % (sc, frame["id"]), "%d enabled" % len(en))


# ------------------------------------------------------------------- alpha

ALPHA_SCENE = {
    # tgt_xy, tgt_wh -> (aen, sur_aen, alpha, src_a, dst_a)
    "0,0 240,320": (0, 0, 255, 0, 0),   # blending NONE, opaque enough
    "0,0 40,40": (0, 0, 255, 0, 0),     # blending NONE
    "40,0 40,40": (1, 1, 255, 0, 2),    # PREMULT, planeAlpha 255: per-pixel alpha
    "80,0 40,40": (1, 1, 128, 1, 2),    # COVERAGE, planeAlpha 0x80
}


def check_alpha(logdir, scenarios, rep):
    _g = need(rep, 4, logdir, "alpha", scenarios)
    if _g is None:
        return

    (pre, frames), groups = _g
    sets = groups_named(groups, "SET_INPUT_BUFFER")
    seen = set()
    for i, frame in enumerate(frames):
        if i >= len(sets):
            break
        for c in cfgs_of(sets[i]):
            if c.get("en") != "1":
                continue
            key = "%s %s" % (c.get("tgt_xy"), c.get("tgt_wh"))
            if key not in ALPHA_SCENE:
                continue
            want = ALPHA_SCENE[key]
            got = (int(c.get("aen")), int(c.get("sur_aen")), int(c.get("alpha")),
                   int(c.get("src_a")), int(c.get("dst_a")))
            seen.add(key)
            rep.check(4, got == want, "alpha at %s: aen/sur_aen/alpha/src/dst" % key,
                      "want %s got %s" % (want, got))
    rep.check(4, seen == set(ALPHA_SCENE), "the whole NONE/PREMULT/COVERAGE matrix ran",
              "checked %s" % sorted(seen))
    # a layer without an alpha channel must not ask for alpha blending
    _g = got_frame(logdir, "basic")
    if _g and "basic" in scenarios:
        (pre, frames), groups = _g
        sets = groups_named(groups, "SET_INPUT_BUFFER")
        cfg = cfgs_of(sets[0]) if sets else []
        if cfg:
            rep.check(4, cfg[0].get("aen") == "0",
                      "an RGBX layer (no alpha channel) does not enable alpha",
                      str(cfg[0].get("aen")))


# ----------------------------------------------------------- stale inputs

def check_stale_inputs(logdir, scenarios, rep):
    _g = need(rep, 5, logdir, "reduce", scenarios)
    if _g is None:
        return

    (pre, frames), groups = _g
    sets = groups_named(groups, "SET_INPUT_BUFFER")
    last = sets[-1] if sets else None
    model = None
    if last:
        for line in last["body"]:
            if "ovl layers enabled after this frame" in line:
                model = line.split("=")[-1].strip()
    rep.check(5, model is not None and model.count("L") == 1,
              "the second frame disables the two inputs the first one enabled",
              "model says %r, the frame has %d layer(s)" % (model, len(
                  [l for l in frames[-1]["layers"] if l["ctype"] != "FBT"])))
    if last:
        off = [c.get("id") for c in cfgs_of(last) if c.get("en") == "0"]
        rep.check(5, off == ["1", "2"], "the disable entries name the stale inputs", str(off))


# --------------------------------------------------- overlay eligibility

GPU_ONLY = ("scaled", "fractional", "offscreen", "solid", "nullhandle", "skip")


def check_overlay_eligibility(logdir, scenarios, rep):
    for sc in GPU_ONLY:
        _g = need(rep, 6, logdir, sc, scenarios)

        if _g is None:

            continue

        (pre, frames), groups = _g
        frame = frames[0]
        bad = frame_layers(frame, "OVL")
        fbt = frame_layers(frame, "FBT")
        rep.check(6, not bad, "%s: the layer the OVL cannot take stays on the GPU" % sc,
                  "overlay layers: %s" % [(l["n"], l["frame"]) for l in bad])
        rep.check(6, bool(fbt) and fbt[0]["handle"] == "set",
                  "%s: the client target is rendered and shown instead" % sc,
                  "FBT handle=%s" % (fbt[0]["handle"] if fbt else "-"))
    # and the ones it can take do go to the overlay
    for sc, want in (("three", 3), ("rgb565", 2), ("layout", 2)):
        _g = need(rep, 6, logdir, sc, scenarios)

        if _g is None:

            continue

        (pre, frames), groups = _g
        ovl = frame_layers(frames[0], "OVL")
        rep.check(6, len(ovl) == want, "%s: %d layers fit in the overlay" % (sc, want),
                  "%d overlay" % len(ovl))


# --------------------------------------------------------------- max layer

def check_max_layer(logdir, scenarios, rep):
    _g = need(rep, 7, logdir, "maxlayer", scenarios)
    if _g is None:
        return

    (pre, frames), groups = _g
    frame = frames[0]
    ovl = frame_layers(frame, "OVL")
    rep.check(7, not ovl, "four layers with three inputs reported: no overlay at all",
              "%d overlay layers" % len(ovl))
    _g = need(rep, 7, logdir, "overflow", scenarios)
    if _g is None:
        return

    (pre, frames), groups = _g
    ovl = frame_layers(frames[0], "OVL")
    rep.check(7, len(ovl) == 4, "the same four layers with four inputs: all overlay",
              "%d overlay layers" % len(ovl))


# ------------------------------------------------------------------ fences

def fence_and_fd_checks(logdir, sc, rep, want_failed_frame=False):
    hal = os.path.join(logdir, sc + ".repl.log")
    fds = fd_lines(hal)
    frames = parse_hal(hal)[1]
    if want_failed_frame:
        allrel = all(l["rel"] == "-" for f in frames for l in f["layers"])
        retire = all("retireFence=-" in line for line in read(hal)
                     if line.startswith("after set "))
        rep.check(8, allrel and retire, "%s: a refused frame hands out no fence" % sc,
                  "release fences: %s, retire fence -1: %s" % (
                      sorted({l["rel"] for f in frames for l in f["layers"]}), retire))
    rep.check(8, all(f.get("acq_closed") == "yes" for f in frames),
              "%s: every acquire fence was closed" % sc)
    after = fds.get("after close") or fds.get("after the failed open")
    before = fds.get("after setup") or fds.get("before open")
    rep.check(8, after is not None and after["unsignalled"] == 0,
              "%s: no fence is left that the driver would never signal" % sc, str(after))
    rep.check(8, after is not None and before is not None and after["open"] <= before["open"],
              "%s: no descriptor is left behind" % sc,
              "after setup %s, after close %s" % (before and before["open"],
                                                 after and after["open"]))


OPEN_FAIL = ("fail-CREATE_SESSION", "fail-GET_SESSION_INFO")


def check_fences(logdir, scenarios, rep):
    for sc in scenarios:
        if sc in OPEN_FAIL:
            lines = read(os.path.join(logdir, sc + ".repl.log"))
            joined = "\n".join(lines)
            rep.check(8, re.search(r"^open -> -(\d+)$", joined, re.M) is not None,
                      "%s: open() fails cleanly, with an error" % sc,
                      str([l for l in lines if l.startswith("open -> ")]))
            rep.check(8, "FAULT" not in joined and "STUCK" not in joined,
                      "%s: it does not crash or hang" % sc)
            fence_and_fd_checks(logdir, sc, rep)
        elif sc.startswith("fail-"):
            fence_and_fd_checks(logdir, sc, rep, want_failed_frame=True)
        elif sc == "frames1000":
            fds = fd_lines(os.path.join(logdir, sc + ".repl.log"))
            marks = ["after 100 frames", "after 500 frames", "after 1000 frames"]
            opens = [fds[m]["open"] for m in marks if m in fds]
            rep.check(8, len(opens) == 3 and max(opens) == min(opens),
                      "1000 frames do not grow the descriptor table", str(opens))
            fence_and_fd_checks(logdir, sc, rep)
        else:
            hal = os.path.join(logdir, sc + ".repl.log")
            fds = fd_lines(hal)
            rep.check(8, fds.get("after close", {}).get("unsignalled") == 0,
                      "%s: no fence left open at close" % sc)


# -------------------------------------------------------------- the frame loop

def check_frame_loop(logdir, scenarios, rep):
    """SurfaceFlinger's side of the fence/timeline contract.

    The scenario composes one frame per panel vsync and, like SurfaceFlinger,
    refuses to compose while the previous frame's retire fence has not
    signalled (SurfaceFlinger.cpp:1826-1836, 1954-1959).  On this kernel that
    fence is the present fence GET_PRESENT_FENCE created, and it only signals
    because the composer told the driver which session owns the primary path
    (DISP_IOCTL_SET_SESSION_MODE -> primary_display.c:7188 -> :4800-4822);
    a composer that skips that call freezes the display after one frame.
    """
    _g = need(rep, 10, logdir, "stall", scenarios)
    if _g is None:
        return
    lines = read(os.path.join(logdir, "stall.repl.log"))
    got = None
    for line in lines:
        m = re.match(r"^present_loop: frames=(\d+) presented=(\d+) missed=(\d+)$", line)
        if m:
            got = tuple(int(x) for x in m.groups())
    rep.check(10, got is not None, "stall: the frame loop ran to its end",
              str([l for l in lines if l.startswith("present_loop")]))
    if got is None:
        return
    frames, presented, missed = got
    rep.check(10, presented == frames and missed == 0,
              "stall: every frame reached the panel, none was skipped for an "
              "unsignalled retire fence",
              "frames=%d presented=%d missed=%d" % got)
    # the same run powers the panel off and on in the middle
    modes = re.findall(r"setPowerMode (\w+) -> (-?\d+)", "\n".join(lines))
    rep.check(10, [m[0] for m in modes] == ["OFF", "NORMAL"] and all(int(v) == 0 for _, v in modes),
              "stall: the off/on in the middle succeeded and frames kept coming",
              str(modes))
    fds = fd_lines(os.path.join(logdir, "stall.repl.log"))
    rep.check(10, fds.get("after close", {}).get("unsignalled") == 0,
              "stall: no fence is left unsignalled at close",
              str(fds.get("after close")))

    # The same loop with the tap refusing DISP_IOCTL_SET_SESSION_MODE
    # (HWC_TAP_FAIL): the driver never learns which session owns the primary
    # path, so the first frame's retire fence stays unsignalled and every later
    # frame is skipped.  That is the phone's symptom, and it is what makes the
    # run above a test of this ioctl rather than of the harness.
    if "stall-nomode" not in scenarios:
        return
    lines = read(os.path.join(logdir, "stall-nomode.repl.log"))
    got = None
    for line in lines:
        m = re.match(r"^present_loop: frames=(\d+) presented=(\d+) missed=(\d+)$", line)
        if m:
            got = tuple(int(x) for x in m.groups())
    rep.check(10, got is not None, "stall-nomode: the frame loop ran to its end",
              str([l for l in lines if l.startswith("present_loop")]))
    if got is None:
        return
    frames, presented, missed = got
    rep.check(10, presented == 1 and missed == frames - 1,
              "stall-nomode: without SET_SESSION_MODE the display stops after the "
              "first frame, exactly as on the phone",
              "frames=%d presented=%d missed=%d" % got)
    tap = "\n".join(read(os.path.join(logdir, "stall-nomode.repl.tap.log")))
    rep.check(10, "pgc->session_id is 0" in tap,
              "stall-nomode: the emulated driver says why it released nothing",
              "seen" if "pgc->session_id is 0" in tap else "the tap log has no such line")


# ----------------------------------------------------------- shim sequence

def check_shim_sequence(logdir, scenarios, rep):
    hal = read(os.path.join(logdir, "basic.repl.log"))
    joined = "\n".join(hal)
    rep.check(9, "registerProcs done" in joined, "procs are registered before any frame")
    rep.check(9, re.search(r"query TYPES_SUPPORTED -> err=0 value=1", joined) is not None,
              "query(TYPES_SUPPORTED) answers the primary display")
    rep.check(9, re.search(r"getDisplayConfigs -> err=0 n=1", joined) is not None,
              "one display config")
    frames = parse_hal(os.path.join(logdir, "basic.repl.log"))[1]
    rep.check(9, bool(frames) and all(f["prepare"] == 0 and f["set"] == 0 for f in frames),
              "prepare and set accept the shim's three-display list",
              str([(f["prepare"], f["set"]) for f in frames]))
    if "blankflight" not in scenarios:
        return
    blank = read(os.path.join(logdir, "blankflight.repl.log"))
    joined = "\n".join(blank)
    modes = re.findall(r"setPowerMode (\w+) -> (-?\d+)", joined)
    rep.check(9, bool(modes) and all(int(v) == 0 for _, v in modes),
              "blank, doze and unblank succeed while frames are in flight", str(modes))
    bframes = parse_hal(os.path.join(logdir, "blankflight.repl.log"))[1]
    rep.check(9, len(bframes) == 2 and all(f["set"] == 0 for f in bframes),
              "frames still compose after the blank/unblank cycle",
              "%d frames" % len(bframes))


# ---------------------------------------------------------------- main

def main():
    if len(sys.argv) < 2:
        print(__doc__.strip().splitlines()[0], file=sys.stderr)
        return 2
    logdir = sys.argv[1]
    scenarios = sys.argv[2:]
    rep = Report()
    print("findings, from %s" % logdir)
    # The "stall" runs drive SurfaceFlinger's frame loop, including frames
    # composed while the panel is off and a layer reduction between the two
    # scenes, so the per-frame composition checks (which pair every frame with
    # the one SET_INPUT_BUFFER it produced) do not apply to them;
    # check_frame_loop() is the check for those runs.
    per_frame = [s for s in scenarios if not s.startswith("stall")]
    check_handle_layout(logdir, per_frame, rep)
    check_vsync(logdir, scenarios, rep)
    check_composition(logdir, [s for s in per_frame if not s.startswith("fail-")], rep)
    check_alpha(logdir, per_frame, rep)
    check_stale_inputs(logdir, per_frame, rep)
    check_overlay_eligibility(logdir, per_frame, rep)
    check_max_layer(logdir, per_frame, rep)
    check_fences(logdir, scenarios, rep)
    check_frame_loop(logdir, scenarios, rep)
    check_shim_sequence(logdir, scenarios, rep)
    print("%s: %d check(s) failed" % ("FAILED" if rep.failed else "PASSED", rep.failed))
    return 1 if rep.failed else 0


if __name__ == "__main__":
    sys.exit(main())
