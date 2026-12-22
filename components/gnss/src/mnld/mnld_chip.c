// SPDX-License-Identifier: Apache-2.0
//
// The chip side of mnld: the power-on handshake, the frames libmnl sends
// (payloads from mnld_frames.c) and the decoder for what the chip sends back.
// SPEC.md sections 1, 2 and 7.

#include "mnld.h"
#include "mtkoss_blob.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* The three numeric ioctls the stock daemon issues on /dev/stpgps, in this
 * order (stp_chrdev_gps.c:46-51, recording).  They are plain commands, not
 * _IO* encodings. */
#define MNLD_IOCTL_CO_CLOCK 11
#define MNLD_IOCTL_RTC 10
#define MNLD_IOCTL_EFUSE 9

/* Baud the stock daemon asks for while probing the stream as a tty; the
 * kernel driver does not implement termios, so every call fails with ENOTTY
 * and nothing changes (SPEC.md section 7). */
#define MNLD_TTY_BAUD B115200

static int write_all(int fd, const uint8_t *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, buf + done, len - done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

static int write_file(const char *path, const char *value)
{
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int rc = write_all(fd, (const uint8_t *)value, strlen(value));
    close(fd);
    return rc;
}

/* pwrctl takes "2" on start and "0" on stop (the legacy driver stores the
 * value with kstrtoint and powers up for any non-zero value,
 * drivers/misc/mediatek/connectivity/gps/gps.c "pwrctl").  The recorded daemon
 * writes pwrctl first and state later, so the two are separate calls. */
int mnld_chip_power(const mnld_cfg_t *cfg, int on)
{
    return write_file(cfg->pwrctl, on ? "2" : "0");
}

/* state takes the same values and is written once the aiding data is loaded
 * and again before power-down. */
int mnld_chip_state(const mnld_cfg_t *cfg, int on)
{
    return write_file(cfg->state, on ? "2" : "0");
}

int mnld_chip_open(mnld_state_t *st)
{
    st->chip_fd = open(st->cfg.chip_dev, O_RDWR | O_CLOEXEC | O_LARGEFILE);
    if (st->chip_fd < 0)
        return -1;
    chip_splitter_init(&st->split, st->split_raw, sizeof(st->split_raw),
                       st->split_payload, sizeof(st->split_payload));
    return 0;
}

void mnld_chip_close(mnld_state_t *st)
{
    if (st->chip_fd >= 0) {
        close(st->chip_fd);
        st->chip_fd = -1;
    }
}

/* COMBO_IOC_CO_CLOCK_FLAG, COMBO_IOC_RTC_FLAG and COMBO_IOC_D1_EFUSE_GET.
 * The driver returns the answer as the syscall's return value, not through the
 * argument (stp_chrdev_gps.c:309-334), so a negative result is a failure and
 * anything else is the value.  The recording shows 3, 0 and 1; the stock
 * daemon reads all three and nothing in its frame stream depends on them, so
 * the values are logged and kept for later.  Returns the number of values
 * read. */
int mnld_chip_ioctl_probe(mnld_state_t *st)
{
    static const int cmds[] = {MNLD_IOCTL_CO_CLOCK, MNLD_IOCTL_RTC,
                               MNLD_IOCTL_EFUSE};
    static const char *names[] = {"co_clock", "rtc_flag", "efuse"};
    int got = 0;
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        int value = ioctl(st->chip_fd, cmds[i], 0);
        if (value >= 0) {
            got++;
            mnld_log(&st->cfg, "chip ioctl %s = %d", names[i], value);
        } else {
            mnld_log(&st->cfg, "chip ioctl %s failed: %s", names[i],
                     strerror(errno));
        }
    }
    return got;
}

/* The stock daemon probes the stream as a tty three times (TCGETS, TCSETS,
 * TCFLSH) before the first frame, before the engine download and before the
 * first 1 Hz cycle.  On /dev/stpgps every call fails; the probe is kept so the
 * byte order on a real UART port would still be programmed. */
int mnld_chip_tty_probe(mnld_state_t *st)
{
    struct termios tio;
    memset(&tio, 0, sizeof(tio));
    int rc = 0;
    if (ioctl(st->chip_fd, TCGETS, &tio) != 0)
        rc = -1;
    cfsetispeed(&tio, MNLD_TTY_BAUD);
    cfsetospeed(&tio, MNLD_TTY_BAUD);
    tio.c_cflag |= CLOCAL | CREAD;
    if (ioctl(st->chip_fd, TCSETS, &tio) != 0)
        rc = -1;
    if (ioctl(st->chip_fd, TCFLSH, TCIOFLUSH) != 0)
        rc = -1;
    return rc;
}

int mnld_chip_send(mnld_state_t *st, uint8_t cmd, const uint8_t *payload,
                   size_t len)
{
    uint8_t wire[CHIP_SPLITTER_PAYLOAD_MAX + 16];
    int n = chip_encode_frame(cmd, payload, len, wire, sizeof(wire));
    if (n < 0)
        return -1;
    if (write_all(st->chip_fd, wire, (size_t)n) != 0)
        return -1;
    st->tx_frames++;
    mnld_log(&st->cfg, "tx cmd=%02x plen=%zu wire=%d", cmd, len, n);
    return 0;
}

/* Read one frame.  Returns 1 with a frame, 0 on timeout, -1 on a closed
 * device.  The read size is the one the stock daemon uses; the splitter keeps
 * partial frames across reads. */
int mnld_chip_read_frame(mnld_state_t *st, int timeout_ms,
                         chip_frame_view_t *view)
{
    uint8_t buf[512];
    size_t wire = 0;

    for (;;) {
        int r;
        while ((r = chip_splitter_pop(&st->split, view, &wire)) == 1) {
            st->rx_frames++;
            return 1;
        }
        if (st->stopping)
            return -1;
        fd_set rfds;
        struct timeval tv;
        FD_ZERO(&rfds);
        FD_SET(st->chip_fd, &rfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        r = select(st->chip_fd + 1, &rfds, NULL, NULL, timeout_ms < 0 ? NULL : &tv);
        if (r == 0)
            return 0;
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        ssize_t n = read(st->chip_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        if (chip_splitter_push(&st->split, buf, (size_t)n) != 0) {
            st->decode_errors++;
            mnld_log(&st->cfg, "rx: splitter overflow, resynchronising");
            continue;
        }
        st->dropped = st->split.dropped;
    }
}

/* The start-up configuration frame as libmnl's func_521c builds it
 * (mnld_frames.c); without NVRAM record or tables its clock fields stay 0. */
int mnld_chip_boot_config(mnld_state_t *st, uint32_t elapsed_ms)
{
    uint8_t payload[MNLD_CFG_LEN];
    (void)elapsed_ms;
    if (mnld_build_cfg(&st->tab, &st->nv, &st->cfg.chip, (uint16_t)st->nfrag, payload) != 0)
        mnld_log(&st->cfg, "config frame: clock fields missing (NVRAM or tables)");
    return mnld_chip_send(st, MNLD_CFG_CMD, payload, sizeof(payload));
}

/* The engine download in libmnl's fragments (mnld_frag_plan), each with its
 * LE16 number and answered by the chip with 0x32. */
int mnld_chip_download(mnld_state_t *st, const uint8_t *image, size_t len)
{
    if (!image || !len || st->nfrag <= 0)
        return 0;
    size_t off = 0;
    uint8_t *payload = malloc(MNLD_DOWNLOAD_SEQ + 1408);
    if (!payload)
        return -1;
    for (int i = 0; i < st->nfrag && off < len; i++) {
        uint16_t seq = (uint16_t)(i + 1);
        size_t chunk = st->frag[i];
        if (chunk > 1408 || off + chunk > len)
            break;
        payload[0] = (uint8_t)(seq & 0xFF);
        payload[1] = (uint8_t)(seq >> 8);
        memcpy(payload + MNLD_DOWNLOAD_SEQ, image + off, chunk);
        if (mnld_chip_send(st, MNLD_DOWNLOAD_CMD, payload, chunk + MNLD_DOWNLOAD_SEQ) != 0) {
            free(payload);
            return -1;
        }
        /* The stock daemon sends the next fragment only after the echo. */
        mnld_chip_wait(st, 0x32, seq, MNLD_ANSWER_MS);
        off += chunk;
    }
    free(payload);
    return 0;
}

/* 0x05 with a subcommand and one 32-bit argument (func_91a6c, n = 2). */
int mnld_chip_sub(mnld_state_t *st, uint8_t sub, uint32_t arg)
{
    uint8_t p[5];
    mnld_build_sub(sub, arg, p);
    return mnld_chip_send(st, 0x05, p, sizeof(p));
}

/* A two-byte frame: one byte and a zero (05/2, 08/2). */
int mnld_chip_simple(mnld_state_t *st, uint8_t cmd, uint8_t b0)
{
    uint8_t p[2] = {b0, 0x00};
    return mnld_chip_send(st, cmd, p, sizeof(p));
}

/* The frame group of one engine cycle (func_10a68, tail at 0x114e0), one
 * write; the first group, after the download, adds 04/28 and 08/4. */
int mnld_chip_periodic(mnld_state_t *st, int first)
{
    uint8_t buf[512];
    size_t used = 0;
    uint8_t p00[4], p01[17], p03a[2] = {0, 0}, p03b[94], p04[28];
    static const uint8_t p0810[10] = {0x06, 0x00, 0x10, 0xa8, 0xe8, 0x03,
                                      0xff, 0xff, 0xff, 0xff}; /* 0x10dc0-0x10e16 */
    static const uint8_t p084[4] = {0x10, 0x00, 0x10, 0x00};  /* 0x10e94 */
    static const uint8_t p052[2] = {0x29, 0x00};              /* 0x114f2 */

    /* 00/4: last 0x2c tick + 1000 ms (0x10d7a), one period on if the chip was quiet */
    pthread_mutex_lock(&st->lock);
    uint32_t v = st->chip_tick + 1000u;
    if (!first && (int32_t)(v - st->tick_sent) <= 0)
        v = st->tick_sent + 1000u;
    st->tick_sent = v;
    pthread_mutex_unlock(&st->lock);
    chip_wr_split32(p00, v); /* func_919b8: two halfwords, high first */

    struct timespec ts;
    int tv = clock_gettime(CLOCK_REALTIME, &ts) == 0;
    mnld_build_time((double)ts.tv_sec + ts.tv_nsec / 1e9, tv, p01);
    int svlen = mnld_build_svlist(&st->tab, &st->cfg.chip, p03b);
    if (!st->tab.sv_order_ok && first)
        mnld_log(&st->cfg, "03/94: no search order table, PRNs in ascending order");
    memset(p04, 0xff, sizeof(p04)); /* func_914e0 */

    const struct {
        uint8_t cmd;
        const uint8_t *p;
        uint8_t len;
        int only_first;
    } group[] = {
        {0x00, p00, 4, 0},     {0x01, p01, 17, 0},   {0x03, p03a, 2, 0},
        {0x03, p03b, (uint8_t)svlen, 0},   {0x04, p04, 28, 1},   {0x08, p0810, 10, 0},
        {0x08, p084, 4, 1},    {MNLD_TICK_CMD, NULL, 0, 0}, {0x05, p052, 2, 0},
    };
    unsigned sent = 0;
    for (size_t i = 0; i < sizeof(group) / sizeof(group[0]); i++) {
        if (group[i].only_first && !first)
            continue;
        int n = chip_encode_frame(group[i].cmd, group[i].p, group[i].len, buf + used,
                                  sizeof(buf) - used);
        if (n < 0)
            return -1;
        used += (size_t)n;
        sent++;
    }
    if (write_all(st->chip_fd, buf, used) != 0)
        return -1;
    st->tx_frames += sent;
    if (!first)
        st->tick_count++;
    return 0;
}

/* After the chip has answered the post-download 05/5: the engine start in
 * libmnl's order, then the first cycle group. */
int mnld_chip_burst(mnld_state_t *st)
{
    /* 05/9 subcommand 10, two zero words (0x112e4) */
    uint8_t p9[9] = {0x0a, 0, 0, 0, 0, 0, 0, 0, 0};
    int rc = mnld_chip_send(st, 0x05, p9, sizeof(p9));
    rc |= mnld_chip_sub(st, 0x32, 0); /* 0x79b1e */
    rc |= mnld_chip_sub(st, 0x36, 0); /* 0x79254: state byte == 1 */
    rc |= mnld_chip_sub(st, 0x2a, 0); /* 0x781d8: func_4b750 */
    rc |= mnld_chip_sub(st, 0x34, 1); /* 0x4f6e6 */
    if (st->cfg.interval_ms)              /* newer libmnl builds only */
        rc |= mnld_chip_sub(st, 0x0f, (uint32_t)st->cfg.interval_ms);
    rc |= mnld_chip_sub(st, 0x15, 2); /* 0x1135a */
    rc |= mnld_chip_periodic(st, 1);
    return rc ? -1 : 0;
}

/* The recorded daemon opens and reads the state attribute once per cycle
 * (363 opens in the cold session, one per second). */
int mnld_chip_state_read(mnld_state_t *st)
{
    int fd = open(st->cfg.state, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char value = 0;
    ssize_t n = read(fd, &value, 1);
    close(fd);
    if (n == 1 && value != '2' && st->cfg.verbose)
        mnld_log(&st->cfg, "state reads '%c'", value);
    return n == 1 ? 0 : -1;
}

int mnld_chip_stop(mnld_state_t *st)
{
    /* 05/2 "04 00", as libmnl ends a session (0x62c2, 0x68de, 0x19816) */
    return mnld_chip_simple(st, MNLD_STOP_CMD, MNLD_STOP_SUB);
}

/* End of an epoch: solve from this epoch's channels and the ephemerides
 * collected so far.  Called with st->lock held. */
static void epoch_close(mnld_state_t *st)
{
    const gps_ephemeris_t *eph[33];
    for (int i = 0; i < 33; i++)
        eph[i] = st->eph_valid[i] ? &st->eph[i] : NULL;
    gnss_fix_t fix;
    int r = gnss_fix_epoch(st->epoch.ch, (size_t)st->epoch.n, eph, &fix);
    st->last = st->epoch;
    st->epochs_closed++;
    if (r == 0) {
        st->fix = fix;
        st->fix_valid = 1;
        st->fix_tick_ms = st->epoch.tick_ms;
    } else {
        st->fix_valid = 0;
        st->fix.nsv = fix.nsv;
    }
    mnld_log(&st->cfg, "epoch tick=%u channels=%d usable=%d fix=%d", st->epoch.tick_ms,
             st->epoch.n, fix.nsv, st->fix_valid);
    st->epoch.n = 0;
}

/* Navigation words of one satellite (0x2b): check the parity of each word,
 * collect subframes 1..3 and keep the ephemeris once they agree. */
static void nav_block(mnld_state_t *st, const uint8_t *payload, size_t len,
                      const uint32_t chip_words[10])
{
    chip_nav_head_t h;
    if (chip_nav_head(payload, len, &h) != 0 || h.svid < 1 || h.svid > 32)
        return;
    uint32_t w[10];
    for (int i = 0; i < 10; i++) {
        if (gps_word_from_chip(chip_words[i], &w[i]) != 0) {
            mnld_log(&st->cfg, "nav sv%u word %d: parity", h.svid, i + 1);
            return;
        }
    }
    gps_ephemeris_t eph;
    pthread_mutex_lock(&st->lock);
    int r = gps_eph_builder_add(&st->nav[h.svid], w, &eph);
    if (r == 1) {
        st->eph[h.svid] = eph;
        st->eph_valid[h.svid] = 1;
    }
    pthread_mutex_unlock(&st->lock);
    if (r == 1)
        mnld_log(&st->cfg, "nav sv%u: ephemeris iode=%d toe=%.0f", h.svid, eph.iode,
                 eph.toe);
}

/* Everything the chip sends back.  Section 5.2 lists the payload maps; this
 * daemon consumes the epoch frames (0x28, 0x29, 0x2c) and the navigation
 * words (0x2b).  After the download the payloads arrive obfuscated, as
 * libmnl's func_958e undoes them (SPEC.md 5.5). */
/* Wait until the receive thread has counted count frames of cmd. */
int mnld_chip_wait(mnld_state_t *st, uint8_t cmd, unsigned count, int timeout_ms)
{
    for (int t = 0; t < timeout_ms; t++) {
        if (st->rx_count[cmd] >= count)
            return 0;
        usleep(1000);
    }
    mnld_log(&st->cfg, "no 0x%02x answer (%u of %u)", cmd, st->rx_count[cmd], count);
    return -1;
}

void mnld_chip_dispatch(mnld_state_t *st, const chip_frame_view_t *view)
{
    st->rx_count[view->cmd]++;
    uint8_t clear[CHIP_MSG_MAX_BYTES];
    const uint8_t *payload = view->payload;
    if (st->rx_obfuscated && view->payload_len <= sizeof(clear)) {
        memcpy(clear, view->payload, view->payload_len);
        chip_obfuscate(clear, view->payload_len);
        payload = clear;
    }
    chip_message_t msg;
    if (chip_decode_message(view->cmd, payload, view->payload_len, &msg) != 0) {
        st->decode_errors++;
        mnld_log(&st->cfg, "rx cmd=%02x plen=%u: layout mismatch",
                 view->cmd, view->payload_len);
        return;
    }
    if (!msg.known) {
        mnld_log(&st->cfg, "rx cmd=%02x plen=%u: unknown id", view->cmd,
                 view->payload_len);
        return;
    }

    switch (view->cmd) {
    case 0x28:
        pthread_mutex_lock(&st->lock);
        st->epoch.n = 0;
        st->epoch.tick_ms = chip_epoch_tick_ms(0x28, payload, view->payload_len);
        pthread_mutex_unlock(&st->lock);
        break;
    case 0x29: {
        chip_meas_t m;
        if (chip_meas_decode(payload, view->payload_len, &m) != 0)
            break;
        pthread_mutex_lock(&st->lock);
        if (st->epoch.n < MNLD_MAX_SATS)
            st->epoch.ch[st->epoch.n++] = m;
        pthread_mutex_unlock(&st->lock);
        break;
    }
    case 0x2B:
        nav_block(st, payload, view->payload_len, msg.u.c2b.word);
        break;
    case 0x2C:
        pthread_mutex_lock(&st->lock);
        st->chip_tick = chip_epoch_tick_ms(0x2C, payload, view->payload_len);
        epoch_close(st);
        pthread_mutex_unlock(&st->lock);
        break;
    default:
        /* Received and validated; not consumed. */
        break;
    }
}

/* want bytes at off of path (the phone's libmnl.so), checked against a
 * SHA-256 when one is given so another library version is rejected. */
static uint8_t *read_region(const mnld_cfg_t *cfg, const char *what, const char *path,
                            long off, size_t want, const char *sha, size_t *got)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        mnld_log(cfg, "%s: %s: %s", what, path, strerror(errno));
        return NULL;
    }
    uint8_t *buf = malloc(want);
    ssize_t n = buf ? pread(fd, buf, want, (off_t)off) : -1;
    close(fd);
    if (n <= 0) {
        mnld_log(cfg, "%s: short read from %s", what, path);
        free(buf);
        return NULL;
    }
    if (sha && sha[0]) {
        uint8_t md[32];
        char hex[65];
        mtkoss_sha256(buf, (size_t)n, md);
        mtkoss_sha256_hex(md, hex);
        if (strcasecmp(hex, sha) != 0) {
            mnld_log(cfg, "%s: hash %.16s does not match, skipped", what, hex);
            free(buf);
            return NULL;
        }
    }
    *got = (size_t)n;
    return buf;
}

static void read_image(const mnld_cfg_t *cfg, mnld_tables_t *tab, uint8_t **image,
                       size_t *image_len)
{
    if (cfg->libmnl_sha256[0])
        mnld_log(cfg, "libmnl: %s is a build this platform does not list (sha256 %s); "
                 "give its regions in gnss.conf", cfg->download_file, cfg->libmnl_sha256);
    else if (cfg->libmnl_known)
        mnld_log(cfg, "libmnl: %s is a known build", cfg->download_file);
    size_t want = cfg->download_size ? (size_t)cfg->download_size : (1u << 20);
    size_t n = 0;
    /* Without a place inside the library there is no image: never send the library itself. */
    if (!cfg->download_offset) {
        static const uint8_t elf[4] = {0x7f, 'E', 'L', 'F'};
        uint8_t *m = read_region(cfg, "download", cfg->download_file, 0, sizeof(elf), NULL, &n);
        int skip = !m || n != sizeof(elf) || memcmp(m, elf, sizeof(elf)) == 0;
        free(m);
        if (skip) {
            mnld_log(cfg, "download: no engine image known for chip %#x in %s", cfg->chip_id,
                     cfg->download_file);
            return;
        }
    }
    uint8_t *buf = read_region(cfg, "download", cfg->download_file, cfg->download_offset,
                               want, cfg->download_sha256, &n);
    if (buf && cfg->download_size && n != want) {
        mnld_log(cfg, "download: short read from %s", cfg->download_file);
        free(buf);
        return;
    }
    *image = buf;
    *image_len = buf ? n : 0;
    /* The image is the checked one, so the bytes in front of it are its header. */
    size_t hn = 0;
    uint8_t *h = buf && cfg->download_offset >= MNLD_IMAGE_HEAD
                     ? read_region(cfg, "image header", cfg->download_file,
                                   cfg->download_offset - MNLD_IMAGE_HEAD, MNLD_IMAGE_HEAD, NULL, &hn)
                     : NULL;
    if (h && hn == MNLD_IMAGE_HEAD) {
        memcpy(tab->head, h, hn);
        tab->head_ok = 1;
    }
    free(h);
}

static void read_tables(mnld_state_t *st)
{
    const mnld_cfg_t *cfg = &st->cfg;
    const char *file = cfg->tables_file[0] ? cfg->tables_file : cfg->download_file;
    size_t n = 0;
    uint8_t *b;
    if (!file[0])
        return;
    if (cfg->config_table_offset &&
        (b = read_region(cfg, "config table", file, cfg->config_table_offset,
                         MNLD_TAB_CONFIG_SIZE, cfg->config_table_sha256, &n))) {
        if (n == MNLD_TAB_CONFIG_SIZE) {
            memcpy(st->tab.clock, b, n);
            st->tab.clock_ok = 1;
        }
        free(b);
    }
    if (cfg->sv_order_offset &&
        (b = read_region(cfg, "search order", file, cfg->sv_order_offset,
                         MNLD_TAB_SV_ORDER_SIZE, cfg->sv_order_sha256, &n))) {
        if (n == MNLD_TAB_SV_ORDER_SIZE) {
            memcpy(st->tab.sv_order, b, n);
            st->tab.sv_order_ok = 1;
        }
        free(b);
    }
    mnld_log(cfg, "tables: config %s, search order %s", st->tab.clock_ok ? "read" : "missing",
             st->tab.sv_order_ok ? "read" : "missing");
}

/* Read the cached navigation data and the calibration block the stock daemon
 * loads before the chip comes up.  The returned image is the engine download
 * source when the configuration names one; the caller frees it. */
int mnld_chip_read_aiding(mnld_state_t *st, uint8_t **image, size_t *image_len)
{
    *image = NULL;
    *image_len = 0;

    /* The 52-byte NVRAM record: field 0 is the DSP device path. */
    int fd = open(st->cfg.nvram_file, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        uint8_t rec[MNLD_NVRAM_LEN];
        ssize_t n = read(fd, rec, sizeof(rec));
        close(fd);
        if (n == (ssize_t)sizeof(rec)) {
            mnld_nvram_parse(rec, sizeof(rec), &st->nv);
            mnld_log(&st->cfg, "nvram: tcxo %u Hz, lna mode %u", st->nv.tcxo_hz,
                     st->nv.lna_mode);
        } else
            mnld_log(&st->cfg, "nvram: short record (%zd bytes)", n);
    } else {
        mnld_log(&st->cfg, "nvram: %s: %s", st->cfg.nvram_file,
                 strerror(errno));
    }

    /* 16-byte calibration block; contents unused by this daemon. */
    fd = open(st->cfg.calib_file, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        uint8_t cal[16];
        if (read(fd, cal, sizeof(cal)) != (ssize_t)sizeof(cal))
            mnld_log(&st->cfg, "calib: short block");
        close(fd);
    }

    if (st->cfg.download_file[0])
        read_image(&st->cfg, &st->tab, image, image_len);
    read_tables(st);
    mnld_log(&st->cfg, "chip id %#x%s", st->cfg.chip_id,
             st->cfg.chip.id ? "" : ": not a chip this platform lists");
    if (*image) {
        st->nfrag = mnld_frag_plan(*image, *image_len, st->frag, MNLD_FRAG_MAX);
        if (st->nfrag < 0)
            st->nfrag = 0;
    }
    return 0;
}
