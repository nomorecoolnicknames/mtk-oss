// SPDX-License-Identifier: Apache-2.0
/*
 * Differential test shim for the FM libraries.
 *
 * LD_PRELOAD library that emulates /dev/fm (the kernel FM driver at
 * drivers/misc/mediatek/fmradio/core/fm_module.c + fm_main.c, see
 * SPEC.md section 7), property_get, usleep and the dlopen("libfmcust.so") lookup,
 * and writes a canonical trace of what crossed the boundary to $FMREC_LOG.
 *
 * Environment:
 *   FMREC_LOG          trace file path
 *   FMREC_PROP_CHIPID  value returned for persist.mtk.wcn.combo.chipid;
 *                      "UNSET" makes property_get report it absent
 *   FMREC_CUST_PATH    path substituted for dlopen("libfmcust.so");
 *                      "MISSING" makes the open fail
 *   FMREC_DEV_ERR      if set, open("/dev/fm") fails with this errno name
 *                      ("ENOENT" or "EACCES")
 *   FMREC_RDS_EVENTS   event_status bits in the simulated rds_t (default
 *                      0xCA: PI|PROGRAMNAME|LAST_RADIOTEXT|AF)
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include "fm_defaults.h"
#include "fm_kernel.h"

#define FM_RDS_SIZE ((int)sizeof(RDSData_Struct))
#define MAX_FAKE_FD 256

static int g_log_fd = -2;
static int g_map[MAX_FAKE_FD]; /* 0 real, 1 open /dev/fm, 2 closed /dev/fm */

struct fm_state {
    int powered; /* 0 off, 1 RX on, 2 TX on */
    int cur_freq;
    int rds_on;
    int rds_pending;
    int muted;
    int antenna;
    int vol;
};

static struct fm_state g_fm;

static unsigned long raw_syscall3(long n, unsigned long a, unsigned long b, unsigned long c) {
    return (unsigned long)syscall(n, a, b, c);
}

static void log_line(const char* fmt, ...) {
    char buf[4096];
    va_list ap;
    int n;

    if (g_log_fd == -2) {
        const char* path = getenv("FMREC_LOG");
        if (!path || !*path) {
            g_log_fd = -1;
        } else {
            g_log_fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        }
    }
    if (g_log_fd < 0) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if ((size_t)n >= sizeof(buf)) {
        n = (int)sizeof(buf) - 1;
    }
    (void)raw_syscall3(SYS_write, (unsigned long)g_log_fd, (unsigned long)buf, (unsigned long)n);
}

static void log_hex(const char* tag, const uint8_t* b, int n) {
    char out[2048];
    int i, o = 0;

    for (i = 0; i < n && o + 3 < (int)sizeof(out); i++) {
        o += snprintf(out + o, sizeof(out) - (size_t)o, "%02x", b[i]);
    }
    out[o] = 0;
    log_line(" %s=%s", tag, out);
}

static int env_int(const char* name, int def) {
    const char* v = getenv(name);
    return (v && *v) ? (int)strtol(v, NULL, 0) : def;
}

static int fm_open_fake(int flags) {
    const char* fail = getenv("FMREC_DEV_ERR");
    int realfd;

    if (fail && *fail) {
        int err = ENOENT;
        if (!strcmp(fail, "EACCES")) {
            err = EACCES;
        } else if (!strcmp(fail, "EPERM")) {
            err = EPERM;
        }
        errno = err;
        log_line("open %s flags=0x%x -> -1 errno=%d\n", FM_DEVICE_NAME, flags, err);
        return -1;
    }
    realfd = (int)raw_syscall3(SYS_openat, (unsigned long)AT_FDCWD, (unsigned long)"/dev/null",
                               (unsigned long)O_RDWR);
    if (realfd < 0) {
        return -1;
    }
    if (realfd < MAX_FAKE_FD) {
        g_map[realfd] = 1;
    }
    log_line("open %s flags=0x%x -> %d\n", FM_DEVICE_NAME, flags, realfd);
    return realfd;
}

int open(const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (path && !strcmp(path, FM_DEVICE_NAME)) {
        return fm_open_fake(flags);
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, mode);
}

int __open_2(const char* path, int flags) {
    if (path && !strcmp(path, FM_DEVICE_NAME)) {
        return fm_open_fake(flags);
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, 0);
}

int open64(const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (path && !strcmp(path, FM_DEVICE_NAME)) {
        return fm_open_fake(flags);
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, mode);
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (path && !strcmp(path, FM_DEVICE_NAME)) {
        return fm_open_fake(flags);
    }
    return (int)syscall(SYS_openat, dirfd, path, flags, mode);
}

int close(int fd) {
    if (fd >= 0 && fd < MAX_FAKE_FD && g_map[fd] == 1) {
        int r = (int)syscall(SYS_close, fd);
        g_map[fd] = 2;
        log_line("close %s -> %d\n", FM_DEVICE_NAME, r);
        return r;
    }
    return (int)syscall(SYS_close, fd);
}

/* ---------------------------------------------------------- simulated FM */

static void wr16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* Deterministic simulated broadcast plan (model, see SPEC.md section 7). */
static void softmute_lookup(int freq, int* rssi, int* valid) {
    switch (freq) {
        case 8800:
            *rssi = -180;
            *valid = 1;
            break;
        case 9100:
            *rssi = -160;
            *valid = 1;
            break;
        case 9600:
            *rssi = -280;
            *valid = 1;
            break;
        case 9800:
            *rssi = -200;
            *valid = 1;
            break;
        case 10100:
            *rssi = -120;
            *valid = 1;
            break;
        case 10400:
            *rssi = -150;
            *valid = 1;
            break;
        case 10750:
            *rssi = -250;
            *valid = 1;
            break;
        default:
            *rssi = -450;
            *valid = 0;
            break;
    }
}

static int is_dese_chan(int freq) {
    static const int list[] = FM_DESE_CHAN_FREQS;
    size_t i;

    if (freq >= 640 && freq <= 1080) {
        freq *= 10;
    }
    for (i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        if (list[i] == freq) {
            return 1;
        }
    }
    return 0;
}

static int pamd_for_freq(int freq) {
    if (freq == 9100) {
        return 15;
    }
    if (freq == 8800) {
        return 10;
    }
    return 4;
}

static void build_rds(uint8_t* buf) {
    const char* ev = getenv("FMREC_RDS_EVENTS");
    unsigned long mask = 0xCA;
    static const char ps[8] = {'T', 'E', 'S', 'T', 0x7f, 'F', 'M', ' '};
    static const char rt[12] = {'H', 'e', 'l', 'l', 'o', 0x01, 'F', 'M', ' ', '1', '2', '3'};
    const char* afsw = getenv("FMREC_AF_SW");
    unsigned long af2 = 9100;
    int i;
    const size_t af0 = offsetof(RDSData_Struct, AF_Data) + offsetof(AF_Info, AF);
    const size_t ps3 = offsetof(RDSData_Struct, PS_Data) + offsetof(PS_Info, PS) + 3 * 8;
    const size_t rt3 = offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextData) + 3 * 64;
    const size_t rtlen = offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextLength);

    if (ev && *ev) {
        mask = strtoul(ev, NULL, 0);
    }
    if (afsw && *afsw) {
        af2 = strtoul(afsw, NULL, 0);
    }
    memset(buf, 0, FM_RDS_SIZE);
    wr16(buf + offsetof(RDSData_Struct, PI), 0x3412);
    wr16(buf + offsetof(RDSData_Struct, AF_Data) + offsetof(AF_Info, AF_Num), 2);
    wr16(buf + af0 + 25 * sizeof(int16_t), 9800);
    wr16(buf + af0 + 26 * sizeof(int16_t), (uint16_t)af2);
    memcpy(buf + ps3, ps, 8);
    for (i = 0; i < 64; i++) {
        buf[rt3 + i] = 0x20;
    }
    memcpy(buf + rt3, rt, sizeof(rt));
    buf[rtlen] = 12;
    wr16(buf + offsetof(RDSData_Struct, event_status), (uint16_t)mask);
}

static ssize_t fm_read_fake(void* buf, size_t count) {
    uint8_t rds[FM_RDS_SIZE];

    if (!buf || count < FM_RDS_SIZE) {
        log_line("read %s len=%zu -> 0\n", FM_DEVICE_NAME, count);
        return 0;
    }
    if (!g_fm.rds_pending) {
        log_line("read %s len=%zu -> 0\n", FM_DEVICE_NAME, count);
        return 0;
    }
    build_rds(rds);
    memcpy(buf, rds, FM_RDS_SIZE);
    g_fm.rds_pending = 0;
    log_line("read %s len=%zu -> %d", FM_DEVICE_NAME, count, FM_RDS_SIZE);
    log_hex("data", rds, FM_RDS_SIZE);
    log_line("\n");
    return FM_RDS_SIZE;
}

static int user_ioctl_from_kernel(long kr) {
    if (kr < 0 && kr >= -4095) {
        errno = (int)(-kr);
        return -1;
    }
    return (int)kr;
}

static long kernel_ioctl(uint32_t req, unsigned long arg, uint8_t* b, int* copy_back) {
    (void)arg;
    *copy_back = 0;

    switch (req) {
        case FM_IOCTL_POWERUP: {
            struct fm_tune_parm p;
            int prev = g_fm.cur_freq;
            memcpy(&p, b, sizeof(p));
            g_fm.powered = 1;
            if (p.freq != prev) {
                g_fm.rds_pending = 0;
            }
            g_fm.cur_freq = p.freq;
            p.err = FM_SUCCESS;
            memcpy(b, &p, sizeof(p));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_POWERDOWN: {
            int32_t type;
            memcpy(&type, b, sizeof(type));
            if (type == 1) {
                if (g_fm.powered == 2) {
                    g_fm.powered = 0;
                }
            } else if (g_fm.powered != 0) {
                g_fm.powered = 0;
                g_fm.rds_on = 0;
                g_fm.rds_pending = 0;
            }
            return 0;
        }
        case FM_IOCTL_TUNE: {
            struct fm_tune_parm p;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            memcpy(&p, b, sizeof(p));
            if (p.freq != g_fm.cur_freq) {
                g_fm.rds_pending = 0;
            }
            g_fm.cur_freq = p.freq;
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_MUTE: {
            uint32_t mute;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            memcpy(&mute, b, sizeof(mute));
            g_fm.muted = mute ? 1 : 0;
            return 0;
        }
        case FM_IOCTL_RDS_ONOFF: {
            uint16_t onoff;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            memcpy(&onoff, b, sizeof(onoff));
            g_fm.rds_on = onoff ? 1 : 0;
            if (g_fm.rds_on) {
                g_fm.rds_pending = 1;
            }
            return 0;
        }
        case FM_IOCTL_RDS_SUPPORT: {
            int32_t support = FM_RDS_ENABLE;
            memcpy(b, &support, sizeof(support));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_IS_FM_POWERED_UP: {
            uint32_t up = g_fm.powered ? 1u : 0u;
            memcpy(b, &up, sizeof(up));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_GETCHIPID: {
            uint16_t chip = (uint16_t)env_int("FMREC_CHIP_ID", FM_DEFAULT_CHIP_ID);
            memcpy(b, &chip, sizeof(chip));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_IS_DESE_CHAN: {
            int32_t f;
            int32_t result;
            memcpy(&f, b, sizeof(f));
            result = is_dese_chan(f);
            memcpy(b, &result, sizeof(result));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_DESENSE_CHECK: {
            fm_desense_check_t p;
            memcpy(&p, b, sizeof(p));
            return (is_dese_chan(p.freq) &&
                    p.rssi < env_int("FMREC_DESENSE_RSSI_TH", FM_DEFAULT_DESENSE_RSSI_TH))
                           ? 1
                           : 0;
        }
        case FM_IOCTL_SOFT_MUTE_TUNE: {
            struct fm_softmute_tune_t p;
            int rssi, valid;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            memcpy(&p, b, sizeof(p));
            softmute_lookup(p.freq, &rssi, &valid);
            p.rssi = rssi;
            p.freq = (fm_u16)p.freq;
            p.valid = valid ? fm_true : fm_false;
            memcpy(b, &p, sizeof(p));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_GETCURPAMD: {
            uint16_t pamd = (uint16_t)pamd_for_freq(g_fm.cur_freq);
            memcpy(b, &pamd, sizeof(pamd));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_PRE_SEARCH:
        case FM_IOCTL_RESTORE_SEARCH:
        case FM_IOCTL_SEEK:
            if (req == FM_IOCTL_SEEK) {
                return -1002; /* bi.seek is NULL in this build */
            }
            if (g_fm.powered != 1) {
                return -1002; /* -FM_EPARA */
            }
            return 0;
        case FM_IOCTL_CQI_GET: {
            struct fm_cqi_req cqi;
            memcpy(&cqi, b, sizeof(cqi));
            if ((int)cqi.ch_num * (int)sizeof(struct fm_cqi) > cqi.buf_size || !cqi.cqi_buf) {
                return -1002;
            }
            return -1002; /* bi.cqi_get is NULL */
        }
        case FM_IOCTL_ANA_SWITCH: {
            int32_t antenna;
            memcpy(&antenna, b, sizeof(antenna));
            g_fm.antenna = antenna;
            return 0;
        }
        case FM_IOCTL_SETVOL: {
            uint32_t vol;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            memcpy(&vol, b, sizeof(vol));
            g_fm.vol = (int)vol;
            return 0;
        }
        case FM_IOCTL_GETVOL: {
            uint32_t vol;
            if (g_fm.powered != 1) {
                return -EPERM;
            }
            vol = (uint32_t)g_fm.vol;
            memcpy(b, &vol, sizeof(vol));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_GET_AUDIO_INFO: {
            fm_audio_info_t info;
            memset(&info, 0, sizeof(info));
            info.aud_path = FM_AUD_I2S;
            info.i2s_info.status = FM_I2S_OFF;
            info.i2s_info.mode = FM_I2S_MASTER;
            info.i2s_info.rate = FM_I2S_32K;
            info.i2s_pad = FM_I2S_PAD_CONN;
            memcpy(b, &info, sizeof(info));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_GET_HW_INFO: {
            struct fm_hw_info info;
            memset(&info, 0, sizeof(info));
            info.chip_id = env_int("FMREC_CHIP_ID", FM_DEFAULT_CHIP_ID);
            info.eco_ver = 1;
            info.rom_ver = 2;
            info.patch_ver = 0x100;
            memcpy(b, &info, sizeof(info));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_GET_I2S_INFO: {
            fm_i2s_info_t i2s;
            memset(&i2s, 0, sizeof(i2s));
            i2s.status = FM_I2S_OFF;
            i2s.mode = FM_I2S_MASTER;
            i2s.rate = FM_I2S_32K;
            memcpy(b, &i2s, sizeof(i2s));
            *copy_back = 1;
            return 0;
        }
        case FM_IOCTL_I2S_SETTING:
            return -1002; /* bi.i2s_set is NULL */
        default:
            return -EPERM;
    }
}

static int req_arg_size(uint32_t req) {
    switch (req) {
        case FM_IOCTL_POWERUP:
        case FM_IOCTL_TUNE:
            return (int)sizeof(struct fm_tune_parm);
        case FM_IOCTL_SEEK:
            return (int)sizeof(struct fm_seek_parm);
        case FM_IOCTL_POWERDOWN:
        case FM_IOCTL_SETVOL:
        case FM_IOCTL_GETVOL:
        case FM_IOCTL_MUTE:
        case FM_IOCTL_GETRSSI:
        case FM_IOCTL_ANA_SWITCH:
        case FM_IOCTL_IS_DESE_CHAN:
        case FM_IOCTL_SETMONOSTERO:
            return (int)sizeof(int32_t);
        case FM_IOCTL_GET_HW_INFO:
            return (int)sizeof(struct fm_hw_info);
        case FM_IOCTL_SOFT_MUTE_TUNE:
            return (int)sizeof(struct fm_softmute_tune_t);
        case FM_IOCTL_DESENSE_CHECK:
            return (int)sizeof(fm_desense_check_t);
        case FM_IOCTL_GETCHIPID:
        case FM_IOCTL_GETCURPAMD:
        case FM_IOCTL_RDS_ONOFF:
            return (int)sizeof(uint16_t);
        case FM_IOCTL_RDS_SUPPORT:
        case FM_IOCTL_IS_FM_POWERED_UP:
            return (int)sizeof(int32_t);
        case FM_IOCTL_I2S_SETTING:
            return (int)sizeof(struct fm_i2s_setting);
        case FM_IOCTL_GET_I2S_INFO:
            return (int)sizeof(fm_i2s_info_t);
        case FM_IOCTL_GET_AUDIO_INFO:
            return (int)sizeof(fm_audio_info_t);
        case FM_IOCTL_CQI_GET:
            return (int)sizeof(struct fm_cqi_req);
        default:
            return 0;
    }
}

static int req_is_output_only(uint32_t req) {
    switch (req) {
        case FM_IOCTL_GETCHIPID:
        case FM_IOCTL_GETCURPAMD:
        case FM_IOCTL_RDS_SUPPORT:
        case FM_IOCTL_IS_FM_POWERED_UP:
        case FM_IOCTL_GETVOL:
        case FM_IOCTL_GETRSSI:
        case FM_IOCTL_GET_HW_INFO:
        case FM_IOCTL_GET_I2S_INFO:
        case FM_IOCTL_GET_AUDIO_INFO:
            return 1;
        default:
            return 0;
    }
}

static int fm_ioctl_fake(int fd, int req_i, unsigned long arg) {
    uint32_t req = (uint32_t)req_i;
    uint8_t buf[64];
    uint8_t out[64];
    int sz = req_arg_size(req);
    int copy_back = 0;
    int has_ptr = 0;
    long kr;
    int rc;

    memset(buf, 0, sizeof(buf));
    memset(out, 0, sizeof(out));

    if (req == FM_IOCTL_PRE_SEARCH || req == FM_IOCTL_RESTORE_SEARCH) {
        log_line("ioctl %s req=0x%08x arg=0x%lx ", FM_DEVICE_NAME, req, arg);
        kr = kernel_ioctl(req, arg, buf, &copy_back);
        rc = user_ioctl_from_kernel(kr);
        log_line("-> ret=%d", rc);
        if (rc < 0) {
            log_line(" errno=%d", errno);
        }
        log_line("\n");
        return rc;
    }
    if (sz > 0 && arg != 0) {
        has_ptr = 1;
        memcpy(buf, (const void*)arg, (size_t)sz);
    }
    /* Special requests whose pointer is a struct containing a pointer. */
    if (req == FM_IOCTL_CQI_GET) {
        memcpy(out, buf, sizeof(out) < 64 ? sizeof(out) : 64);
    }
    log_line("ioctl %s req=0x%08x ", FM_DEVICE_NAME, req);
    if (req == FM_IOCTL_SOFT_MUTE_TUNE) {
        struct fm_softmute_tune_t p;
        memcpy(&p, buf, sizeof(p));
        log_line("in_freq=%u ", (unsigned)p.freq);
    } else if (req == FM_IOCTL_CQI_GET) {
        struct fm_cqi_req cqi;
        memcpy(&cqi, buf, sizeof(cqi));
        log_line("in_ch=%u in_buf_size=%d ", (unsigned)cqi.ch_num, (int)cqi.buf_size);
    } else if (has_ptr && !req_is_output_only(req)) {
        log_hex("in", buf, sz);
        log_line(" ");
    } else if (arg != 0 && sz == 4 && !has_ptr) {
        log_line("in=%08x ", (unsigned)arg);
    }
    kr = kernel_ioctl(req, arg, buf, &copy_back);
    if (copy_back && has_ptr) {
        memcpy((void*)arg, buf, (size_t)sz);
    }
    rc = user_ioctl_from_kernel(kr);
    log_line("-> ret=%d", rc);
    if (rc < 0) {
        log_line(" errno=%d", errno);
    }
    if (has_ptr && copy_back) {
        if (req == FM_IOCTL_CQI_GET) {
            struct fm_cqi_req cqi;
            memcpy(&cqi, buf, sizeof(cqi));
            log_line(" out_ch=%u out_buf_size=%d", (unsigned)cqi.ch_num, (int)cqi.buf_size);
        } else if (req == FM_IOCTL_SOFT_MUTE_TUNE) {
            struct fm_softmute_tune_t p;
            /* The two padding bytes at +6..7 are copied round-trip by the
             * kernel without ever being read; compare the fields only. */
            memcpy(&p, buf, sizeof(p));
            log_line(" out_rssi=%d out_freq=%u out_valid=%u", (int)p.rssi, (unsigned)p.freq,
                     (unsigned)p.valid);
        } else {
            log_hex("out", buf, sz);
        }
    }
    log_line("\n");
    (void)fd;
    return rc;
}

int ioctl(int fd, int request, ...) {
    va_list ap;
    unsigned long arg;

    va_start(ap, request);
    arg = va_arg(ap, unsigned long);
    va_end(ap);

    if (fd >= 0 && fd < MAX_FAKE_FD && g_map[fd] == 1) {
        return fm_ioctl_fake(fd, request, arg);
    }
    if (fd >= 0 && fd < MAX_FAKE_FD && g_map[fd] == 2) {
        errno = EBADF;
        return -1;
    }
    return (int)syscall(SYS_ioctl, fd, request, arg);
}

ssize_t read(int fd, void* buf, size_t count) {
    if (fd >= 0 && fd < MAX_FAKE_FD && g_map[fd] == 1) {
        return fm_read_fake(buf, count);
    }
    if (fd >= 0 && fd < MAX_FAKE_FD && g_map[fd] == 2) {
        errno = EBADF;
        return -1;
    }
    return (ssize_t)syscall(SYS_read, fd, buf, count);
}

/* --------------------------------------------------- property / dlopen / usleep */

int property_get(const char* key, char* value, const char* default_value) {
    const char* val = getenv("FMREC_PROP_CHIPID");
    int len;

    if (!key) {
        key = "";
    }
    if (val && !strcmp(val, "UNSET")) {
        val = NULL;
    }
    if (!val) {
        val = default_value;
    }
    if (!val) {
        if (value) {
            value[0] = 0;
        }
        len = 0;
    } else {
        len = (int)strlen(val);
        if (value) {
            strcpy(value, val);
        }
    }
    log_line("prop_get %s -> \"%s\" (ret=%d)\n", key, value ? value : "", len);
    return len;
}

/* The Android 7 linker keeps its own libdl entry at the head of the library
 * list, where RTLD_NEXT never finds it; android_dlopen_ext is the same call
 * under a name this shim does not take. */
void* android_dlopen_ext(const char* path, int flags, const void* extinfo);

static void* real_dlopen(const char* path, int flags) {
    typedef void* (*dlopen_fn)(const char*, int);
    static dlopen_fn fn;
    if (!fn) fn = (dlopen_fn)dlsym(RTLD_NEXT, "dlopen");
    return fn ? fn(path, flags) : android_dlopen_ext(path, flags, NULL);
}

void* dlopen(const char* filename, int flags) {
    if (filename && !strcmp(filename, "libfmcust.so")) {
        const char* p = getenv("FMREC_CUST_PATH");
        const char* use = p ? p : "libfmcust.so";
        void* h;
        if (!strcmp(use, "MISSING")) {
            use = "/nonexistent/fmrec/libfmcust-missing.so";
        }
        h = real_dlopen(use, flags);
        log_line("dlopen libfmcust.so -> %s\n", h ? "ok" : "fail");
        return h;
    }
    return real_dlopen(filename, flags);
}

int usleep(useconds_t usec) {
    log_line("usleep %u\n", (unsigned)usec);
    return 0;
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    (void)prio;
    (void)tag;
    (void)fmt;
    return 0;
}

__attribute__((constructor)) static void fmrec_init(void) {
    (void)log_line("trace-begin\n");
}
