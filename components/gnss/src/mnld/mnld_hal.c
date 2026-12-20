// SPDX-License-Identifier: Apache-2.0
//
// The sockets towards the GPS HAL.  The HAL the phone runs opens
// /data/gps_mnl/hal2mnld (HAL -> mnld) and /data/gps_mnl/mnld2hal (mnld ->
// HAL); both are AF_UNIX datagram sockets, one message per datagram, nothing
// framed, no checksum (SPEC.md section 8.2).
//
// HAL -> mnld is a one-byte lifecycle code, mnld -> HAL is a 1024-byte buffer
// whose first 32-bit word is the message id.  Both directions are the ones
// components/gps implements on the other end of these sockets.

#include "mnld.h"

#include <errno.h>
#include <grp.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <unistd.h>

#define MNLD_HAL2MNLD "hal2mnld"
#define MNLD_MNLD2HAL "mnld2hal"

/* Message ids towards the HAL (components/gps/SPEC.md section 5.2). */
#define MNLD_MSG_STATUS 0x42
#define MNLD_MSG_REQUEST_SETID 0xE9
#define MNLD_MSG_REQUEST_REFLOC 0xEA
#define MNLD_MSG_LOCATION 0xEB
#define MNLD_MSG_NMEA 0x0A

/* Lifecycle codes from the HAL (components/gps/SPEC.md section 5.1). */
#define MNLD_HAL_INIT 0x00
#define MNLD_HAL_CLEANUP 0x01
#define MNLD_HAL_STOP 0x02
#define MNLD_HAL_START 0x03

/* Build "<dir>/<name>" in a socket-address buffer.  Returns -1 when it does
 * not fit, which the caller reports as a broken configuration. */
static int sock_path(char *dst, size_t cap, const char *dir, const char *name)
{
    size_t d = strlen(dir);
    size_t n = strlen(name);
    if (d + 1 + n + 1 > cap)
        return -1;
    memcpy(dst, dir, d);
    dst[d] = '/';
    memcpy(dst + d + 1, name, n);
    dst[d + 1 + n] = '\0';
    return 0;
}

static int unlink_if_socket(const char *dir, const char *name)
{
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    if (sock_path(path, sizeof(path), dir, name) != 0)
        return -1;
    struct stat sb;
    if (lstat(path, &sb) == 0 && S_ISSOCK(sb.st_mode))
        return unlink(path);
    return 0;
}

static int bind_socket(const char *dir, const char *name)
{
    struct sockaddr_un addr;
    char path[sizeof(addr.sun_path)];

    if (sock_path(path, sizeof(path), dir, name) != 0)
        return -1;
    unlink_if_socket(dir, name);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int mnld_hal_open(mnld_state_t *st)
{
    st->hal_fd = bind_socket(st->cfg.sock_dir, MNLD_HAL2MNLD);
    if (st->hal_fd < 0) {
        mnld_log(&st->cfg, "hal: %s/%s: %s", st->cfg.sock_dir, MNLD_HAL2MNLD,
                 strerror(errno));
        return -1;
    }
    /* The HAL runs as another user: give the socket the stock mode and group
     * (0660, inet) or its datagrams are refused. */
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    if (sock_path(path, sizeof(path), st->cfg.sock_dir, MNLD_HAL2MNLD) == 0) {
        struct group *gr = getgrnam("inet");
        if (chmod(path, 0660) != 0 || (gr && chown(path, (uid_t)-1, gr->gr_gid) != 0))
            mnld_log(&st->cfg, "hal: %s: mode/group: %s", path, strerror(errno));
    }
    /* mnld2hal belongs to the HAL, which binds it; binding it here would
     * unlink the HAL's socket and cut it off.  Only send to it. */
    st->hal_peer = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (st->hal_peer < 0) {
        mnld_log(&st->cfg, "hal: %s/%s: %s", st->cfg.sock_dir, MNLD_MNLD2HAL,
                 strerror(errno));
        return -1;
    }
    mnld_log(&st->cfg, "hal: listening on %s/%s", st->cfg.sock_dir,
             MNLD_HAL2MNLD);
    return 0;
}

void mnld_hal_close(mnld_state_t *st)
{
    if (st->hal_fd >= 0) {
        close(st->hal_fd);
        st->hal_fd = -1;
    }
    if (st->hal_peer >= 0) {
        close(st->hal_peer);
        st->hal_peer = -1;
    }
    unlink_if_socket(st->cfg.sock_dir, MNLD_HAL2MNLD);
}

/* Send one buffered message: the id at offset 0, the body after it, and the
 * rest of the 1024-byte buffer zero, which is what the stock daemon does. */
int mnld_hal_send(mnld_state_t *st, uint32_t id, const void *body, size_t len)
{
    uint8_t buf[MNLD_HAL_MSG];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, &id, sizeof(id));
    if (len > sizeof(buf) - sizeof(id))
        len = sizeof(buf) - sizeof(id);
    if (body && len)
        memcpy(buf + sizeof(id), body, len);
    if (st->hal_peer < 0)
        return -1;
    struct sockaddr_un addr;
    char path[sizeof(addr.sun_path)];
    if (sock_path(path, sizeof(path), st->cfg.sock_dir, MNLD_MNLD2HAL) != 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    ssize_t n = sendto(st->hal_peer, buf, sizeof(buf), 0,
                       (struct sockaddr *)&addr, sizeof(addr));
    return n == (ssize_t)sizeof(buf) ? 0 : -1;
}

/* Status codes of the GpsStatus message: 1 session begin, 2 session end,
 * 3 engine on, 4 engine off (components/gps/gps_hal.c, GpsStatus). */
int mnld_hal_status(mnld_state_t *st, int status)
{
    uint32_t value = (uint32_t)status;
    return mnld_hal_send(st, MNLD_MSG_STATUS, &value, sizeof(value));
}

static void hal_command(mnld_state_t *st, uint8_t code)
{
    switch (code) {
    case MNLD_HAL_INIT:
        st->started = 0;
        mnld_hal_status(st, 1);
        break;
    case MNLD_HAL_START:
        st->started = 1;
        mnld_hal_status(st, 3);
        break;
    case MNLD_HAL_STOP:
        st->started = 0;
        mnld_hal_status(st, 4);
        break;
    case MNLD_HAL_CLEANUP:
        st->started = 0;
        break;
    case 0x05: /* delete aiding: hot   */
    case 0x06: /* delete aiding: warm   */
    case 0x07: /* delete aiding: AGPS   */
    case 0x08: /* delete aiding: full   */
    case 0x09: /* delete aiding: AGPS   */
    {
        mnld_log(&st->cfg, "hal: delete aiding code 0x%02x", code);
        /* The cached navigation data lives in the files the stock daemon
         * rewrites on every stop (SPEC.md 8.3); truncating them is the whole
         * of "delete aiding data" for this daemon. */
        char path[MNLD_PATH_MAX * 2];
        static const char *files[] = {"mtkgps.dat", "cache.dat"};
        for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
            snprintf(path, sizeof(path), "%s/%s", st->cfg.gps_dir, files[i]);
            int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
            if (fd >= 0)
                close(fd);
        }
        break;
    }
    default:
        mnld_log(&st->cfg, "hal: unhandled code 0x%02x", code);
        break;
    }
}

/* Wait for a message from the HAL.  Returns 1 when one was handled, 0 on
 * timeout, -1 when the socket is gone. */
int mnld_hal_poll(mnld_state_t *st, int timeout_ms)
{
    uint8_t buf[MNLD_HAL_MSG];
    if (st->hal_fd < 0)
        return -1;
    fd_set rfds;
    struct timeval tv;
    FD_ZERO(&rfds);
    FD_SET(st->hal_fd, &rfds);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    int r = select(st->hal_fd + 1, &rfds, NULL, NULL, &tv);
    if (r == 0)
        return 0;
    if (r < 0)
        return errno == EINTR ? 0 : -1;
    ssize_t n = recv(st->hal_fd, buf, sizeof(buf), 0);
    if (n <= 0)
        return errno == EINTR ? 0 : -1;

    /* Two encodings on this socket, both in the recording: a one-byte
     * lifecycle code, and a message whose first little-endian word is the id
     * followed by its arguments (components/gps/SPEC.md section 5.1). */
    if (n == 1) {
        mnld_log(&st->cfg, "hal: code 0x%02x", buf[0]);
        hal_command(st, buf[0]);
        return 1;
    }
    uint32_t id;
    memcpy(&id, buf, sizeof(id));
    switch (id) {
    case 0x46: /* inject_time */
    case 0x47: /* inject_location */
    case 0x7D: /* agps_data_conn_open */
    case 0x80: /* agps_ril_ni_message */
    case 0x82: /* agps_ril_set_ref_location */
    case 0x83: /* agps_ril_set_set_id */
    case 0x84: /* agps_set_server */
    case 0x85: /* agps_ril_update_network_state */
    case 0x86: /* agps_ril_update_network_availability */
    case 0x87: /* agps_data_conn_open_with_apn_ip_type */
    case 0x88: /* agps_install_certificates */
    case 0x89: /* agps_revoke_certificates */
        /* Accepted and logged, not applied: how the engine takes aided time,
         * position or SUPL data is not recovered (SPEC.md section 9). */
        mnld_log(&st->cfg, "hal: message id=0x%x len=%zd (not applied)", id, n);
        break;
    default:
        mnld_log(&st->cfg, "hal: unknown message id=0x%x len=%zd", id, n);
        break;
    }
    return 1;
}
