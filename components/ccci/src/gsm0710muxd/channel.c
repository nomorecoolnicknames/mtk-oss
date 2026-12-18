// SPDX-License-Identifier: Apache-2.0
/*
 * gsm0710muxd - channel table, pty creation and teardown.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include <ccci_abi.h>
#include <ccci_defaults.h>
#include <ccci_framework.h>
#include <ccci_ports.h>
#include <mtkoss_config.h>
#include "muxd.h"

#define PTY_MASTER CCCI_DEV_PTMX

/* The channel table comes from ccci.conf; its order is the pty creation
 * order.  See SPEC.md, gsm0710muxd section 7 and CONFIG.md. */
#define CHANNEL_NAME_MAX 128
#define CHANNEL_CONFIG_MAX 2048

static int channel_table_dlci[GSM0710_MAX_CHANNELS];
static char channel_table_name[GSM0710_MAX_CHANNELS][CHANNEL_NAME_MAX];
static int channel_table_entries;
int muxd_channel_order[GSM0710_MAX_CHANNELS + 1];
static int channel_config_loaded;

static void load_channel_config(void) {
    char buf[CHANNEL_CONFIG_MAX];
    const char* value;
    struct mtkoss_config* cfg;
    char* save = NULL;
    char* word;

    if (channel_config_loaded) return;
    channel_config_loaded = 1;
    channel_table_entries = 0;
    muxd_channel_order[0] = -1;

    cfg = mtkoss_config_load("ccci");
    value = mtkoss_config_str(cfg, "mux_channels", CCCI_DEFAULT_MUX_CHANNELS);
    if (value && strlen(value) < sizeof(buf)) {
        snprintf(buf, sizeof(buf), "%s", value);
        for (word = strtok_r(buf, " \t", &save);
             word && channel_table_entries < GSM0710_MAX_CHANNELS;
             word = strtok_r(NULL, " \t", &save)) {
            char* eq = strchr(word, '=');
            char* end = NULL;
            const char* path;
            long dlci;
            int i;
            int duplicate = 0;

            if (!eq) continue;
            *eq = '\0';
            dlci = strtol(word, &end, 0);
            path = eq + 1;
            if (!*word || (end && *end) || dlci <= 0 || dlci >= GSM0710_MAX_CHANNELS) continue;
            if (!*path || strlen(path) >= CHANNEL_NAME_MAX) continue;
            for (i = 0; i < channel_table_entries; i++)
                if (channel_table_dlci[i] == dlci) duplicate = 1;
            if (duplicate) continue;

            channel_table_dlci[channel_table_entries] = (int)dlci;
            snprintf(channel_table_name[channel_table_entries], CHANNEL_NAME_MAX, "%s", path);
            muxd_channel_order[channel_table_entries] = (int)dlci;
            channel_table_entries++;
            muxd_channel_order[channel_table_entries] = -1;
        }
    }
    mtkoss_config_free(cfg);
}

struct muxd_channel muxd_channels[GSM0710_MAX_CHANNELS];

void channel_table_init(void) {
    int i;
    int j;

    load_channel_config();
    for (i = 0; i < GSM0710_MAX_CHANNELS; i++) {
        struct muxd_channel* ch = &muxd_channels[i];

        logical_channel_close(ch);
        ch->number = i;
        ch->fd = -1;
        ch->ptsname = NULL;
        ch->devicename = (i != 0) ? PTY_MASTER : NULL;
        ch->name = NULL;
        ch->frame_size = MUXD_DEFAULT_FRAME_SIZE;
        ch->open = 0;
        ch->peer_fc_off = 0;
        ch->pending_len = 0;
        for (j = 0; j < channel_table_entries; j++) {
            if (channel_table_dlci[j] == i) {
                ch->name = channel_table_name[j];
                break;
            }
        }
    }
}

int setup_pty_interface(struct muxd_channel* ch) {
    struct termios tio;
    char* pts;

    if (!ch->devicename) return -1;
    if (ch->fd >= 0) return 0;

    ch->fd = open(ch->devicename, O_RDWR | O_NOCTTY);
    if (ch->fd < 0) {
        MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno), errno);
        return -1;
    }

    pts = ptsname(ch->fd);
    if (!pts) {
        MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno), errno);
        close(ch->fd);
        ch->fd = -1;
        return -1;
    }
    free(ch->ptsname);
    ch->ptsname = strdup(pts);

    memset(&tio, 0, sizeof(tio));
    tio.c_iflag = IGNBRK;
    tio.c_cflag = CS8 | CREAD | CLOCAL | B460800;
    tio.c_cc[VMIN] = 1;
    if (tcsetattr(ch->fd, TCSANOW, &tio) < 0)
        MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno), errno);
    tcflush(ch->fd, TCIFLUSH);

    if (strcmp(ch->devicename, PTY_MASTER) == 0) {
        if (grantpt(ch->fd) < 0)
            MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno),
                    errno);
        if (unlockpt(ch->fd) < 0)
            MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno),
                    errno);
    }

    /* Chown failure is not fatal: rild runs as radio anyway. */
    if (chown(ch->ptsname, CCCI_MUXD_PTY_UID, CCCI_MUXD_PTY_GID) < 0)
        MUX_LOG(4, "setup_pty_interface", "chown %s failed: %s", ch->ptsname, strerror(errno));
    if (ch->name) {
        unlink(ch->name);
        chmod(ch->ptsname, 0660);
        if (symlink(ch->ptsname, ch->name) < 0) {
            MUX_LOG(2, "setup_pty_interface", "system-error: '%s' (code: %d)", strerror(errno),
                    errno);
            return -1;
        }
        MUX_LOG(3, "setup_pty_interface", "symlink done,fd %d: %s->%s", ch->fd, ch->ptsname,
                ch->name);
    }
    MUX_LOG(3, "setup_pty_interface", "New channel properties: number: %d fd: %d device: %s",
            ch->number, ch->fd, ch->devicename);
    ch->pending_len = 0;
    fcntl(ch->fd, F_SETFL, fcntl(ch->fd, F_GETFL) | O_NONBLOCK);
    return 0;
}

void logical_channel_close(struct muxd_channel* ch) {
    if (ch->fd >= 0) {
        MUX_LOG(3, "logical_channel_close", "loical_channel_close close(channel->fd);");
        close(ch->fd);
        ch->fd = -1;
    }
    free(ch->ptsname);
    ch->ptsname = NULL;
    if (ch->name && ch->number != 0) unlink(ch->name);
    ch->open = 0;
    ch->peer_fc_off = 0;
    ch->pending_len = 0;
}

void logical_channel_establish(struct muxd_channel* ch) {
    write_frame(ch->number, NULL, 0, MUX_SABM | MUX_PF);
    MUX_LOG(3, "logical_channel_establish", "Connecting %s to virtual channel %d on %s",
            ch->ptsname ? ch->ptsname : "(none)", ch->number, mux.devicename);
}

/* True while the channel has no bytes cached for a slow pty reader. */
int pty_can_accept(struct muxd_channel* ch, int len) {
    (void)len;
    if (ch->fd < 0) return 0;
    return ch->pending_len == 0;
}

int pty_write(struct muxd_channel* ch, const unsigned char* data, int len) {
    int written;

    if (ch->fd < 0) return -1;
    if (len > (int)sizeof(ch->pending)) return -1;
    if (ch->pending_len) return -1;
    written = write(ch->fd, data, len);
    if (written < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            ch->pending_len = 0;
            return -1;
        }
        written = 0;
    }
    if (written < len) {
        memcpy(ch->pending, data + written, len - written);
        ch->pending_len = len - written;
        MUX_LOG(5, "pseudo_device_read", "%d bytes can't be written to channel %d", len - written,
                ch->number);
    }
    return len;
}

int pty_flush_pending(struct muxd_channel* ch) {
    int written;

    if (ch->fd < 0 || ch->pending_len == 0) return 0;
    written = write(ch->fd, ch->pending, ch->pending_len);
    if (written < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        ch->pending_len = 0;
        return -1;
    }
    if (written < ch->pending_len) {
        memmove(ch->pending, ch->pending + written, ch->pending_len - written);
        ch->pending_len -= written;
    } else {
        ch->pending_len = 0;
    }
    return written;
}
