// SPDX-License-Identifier: Apache-2.0
/*
 * Configure the MediaTek connectivity combo chip through the WMT character
 * device, power it on and answer the driver's commands.  Replaces the stock
 * 6620_launcher; SPEC.md sections 9-18 give the contract.
 *
 * The firmware is uploaded by the kernel, which does not know the file names:
 * when the chip is powered on, wmt_ctrl_patch_search() puts "srh_patch" on
 * the device and waits two seconds for this program to hand the patch list
 * over (SET_PATCH_NUM / SET_PATCH_INFO) and to write "ok" back.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>

#include <connectivity.h>
#include <mtkoss_config.h>

#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "6620_launcher"

/* Patch file header: the version at offset 22, then one byte with the number
 * of patches (high nibble) and the place of this one (low nibble), then the
 * rest of the load address. */
#define PATCH_VERSION_OFFSET 22

#define WMT_READ_CHUNK 255
#define POWER_ON_RETRIES 20
#define CHIP_ID_RETRY_MS 300
#define OPEN_RETRY_MS 300
#define POLL_TIMEOUT_MS 2000
#define THREAD_NAME "pwr_on_conn"

static int g_wmt_fd = -1;
static int g_stp_mode;
static char g_patch_folder[256];
static char g_patch_name[256];

/* Platform default or the device configuration file's patch_folder
 * (CONFIG.md).  A command-line -p overrides it. */
static void load_config(void) {
    struct mtkoss_config* cfg = mtkoss_config_load("connectivity");
    const char* folder = mtkoss_config_str(cfg, "patch_folder", CONNECTIVITY_DEFAULT_PATCH_FOLDER);

    snprintf(g_patch_folder, sizeof(g_patch_folder), "%s",
             folder != NULL && folder[0] != '\0' ? folder : CONNECTIVITY_DEFAULT_PATCH_FOLDER);
    mtkoss_config_free(cfg);
}

/* Chip ids whose connectivity lives on the SOC itself (SPEC.md section 12). */
static int is_soc_chip_id(int chipid) {
    size_t i;

    for (i = 0;
         i < sizeof(connectivity_launcher_soc_ids) / sizeof(connectivity_launcher_soc_ids[0]);
         i++) {
        if ((int)connectivity_launcher_soc_ids[i] == chipid) return 1;
    }
    return 0;
}

static volatile sig_atomic_t g_terminate;

static void sig_handler(int sig) {
    if (sig == SIGHUP) {
        printf("sig_hup...\n");
        return;
    }
    printf("sig_term...\n");
    g_terminate = 1;
    /* From here on the driver must not send through us any more. */
    ioctl(g_wmt_fd, WMT_IOCTL_SET_LAUNCHER_KILL, 1);
}

static void install_signals(void) {
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_IGN;
    sigaction(SIGCHLD, &sa, NULL);
    sigaction(SIGPIPE, &sa, NULL);
    sa.sa_handler = sig_handler;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}

/* wmt_loader sets this once the connectivity drivers answered.  There is no
 * timeout: a launcher that runs too early would program the HIF of a chip that
 * is not powered yet. */
static void wait_for_driver_ready(void) {
    char value[PROPERTY_VALUE_MAX];

    for (;;) {
        if (property_get(CONNECTIVITY_PROP_DRIVER_READY, value, NULL) > 0 &&
            strcmp(value, "yes") == 0) {
            ALOGI("get property(%s) is %s", CONNECTIVITY_PROP_DRIVER_READY, value);
            return;
        }
        usleep(200000);
    }
}

/*
 * Ask the driver for the chip id.  Only an answer above zero is written back
 * to the property; 0 means the driver has not talked to the chip yet and -1
 * that the WMT task is not up, and neither is stored (SPEC.md section 11).
 */
static int chip_id_round(const char* stored, int* stored_id) {
    char value[PROPERTY_VALUE_MAX];
    int chip_id;
    int ret;

    ALOGI("key:(%s)-value:(%s),chipId:0x%04x", CONNECTIVITY_PROP_CHIP_ID, stored, *stored_id);

    chip_id = ioctl(g_wmt_fd, WMT_IOCTL_WMT_QUERY_CHIPID, 0);
    if (chip_id <= 0) return chip_id;

    ALOGI("chip id is 0x%x", chip_id);
    ALOGI("chiId:0x%x, setting to property(%s)", chip_id, CONNECTIVITY_PROP_CHIP_ID);
    snprintf(value, sizeof(value), "0x%04x", chip_id);
    ret = property_set(CONNECTIVITY_PROP_CHIP_ID, value);
    if (ret)
        ALOGI("set property(%s) to %s failed,iRet:%d, errno:%d", CONNECTIVITY_PROP_CHIP_ID, value,
              ret, errno);
    else
        ALOGI("set property(%s) to %s succeed.", CONNECTIVITY_PROP_CHIP_ID, value);

    property_get(CONNECTIVITY_PROP_CHIP_ID, value, NULL);
    ALOGI("chipIdProp:key(%s)value(%s)", CONNECTIVITY_PROP_CHIP_ID, value);
    return chip_id;
}

/*
 * Coredump policy.  "user" builds get it switched off and the property is
 * pinned to "0"; "eng" always uses the AEE dump; "userdebug" honours whatever
 * the property asks for.
 */
static void set_coredump_flag(void) {
    char build[PROPERTY_VALUE_MAX];
    char value[PROPERTY_VALUE_MAX];
    int mode = 0;
    int len;

    if (g_wmt_fd < 0) {
        ALOGI("%s:invalid wmt fd", __func__);
        return;
    }

    len = property_get(CONNECTIVITY_PROP_BUILD_TYPE, build, NULL);
    if (len <= 0) return;
    ALOGI("key:(%s)-value:(%s)", CONNECTIVITY_PROP_BUILD_TYPE, build);

    if (strcmp(build, "eng") == 0) {
        mode = 1;
        ALOGI("Connectivity coredump set default aee mode: %d", mode);
    } else if (strcmp(build, "userdebug") == 0) {
        if (property_get(CONNECTIVITY_PROP_COREDUMP_MODE, value, NULL) > 0) {
            ALOGI("key:(%s)-value:(%s)", CONNECTIVITY_PROP_COREDUMP_MODE, value);
            if (strcmp(value, "1") == 0) {
                mode = 1;
                ALOGI("Connectivity coredump set aee mode: %d", mode);
            } else if (strcmp(value, "2") == 0) {
                mode = 2;
                ALOGI("Connectivity coredump set stp_dump mode: %d", mode);
            } else {
                mode = 0;
                ALOGI("Connectivity coredump is disabled!");
            }
        } else {
            ALOGI("get coredump_mode property(%s) failed", CONNECTIVITY_PROP_COREDUMP_MODE);
            ALOGI("Connectivity coredump is disabled!");
        }
    } else {
        property_set(CONNECTIVITY_PROP_COREDUMP_MODE, "0");
        ALOGI("set property(%s) to %s succeed.", CONNECTIVITY_PROP_COREDUMP_MODE, "0");
        mode = 0;
    }

    ioctl(g_wmt_fd, WMT_IOCTL_WMT_COREDUMP_CTRL, mode);
}

/* The ROM patch family of a chip; NULL when this program has no patches for
 * it (the prefix table is device data). */
static const char* patch_prefix(int chip_id) {
    size_t i;

    for (i = 0; i < sizeof(connectivity_patch_prefixes) / sizeof(connectivity_patch_prefixes[0]);
         i++) {
        if ((int)connectivity_patch_prefixes[i].chip_id == chip_id)
            return connectivity_patch_prefixes[i].prefix;
    }
    return NULL;
}

/*
 * Read the header of one patch file.  Returns the number of patches in the set
 * and fills *info, or 0 when the file is not for this firmware version.
 */
static int read_patch_info(const char* path, int fw_version, struct wmt_patch_info* info) {
    uint8_t ver[2], hdr[4];
    int count = 0;
    int fd = open(path, O_RDONLY);

    if (fd < 0) {
        ALOGI("open patch file(%s) failed", path);
        return 0;
    }
    if (lseek(fd, PATCH_VERSION_OFFSET, SEEK_SET) < 0) {
        ALOGE("seek failed");
        goto done;
    }
    /* Two single-byte reads with their own messages (SPEC.md section 15). */
    if (read(fd, &ver[0], 1) != 1) {
        ALOGI("read patchVer1 failed!");
        goto done;
    }
    if (read(fd, &ver[1], 1) != 1) {
        ALOGI("read patchVer failed!");
        goto done;
    }
    ALOGI("fw Ver in patch: 0x%04x", ver[0] << 8 | ver[1]);
    /* Only the low byte has to agree, as in the stock program. */
    if (ver[1] != (fw_version & 0xff)) goto done;

    if (read(fd, hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr)) {
        ALOGI("read patchInfo failed!");
        goto done;
    }
    ALOGI("read patch info:0x%02x,0x%02x,0x%02x,0x%02x", hdr[0], hdr[1], hdr[2], hdr[3]);

    memset(info, 0, sizeof(*info));
    info->seq = hdr[0] & 0x0f;
    info->addr[1] = hdr[1];
    info->addr[2] = hdr[2];
    info->addr[3] = hdr[3];
    snprintf(info->name, sizeof(info->name), "%s", path);
    count = hdr[0] >> 4;
    /* The kernel stores the entry at index seq - 1 without a check
     * (wmt_dev.c:2155), so a broken header must not reach it. */
    if (info->seq < 1 || (int)info->seq > count) {
        ALOGE("%s: bad patch number %u of %d", path, info->seq, count);
        count = 0;
    }
done:
    close(fd);
    return count;
}

/* "srh_patch": tell the driver which patch files belong to this chip. */
static int cmd_search_patch(void) {
    struct wmt_patch_info info;
    const char* prefix;
    const char* folder = g_patch_folder[0] ? g_patch_folder : CONNECTIVITY_DEFAULT_PATCH_FOLDER;
    char path[sizeof(info.name)];
    struct dirent* de;
    DIR* dir;
    int chip_id, fw_version;
    int total = 0;
    size_t i;

    /* Without a usable fd the handler refuses the command (SPEC.md section 15). */
    if (g_wmt_fd <= 0) {
        ALOGE("file descriptor is not valid");
        return -1;
    }

    chip_id = ioctl(g_wmt_fd, WMT_IOCTL_GET_CHIP_INFO, WMT_CHIP_INFO_CHIPID);
    for (i = 0;
         i < sizeof(connectivity_launcher_aliases) / sizeof(connectivity_launcher_aliases[0]);
         i++) {
        if ((int)connectivity_launcher_aliases[i].from != chip_id) continue;
        if (connectivity_launcher_aliases[i].to == CONNECTIVITY_CHIP_FAMILY_6735)
            ALOGI("for denali chipid convert");
        else if (connectivity_launcher_aliases[i].to == CONNECTIVITY_CHIP_FAMILY_6755)
            ALOGI("for jade chipid convert");
        break;
    }

    prefix = patch_prefix(chip_id);
    if (prefix == NULL) return 0;
    ALOGI("patch name pre-fix:%s", prefix);

    fw_version = ioctl(g_wmt_fd, WMT_IOCTL_GET_CHIP_INFO, WMT_CHIP_INFO_FWVER);
    ALOGI("fwVersion:0x%04x", fw_version);

    dir = opendir(folder);
    if (dir == NULL) {
        ALOGE("patch path cannot be opened");
        return -1;
    }
    while ((de = readdir(dir)) != NULL) {
        int count;

        if (strncmp(de->d_name, prefix, strlen(prefix)) != 0) continue;
        snprintf(path, sizeof(path), "%s/%s", folder, de->d_name);
        ALOGI("%s", path);
        count = read_patch_info(path, fw_version, &info);
        if (count == 0) continue;
        if (total == 0) {
            total = count;
            ALOGI("gpatchnum = [%d]", total);
            ioctl(g_wmt_fd, WMT_IOCTL_SET_PATCH_NUM, total);
        } else if ((int)info.seq > total) {
            ALOGE("%s: patch %u does not fit a set of %d", path, info.seq, total);
            continue;
        }
        ALOGI("gdwonseq = [%d]", info.seq);
        ioctl(g_wmt_fd, WMT_IOCTL_SET_PATCH_INFO, &info);
    }
    closedir(dir);
    return 0;
}

/* UART mode is not used on this platform: there is nothing to close, and
 * reopening it is an error. */
static int cmd_close_stp(void) {
    return 0;
}
static int cmd_rst_stp(void) {
    return -1;
}

static const struct {
    const char* name;
    int (*run)(void);
} commands[] = {
        {"close_stp", cmd_close_stp},
        {"rst_stp", cmd_rst_stp},
        {"srh_patch", cmd_search_patch},
};

/* Read one command of the driver, run it and write the answer.  Anything but
 * "ok" fails the operation the driver is in (WMT_write, wmt_dev.c:1784). */
static void handle_command(void) {
    char cmd[WMT_READ_CHUNK + 1];
    char resp[32];
    ssize_t n;
    size_t i;

    n = read(g_wmt_fd, cmd, WMT_READ_CHUNK);
    if (n <= 0) {
        ALOGI("POLLIN(%d) but read fail:%d", g_wmt_fd, (int)n);
        return;
    }
    cmd[n] = '\0';

    snprintf(resp, sizeof(resp), "cmd not found");
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strncmp(cmd, commands[i].name, strlen(commands[i].name)) == 0) {
            int ret = commands[i].run();

            if (ret == 0)
                snprintf(resp, sizeof(resp), "ok");
            else
                snprintf(resp, sizeof(resp), "resp_%d", ret);
            break;
        }
    }
    ALOGI("cmd(%s) resp(%s)", cmd, resp);
    n = write(g_wmt_fd, resp, strlen(resp));
    if (n != (ssize_t)strlen(resp))
        fprintf(stderr, "write resp(%d) fail: len(%d), errno(%d, %s)\n", g_wmt_fd, (int)n, errno,
                strerror(errno));
}

/*
 * Power the chip on once at start-up, so that the patch is in before anybody
 * wants WiFi or Bluetooth.  It needs its own thread: the driver sends
 * "srh_patch" while this ioctl is still running.
 */
static void* pwr_on_conn(void* arg) {
    int chip_id = (int)(intptr_t)arg;
    int retry;

    pthread_setname_np(pthread_self(), THREAD_NAME);
    ALOGI("enter power on connsys flow");
    for (retry = 0; retry < POWER_ON_RETRIES; retry++) {
        if (ioctl(g_wmt_fd, WMT_IOCTL_LPBK_POWER_CTRL, 1) == 0) break;
        ioctl(g_wmt_fd, WMT_IOCTL_LPBK_POWER_CTRL, 0);
        ALOGI("power on %x failed, retrying, retry counter:%d", chip_id, retry);
        usleep(1000000);
    }
    return NULL;
}

static void usage(int consys) {
    if (consys) {
        printf("Usage: consys_launcher -m mode -p patchfolderpath\n");
        printf("-m (BT/GPS/FM common interface mode selection)\n");
        printf("-1: UART mode (common interface: UART)\n");
        printf("-3: BTIF mode (common interface: BTIF)\n");
        printf("-4: SDIO mode (common interface: SDIO)\n");
        printf("-p (MTK WCN soc conssy chip firmware patch location)\n");
        printf("e.g. consys_launcher -m 3 -p /etc/firmware/\n");
    } else {
        printf("Usage: 6620_launcher -m mode -p patchfolderpath "
               "[-d uartdevicenode] [-b baudrate] [-c uartflowcontrol]\n");
        printf("-p (MTK WCN Combo chip firmware patch location)\n");
        printf("-e.g. /etc/firmware\n");
    }
}

int main(int argc, char** argv) {
    char chip_id_str[PROPERTY_VALUE_MAX] = {0};
    pthread_t thread;
    int chip_id;
    int opt;
    int ret;

    install_signals();
    load_config();

    wait_for_driver_ready();

    /* The node can be missing for a moment after the loader asked the kernel to
     * run the driver init; retry for ever, 300 ms apart (SPEC.md section 10). */
    for (;;) {
        g_wmt_fd = open(CONNECTIVITY_WMT_DEV, O_RDWR | O_NOCTTY);
        if (g_wmt_fd >= 0) break;
        ALOGI("Can't open device node(%s) error:%d", CONNECTIVITY_WMT_DEV, errno);
        usleep(OPEN_RETRY_MS * 1000);
    }
    ALOGE("open device node succeed.(Node:%s, fd:%d)", CONNECTIVITY_WMT_DEV, g_wmt_fd);

    property_get(CONNECTIVITY_PROP_CHIP_ID, chip_id_str, NULL);
    chip_id = (int)strtoul(chip_id_str, NULL, 16);

    /* While the driver answers -1 sleep 300 ms and ask once more; any other
     * answer, 0 included, ends the wait and is used as it is (SPEC.md section 11). */
    for (;;) {
        int stored = chip_id;

        chip_id = chip_id_round(chip_id_str, &stored);
        if (chip_id >= 0) break;
        usleep(CHIP_ID_RETRY_MS * 1000);
        chip_id = ioctl(g_wmt_fd, WMT_IOCTL_WMT_QUERY_CHIPID, 0);
        ALOGI("chiId from kernel by ioctl:0x%04x", chip_id);
        if (chip_id != -1) break;
    }
    ALOGI("chiId:0x%04x", chip_id);

    {
        size_t i;
        for (i = 0;
             i < sizeof(connectivity_launcher_aliases) / sizeof(connectivity_launcher_aliases[0]);
             i++) {
            if ((int)connectivity_launcher_aliases[i].from != chip_id) continue;
            if (connectivity_launcher_aliases[i].to == CONNECTIVITY_CHIP_FAMILY_6735)
                ALOGI("for denali chipid convert");
            else if (connectivity_launcher_aliases[i].to == CONNECTIVITY_CHIP_FAMILY_6755)
                ALOGI("for jade chipid convert");
            chip_id = (int)connectivity_launcher_aliases[i].to;
            break;
        }
    }

    if (is_soc_chip_id(chip_id)) {
        ALOGI("run SOC chip flow");
        /* BTIF carries BT, GPS and FM; WiFi goes over SDIO. */
        g_stp_mode = STP_BTIF_FULL;
    } else {
        ALOGI("run combo chip flow");
        g_stp_mode = STP_SDIO;
    }

    while ((opt = getopt(argc, argv, "m:d:b:c:p:n:?")) != -1) {
        switch (opt) {
            case 'm':
                g_stp_mode = atoi(optarg);
                ALOGI("stpmode[%d]", g_stp_mode);
                break;
            case 'p':
                snprintf(g_patch_folder, sizeof(g_patch_folder), "%s", optarg);
                break;
            case 'n':
                snprintf(g_patch_name, sizeof(g_patch_name), "%s", optarg);
                break;
            case 'd':
            case 'b':
            case 'c':
                /* UART-mode only; the common interface runs over BTIF and never
                 * configures a serial port. */
                break;
            default:
                usage(!is_soc_chip_id(chip_id));
                break;
        }
    }

    ioctl(g_wmt_fd, WMT_IOCTL_SET_PATCH_NAME, g_patch_name);
    /* HIF config word: STP interface in the low nibble, FM strap in bits 4-7. */
    ioctl(g_wmt_fd, WMT_IOCTL_SET_STP_MODE, (g_stp_mode & 0xf) | (WMT_FM_COMM << WMT_HIF_FM_SHIFT));

    set_coredump_flag();

    ioctl(g_wmt_fd, WMT_IOCTL_SET_LAUNCHER_KILL, 0);

    /* A driver that keeps the chip powered answers 0 here.  This kernel does not
     * implement the request and fails it with -EINVAL, so the chip is powered on
     * from here (wmt_dev.c:2217-2224). */
    if (ioctl(g_wmt_fd, WMT_IOCTL_GET_APO_FLAG, 0) != 0) {
        sigset_t stop, old;

        /* The stop signals belong to the main thread. */
        sigemptyset(&stop);
        sigaddset(&stop, SIGTERM);
        sigaddset(&stop, SIGINT);
        pthread_sigmask(SIG_BLOCK, &stop, &old);
        ret = pthread_create(&thread, NULL, pwr_on_conn, (void*)(intptr_t)chip_id);
        pthread_sigmask(SIG_SETMASK, &old, NULL);
        if (ret) {
            ALOGE("create pwr on thread fail");
        } else {
            pthread_detach(thread);
            ALOGI("create pwr on thread ok");
        }
    } else {
        ALOGI("no supported always power on");
    }

    /* The timeout bounds the wait when a stop signal lands between the test and
     * the poll(). */
    while (!g_terminate) {
        struct pollfd pfd = {.fd = g_wmt_fd, .events = POLLIN};

        ret = poll(&pfd, 1, POLL_TIMEOUT_MS);
        if (ret < 0) {
            if (errno == EINTR) continue;
            ALOGI("poll error:%d errno:%d, %s", ret, errno, strerror(errno));
            break;
        }
        if (ret > 0 && (pfd.revents & POLLIN)) handle_command();
    }

    close(g_wmt_fd);
    g_wmt_fd = -1;
    return 0;
}
