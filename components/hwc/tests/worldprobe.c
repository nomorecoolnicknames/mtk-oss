// SPDX-License-Identifier: Apache-2.0
/*
 * worldprobe: ask the test world (tests/tap) the questions a composer asks the
 * phone's kernel, and print every answer in one "key=value" line.
 *
 * This is not the composer and it does not load one.  It is the audit of the
 * world the composer is tested in: each line below is an answer the tap gives,
 * and tests/audit.py checks it against the kernel line that gives the same
 * answer on the phone.  Where the two disagree the test world is lying to the
 * composer, and a replacement can pass every differential test while being
 * wrong on the device.
 *
 * usage: worldprobe            (needs the tap preloaded)
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "hwc.h"

#define PROBE_DEV HWC_DISP_DEVICE
#define PROBE_FB HWC_FB_DEVICE

static void kv(const char* key, long long v) {
    printf("%s=%lld\n", key, v);
}

static int ioctl_ret(int fd, unsigned long cmd, void* arg, int* err) {
    int r;

    errno = 0;
    r = ioctl(fd, cmd, arg);
    *err = errno;
    return r;
}

/* 0 = signalled, 1 = not signalled, 2 = not a fence this process can wait on */
static int fence_signalled(int fd) {
    int t = 0;

    if (fd < 0) return 2;
    if (ioctl(fd, SYNC_IOC_WAIT, &t) == 0) return 0;
    return (errno == ETIME) ? 1 : 2;
}

/* get_current_time_us() (primary_display.c:1586-1592) is CLOCK_REALTIME
 * microseconds with the seconds masked to 12 bits, so a value the driver wrote
 * is below 4096 * 1e6 and moves with the wall clock.  0 means "never written". */
static const char* ts_kind(unsigned long long ts) {
    if (ts == 0) return "unwritten";
    if (ts < 4096ULL * 1000000ULL) return "realtime-us-12bit";
    return "something-else";
}

int main(void) {
    int fd, fbfd, err, ret;
    disp_session_config cfg;
    disp_session_info info;
    disp_caps_info caps;
    disp_session_vsync_config vs;
    disp_present_fence pf;
    unsigned int dummy = 0;
    int present_fd = -1;
    int i;

    setvbuf(stdout, NULL, _IOLBF, 0);

    fd = open(PROBE_DEV, O_RDWR);
    if (fd < 0) {
        printf("open-dev=FAILED errno=%d\n", errno);
        return 1;
    }
    printf("open-dev=0\n");

    /* --- the session ---------------------------------------------------- */
    memset(&cfg, 0, sizeof(cfg));
    cfg.type = DISP_SESSION_PRIMARY;
    cfg.device_id = 0;
    cfg.mode = DISP_SESSION_DIRECT_LINK_MODE;
    cfg.session_id = 0;
    cfg.user = SESSION_USER_HWC;
    cfg.present_fence_idx = 0;
    cfg.dc_type = DISP_OUTPUT_UNKNOWN;
    cfg.need_merge = 0;
    cfg.tigger_mode = TRIGGER_NORMAL;
    ret = ioctl_ret(fd, DISP_IOCTL_CREATE_SESSION, &cfg, &err);
    kv("create.ret", ret);
    kv("create.session", (long long)cfg.session_id);

    /* --- what the session says about the display ------------------------ */
    memset(&info, 0, sizeof(info));
    info.session_id = cfg.session_id;
    ret = ioctl_ret(fd, DISP_IOCTL_GET_SESSION_INFO, &info, &err);
    kv("info.ret", ret);
    kv("info.session_id", info.session_id);
    kv("info.maxLayerNum", info.maxLayerNum);
    kv("info.isHwVsyncAvailable", info.isHwVsyncAvailable);
    kv("info.displayType", (int)info.displayType);
    kv("info.displayMode", (int)info.displayMode);
    kv("info.displayFormat", info.displayFormat);
    kv("info.displayWidth", info.displayWidth);
    kv("info.displayHeight", info.displayHeight);
    kv("info.vsyncFPS", info.vsyncFPS);
    kv("info.physicalWidth", info.physicalWidth);
    kv("info.physicalHeight", info.physicalHeight);
    kv("info.isConnected", info.isConnected);
    kv("info.isHDCPSupported", info.isHDCPSupported);
    kv("info.isOVLDisabled", info.isOVLDisabled);
    kv("info.const_layer_num", info.const_layer_num);
    kv("info.updateFPS", info.updateFPS);
    kv("info.is_updateFPS_stable", info.is_updateFPS_stable);

    memset(&caps, 0, sizeof(caps));
    ret = ioctl_ret(fd, DISP_IOCTL_GET_DISPLAY_CAPS, &caps, &err);
    kv("caps.ret", ret);
    kv("caps.output_mode", caps.output_mode);
    kv("caps.output_pass", caps.output_pass);
    kv("caps.max_layer_num", (long long)caps.max_layer_num);
    kv("caps.disp_feature", caps.disp_feature);

    /* --- commands this kernel does not implement ------------------------ */
    /* mtk_disp_mgr.c:2032-2094 has no case for nr 210..212 or 214, so the
     * switch falls to its default arm (:2097-2100) and returns -1 (:2027) */
    {
        disp_session_config c2;
        disp_session_layer_num_config l2;

        memset(&c2, 0, sizeof(c2));
        c2.session_id = cfg.session_id;
        c2.type = DISP_SESSION_PRIMARY;
        ret = ioctl_ret(fd, DISP_IOCTL_GET_SESSION_MODE, &c2, &err);
        kv("get_session_mode.ret", ret);
        kv("get_session_mode.errno", err);
        memset(&c2, 0, sizeof(c2));
        c2.session_id = cfg.session_id;
        ret = ioctl_ret(fd, DISP_IOCTL_SET_SESSION_TYPE, &c2, &err);
        kv("set_session_type.ret", ret);
        kv("set_session_type.errno", err);
        memset(&c2, 0, sizeof(c2));
        c2.session_id = cfg.session_id;
        ret = ioctl_ret(fd, DISP_IOCTL_GET_SESSION_TYPE, &c2, &err);
        kv("get_session_type.ret", ret);
        kv("get_session_type.errno", err);
        memset(&l2, 0, sizeof(l2));
        l2.session_id = cfg.session_id;
        l2.max_layer_num = 2;
        ret = ioctl_ret(fd, DISP_IOCTL_SET_MAX_LAYER_NUM, &l2, &err);
        kv("set_max_layer_num.ret", ret);
        kv("set_max_layer_num.errno", err);
    }
    /* an ioctl number no version of this driver knows */
    {
        unsigned int cmd = _IOW('O', 230, unsigned int);

        dummy = 0;
        ret = ioctl_ret(fd, cmd, &dummy, &err);
        kv("unknown_ioctl.ret", ret);
        kv("unknown_ioctl.errno", err);
    }

    /* --- vsync, display awake ------------------------------------------- */
    memset(&vs, 0, sizeof(vs));
    vs.session_id = cfg.session_id;
    vs.vsync_cnt = 0;
    vs.vsync_ts = 0;
    vs.lcm_fps = 0;
    ret = ioctl_ret(fd, DISP_IOCTL_WAIT_FOR_VSYNC, &vs, &err);
    kv("vsync_awake.ret", ret);
    kv("vsync_awake.cnt_in", 0);
    kv("vsync_awake.cnt_out", vs.vsync_cnt);
    printf("vsync_awake.ts=%s\n", ts_kind(vs.vsync_ts));
    kv("vsync_awake.lcm_fps", vs.lcm_fps);

    /* a second wait, this time offering a count of 7: the driver increments
     * what the caller passed (primary_display.c:5549), it does not keep a
     * count of its own */
    memset(&vs, 0, sizeof(vs));
    vs.session_id = cfg.session_id;
    vs.vsync_cnt = 7;
    ret = ioctl_ret(fd, DISP_IOCTL_WAIT_FOR_VSYNC, &vs, &err);
    kv("vsync_awake2.ret", ret);
    kv("vsync_awake2.cnt_in", 7);
    kv("vsync_awake2.cnt_out", vs.vsync_cnt);

    /* --- the present fence, display awake ------------------------------- */
    memset(&pf, 0, sizeof(pf));
    pf.session_id = cfg.session_id;
    pf.present_fence_fd = DISP_PRESENT_FENCE_FD_NONE;
    ret = ioctl_ret(fd, DISP_IOCTL_GET_PRESENT_FENCE, &pf, &err);
    kv("present.ret", ret);
    kv("present.index", pf.present_fence_index);
    kv("present.fd_kind", pf.present_fence_fd == DISP_PRESENT_FENCE_FD_NONE ? -1 : 0);
    present_fd = (int)pf.present_fence_fd;
    kv("present.signalled_before_trigger", fence_signalled(present_fd));

    memset(&cfg, 0, sizeof(cfg));
    cfg.type = DISP_SESSION_PRIMARY;
    cfg.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
    cfg.mode = DISP_SESSION_DIRECT_LINK_MODE;
    cfg.present_fence_idx = pf.present_fence_index;
    cfg.dc_type = DISP_OUTPUT_UNKNOWN;
    cfg.tigger_mode = TRIGGER_NORMAL;
    ret = ioctl_ret(fd, DISP_IOCTL_TRIGGER_SESSION, &cfg, &err);
    kv("trigger_awake.ret", ret);
    /* The trigger only records the index (mtk_disp_mgr.c:527-531 ->
     * gPresentFenceIndex, primary_display.c:6194).  The fence is advanced by
     * the interface vsync (primary_display.c:4816-4822), and only while
     * pgc->session_id is set (:4800).  Nothing has set it yet. */
    kv("trigger_awake.present_signalled", fence_signalled(present_fd));

    /* a vsync, with the driver still not knowing which session owns the path */
    memset(&vs, 0, sizeof(vs));
    vs.session_id = cfg.session_id;
    ret = ioctl_ret(fd, DISP_IOCTL_WAIT_FOR_VSYNC, &vs, &err);
    kv("present_nomode.vsync_ret", ret);
    kv("present_nomode.vsync_signalled", fence_signalled(present_fd));
    if (present_fd >= 0) close(present_fd);

    /* say which session the primary display belongs to: set_session_mode() runs
     * the request through select_session_mode() and then
     * primary_display_switch_mode(), whose exit assigns pgc->session_id
     * (mtk_disp_mgr.c:1916-1926, primary_display.c:7188) */
    {
        disp_session_config sc;

        memset(&sc, 0, sizeof(sc));
        sc.type = DISP_SESSION_PRIMARY;
        sc.device_id = 0;
        sc.mode = DISP_SESSION_DIRECT_LINK_MODE;
        sc.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
        sc.user = SESSION_USER_HWC;
        ret = ioctl_ret(fd, DISP_IOCTL_SET_SESSION_MODE, &sc, &err);
        kv("set_session_mode.ret", ret);
        kv("set_session_mode.errno", err);
    }

    /* the same two steps again, now that the session is known */
    memset(&pf, 0, sizeof(pf));
    pf.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
    pf.present_fence_fd = DISP_PRESENT_FENCE_FD_NONE;
    ret = ioctl_ret(fd, DISP_IOCTL_GET_PRESENT_FENCE, &pf, &err);
    kv("present_mode.ret", ret);
    present_fd = (int)pf.present_fence_fd;
    memset(&cfg, 0, sizeof(cfg));
    cfg.type = DISP_SESSION_PRIMARY;
    cfg.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
    cfg.mode = DISP_SESSION_DIRECT_LINK_MODE;
    cfg.present_fence_idx = pf.present_fence_index;
    cfg.dc_type = DISP_OUTPUT_UNKNOWN;
    cfg.tigger_mode = TRIGGER_NORMAL;
    ret = ioctl_ret(fd, DISP_IOCTL_TRIGGER_SESSION, &cfg, &err);
    kv("present_mode.trigger_ret", ret);
    kv("present_mode.trigger_signalled", fence_signalled(present_fd));
    memset(&vs, 0, sizeof(vs));
    vs.session_id = cfg.session_id;
    ret = ioctl_ret(fd, DISP_IOCTL_WAIT_FOR_VSYNC, &vs, &err);
    kv("present_mode.vsync_ret", ret);
    /* primary_display.c:4816-4822: the present timeline is advanced to
     * gPresentFenceIndex at the vsync */
    kv("present_mode.vsync_signalled", fence_signalled(present_fd));
    if (present_fd >= 0) close(present_fd);

    /* --- blank ---------------------------------------------------------- */
    fbfd = open(PROBE_FB, O_RDWR);
    if (fbfd < 0) {
        printf("open-fb=FAILED errno=%d\n", errno);
        return 1;
    }
    printf("open-fb=0\n");
    for (i = 0; i <= 5; i++) {
        char k[32];

        errno = 0;
        ret = ioctl(fbfd, FBIOBLANK, (unsigned long)i);
        snprintf(k, sizeof(k), "blank.%d.ret", i);
        kv(k, ret);
        snprintf(k, sizeof(k), "blank.%d.errno", i);
        kv(k, errno);
    }

    /* --- vsync and a trigger while the panel is off --------------------- */
    errno = 0;
    ret = ioctl(fbfd, FBIOBLANK, (unsigned long)FB_BLANK_POWERDOWN);
    kv("blank.powerdown.ret", ret);

    memset(&vs, 0, sizeof(vs));
    vs.session_id = cfg.session_id;
    vs.vsync_cnt = 3;
    vs.vsync_ts = 0x1234;
    ret = ioctl_ret(fd, DISP_IOCTL_WAIT_FOR_VSYNC, &vs, &err);
    kv("vsync_asleep.ret", ret);
    kv("vsync_asleep.cnt_in", 3);
    kv("vsync_asleep.cnt_out", vs.vsync_cnt);
    kv("vsync_asleep.ts_unchanged", vs.vsync_ts == 0x1234 ? 1 : 0);

    memset(&pf, 0, sizeof(pf));
    pf.session_id = cfg.session_id;
    pf.present_fence_fd = DISP_PRESENT_FENCE_FD_NONE;
    ret = ioctl_ret(fd, DISP_IOCTL_GET_PRESENT_FENCE, &pf, &err);
    kv("present_asleep.ret", ret);
    kv("present_asleep.index", pf.present_fence_index);
    present_fd = (int)pf.present_fence_fd;

    memset(&cfg, 0, sizeof(cfg));
    cfg.type = DISP_SESSION_PRIMARY;
    cfg.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
    cfg.present_fence_idx = pf.present_fence_index;
    ret = ioctl_ret(fd, DISP_IOCTL_TRIGGER_SESSION, &cfg, &err);
    kv("trigger_asleep.ret", ret);
    /* the driver drops the frame (primary_display.c:6209-6211), so this fence
     * must NOT be signalled by the trigger */
    kv("trigger_asleep.present_signalled", fence_signalled(present_fd));
    if (present_fd >= 0) close(present_fd);

    errno = 0;
    ret = ioctl(fbfd, FBIOBLANK, (unsigned long)FB_BLANK_UNBLANK);
    kv("blank.unblank.ret", ret);
    close(fbfd);

    memset(&cfg, 0, sizeof(cfg));
    cfg.session_id = MAKE_DISP_SESSION(DISP_SESSION_PRIMARY, 0);
    cfg.type = DISP_SESSION_PRIMARY;
    ret = ioctl_ret(fd, DISP_IOCTL_DESTROY_SESSION, &cfg, &err);
    kv("destroy.ret", ret);
    close(fd);
    printf("done=1\n");
    return 0;
}
