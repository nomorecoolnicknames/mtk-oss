// SPDX-License-Identifier: Apache-2.0
//
// The chip side of mnld: the power-on handshake, the frames the stock daemon
// sends and the frame decoder for everything the chip sends back.
// SPEC.md sections 1, 2 and 7.

#include "mnld.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <stdlib.h>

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

/* The start-up configuration frame.  The recorded frame is 106 bytes whose
 * fields come from the NVRAM record and from the engine's own state; the
 * layout is not recovered (SPEC.md section 7.2), so the payload is zero except
 * for the two fields that are known: the format version at offset 0 and the
 * zero terminator of the aiding strings.  Sending a full-size frame with
 * zeroed unknown fields is a deliberate, documented difference: it keeps the
 * frame structure the chip expects without inventing values. */
int mnld_chip_boot_config(mnld_state_t *st, uint32_t elapsed_ms)
{
    uint8_t payload[MNLD_CFG_LEN];
    memset(payload, 0, sizeof(payload));
    (void)elapsed_ms;
    return mnld_chip_send(st, MNLD_CFG_CMD, payload, sizeof(payload));
}

/* The engine download: numbered fragments of at most MNLD_DOWNLOAD_MAX bytes,
 * each answered with a 0x32.  The recording has 45 fragments carrying 61440
 * bytes; the image itself is opaque and its source is unknown, so it comes
 * from a file the device configuration names. */
int mnld_chip_download(mnld_state_t *st, const uint8_t *image, size_t len)
{
    if (!image || !len)
        return 0;
    size_t off = 0;
    uint16_t seq = 1;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > (size_t)st->cfg.download_max)
            chunk = (size_t)st->cfg.download_max;
        uint8_t *payload = malloc(chunk + MNLD_DOWNLOAD_SEQ);
        if (!payload)
            return -1;
        payload[0] = (uint8_t)(seq & 0xFF);
        payload[1] = (uint8_t)(seq >> 8);
        memcpy(payload + MNLD_DOWNLOAD_SEQ, image + off, chunk);
        int rc = mnld_chip_send(st, MNLD_DOWNLOAD_CMD, payload,
                                chunk + MNLD_DOWNLOAD_SEQ);
        free(payload);
        if (rc != 0)
            return -1;
        off += chunk;
        seq++;
    }
    return 0;
}

/* One 1 Hz cycle: the frame group the recording shows written as a single
 * 199-byte buffer, in this order.  Payload contents are unknown except for
 * the command ids and sizes (SPEC.md section 7.2). */
int mnld_chip_periodic(mnld_state_t *st, uint32_t elapsed_ms)
{
    static const struct {
        uint8_t cmd;
        uint8_t len;
    } group[] = {
        {0x00, 4}, {0x01, 17}, {0x03, 2}, {0x03, 94},
        {0x08, MNLD_CFG_SMALL_LEN}, {MNLD_TICK_CMD, 0}, {0x05, 2},
    };
    uint8_t buf[256];
    size_t used = 0;
    uint8_t payload[128];

    st->tick_count++;
    memset(payload, 0, sizeof(payload));
    for (size_t i = 0; i < sizeof(group) / sizeof(group[0]); i++) {
        uint8_t body[94];
        memset(body, 0, sizeof(body));
        if (group[i].len == 4) {
            /* 32-bit millisecond counter: the only field of the 0x00 frame
             * that changes every cycle in the recording. */
            body[0] = (uint8_t)(elapsed_ms);
            body[1] = (uint8_t)(elapsed_ms >> 8);
            body[2] = (uint8_t)(elapsed_ms >> 16);
            body[3] = (uint8_t)(elapsed_ms >> 24);
        }
        int n = chip_encode_frame(group[i].cmd, body, group[i].len, buf + used,
                                  sizeof(buf) - used);
        if (n < 0)
            return -1;
        used += (size_t)n;
    }
    if (write_all(st->chip_fd, buf, used) != 0)
        return -1;
    st->tx_frames += sizeof(group) / sizeof(group[0]);
    return 0;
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
    uint8_t payload[2] = {MNLD_STOP_SUB, 0x00};
    return mnld_chip_send(st, MNLD_STOP_CMD, payload, sizeof(payload));
}

/* Everything the chip sends back.  Section 5.2 lists the payload maps; the
 * only ones this daemon consumes are the per-channel measurement block and
 * the navigation words. */
void mnld_chip_dispatch(mnld_state_t *st, const chip_frame_view_t *view)
{
    chip_message_t msg;
    if (chip_decode_message(view->cmd, view->payload, view->payload_len, &msg) !=
        0) {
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
    case 0x29: {
        /* One block of raw per-channel measurement fields per frame.  The
         * field map in SPEC.md 5.2 puts the channel slot in byte 0, but the
         * recorded blocks carry values that are not a plain slot number
         * (NOTES-recording.md section 3), so nothing here depends on it: the
         * bytes are stored as they arrive and a slot index is handed out in
         * arrival order. */
        pthread_mutex_lock(&st->lock);
        unsigned slot = st->meas_next % MNLD_MAX_SATS;
        st->meas_next++;
        st->meas[slot].channel = msg.u.c29.channel;
        st->meas[slot].remap = msg.u.c29.remap;
        memcpy(st->meas[slot].raw, msg.u.c29.raw, sizeof(st->meas[slot].raw));
        st->meas[slot].seen++;
        pthread_mutex_unlock(&st->lock);
        break;
    }
    case 0x2B:
    case 0x4B:
    case 0x4D: {
        /* Navigation words: ten 32-bit subframe words after a short header
         * (SPEC.md 5.2).  Feed the ephemeris decoder when the words form a
         * subframe 1..3 with a valid parity-free preamble. */
        const uint32_t *words = view->cmd == 0x2B ? msg.u.c2b.word
                                                  : view->cmd == 0x4B
                                                        ? msg.u.c4b.word
                                                        : msg.u.c4d.word;
        gps_how_t how;
        gps_ephemeris_t eph;
        if (gps_decode_subframe(words, &how, &eph) != 0) {
            mnld_log(&st->cfg, "rx cmd=%02x: navigation words not a subframe",
                     view->cmd);
            break;
        }
        int prn = how.subframe_id > 0 ? (int)(words[0] & 0) : 0;
        (void)prn; /* PRN comes from the header, layout not recovered */
        pthread_mutex_lock(&st->lock);
        int slot = -1;
        for (int i = 0; i < MNLD_MAX_EPH; i++) {
            if (st->eph[i].valid &&
                st->eph[i].eph.iode == eph.iode &&
                st->eph[i].eph.iodc == eph.iodc) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            for (int i = 0; i < MNLD_MAX_EPH; i++) {
                if (!st->eph[i].valid) {
                    slot = i;
                    break;
                }
            }
        }
        if (slot >= 0) {
            st->eph[slot].valid = 1;
            st->eph[slot].eph = eph;
            st->eph[slot].how = how;
        }
        pthread_mutex_unlock(&st->lock);
        mnld_log(&st->cfg, "rx cmd=%02x: subframe %d iode=%d week=%d",
                 view->cmd, how.subframe_id, eph.iode, eph.week);
        break;
    }
    case 0x28:
    case 0x30:
    case 0x2C:
    case 0x14:
    case 0x31:
    case 0x32:
        /* Received and validated; the fields are not consumed yet. */
        break;
    default:
        break;
    }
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
        uint8_t rec[52];
        ssize_t n = read(fd, rec, sizeof(rec));
        close(fd);
        if (n == (ssize_t)sizeof(rec))
            mnld_log(&st->cfg, "nvram: 52-byte GPS record read");
        else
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

    if (st->cfg.download_file[0]) {
        fd = open(st->cfg.download_file, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            uint8_t *buf = malloc(1u << 20);
            if (buf) {
                ssize_t n = read(fd, buf, 1u << 20);
                if (n > 0) {
                    *image = buf;
                    *image_len = (size_t)n;
                } else {
                    free(buf);
                }
            }
            close(fd);
        } else {
            mnld_log(&st->cfg, "download: %s: %s", st->cfg.download_file,
                     strerror(errno));
        }
    }
    return 0;
}
