// SPDX-License-Identifier: Apache-2.0
/*
 * ccci_mdinit - CCCI modem monitor.
 *
 * Opens the CCCI monitor device of one modem, powers it through the CCCI boot
 * node, waits for the boot-stage messages the kernel delivers and publishes
 * the modem status properties.  See SPEC.md, "ccci_mdinit".
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__ANDROID__)
#include <android/log.h>
int __system_property_get(const char* name, char* value);
int __system_property_set(const char* name, const char* value);
/* libnvram.so: NVM_GetFileDesc writes the descriptor and takes the LID. */
int NVM_GetFileDesc(int* fd, int lid, int* size, int* rec_size, char is_read);
int NVM_CloseFileDesc(int fd);
int NVM_GetLIDByName(char* name);
int aee_system_exception(const char* mod, const char* file, int line, const char* fmt, ...);
int release_wake_lock(const char* id);
#else
#define ANDROID_LOG_INFO 4
#define ANDROID_LOG_ERROR 6
static int __android_log_print(int prio, const char* tag, const char* fmt, ...);
#endif

#include <ccci_abi.h>
#include <ccci_defaults.h>
#include <ccci_framework.h>
#include <ccci_ports.h>
#include <ccci_sysfs.h>
#include <mtkoss_config.h>

/* Monitor read failures: pause between attempts and exit instead of spinning. */
#define MON_READ_PAUSE_MS 100
#define MON_READ_LIMIT 50

#define MD_DEV_MAX 3
static const char* const md_monitor_dev[MD_DEV_MAX] = {
        CCCI_DEV_MONITOR,
        CCCI_DEV_MONITOR_MD2,
        CCCI_DEV_MONITOR_MD3,
};

#define CCCI_BOOT_NODE CCCI_SYSFS_BOOT
#define CCCI_VERSION_NODE CCCI_SYSFS_VERSION
#define CCCI_KCFG_NODE CCCI_SYSFS_KCFG
#define CCCI_CFG_DIR CCCI_SETTINGS_DIR
#define CCCI_SETTING_FILE CCCI_SETTINGS_FILE
#define MTK_SSW_MODE_NODE CCCI_SYSFS_SSW_MODE
#define BOOT_MODE_NODE CCCI_SYSFS_BOOT_MODE
#define IPC_TIME_DEV CCCI_DEV_IPC5

/* First word of the mdlog boot-data buffer when no config file exists. */
#define MDLOG_BOOT_DATA 2u

/* Published modem status values, see SPEC.md, "ccci_mdinit". */
enum md_status {
    ST_INIT = -2,
    ST_INIT_DONE = -1,
    ST_READY = 0,
    ST_BOOTUP = 1,
    ST_RESET = 2,
    ST_WAIT_RESET = 3,
    ST_WAIT_STOP = 4,
    ST_STOP = 5,
    ST_FLIGHT = 6,
};

static const char* status_name(int st) {
    switch (st) {
        case ST_INIT:
            return CCCI_STATUS_INIT;
        case ST_INIT_DONE:
            return CCCI_STATUS_INIT_DONE;
        case ST_READY:
            return CCCI_STATUS_READY;
        case ST_BOOTUP:
            return CCCI_STATUS_BOOTUP;
        case ST_RESET:
            return CCCI_STATUS_RESET;
        case ST_WAIT_RESET:
            return CCCI_STATUS_WAIT_RESET;
        case ST_WAIT_STOP:
            return CCCI_STATUS_WAIT_STOP;
        case ST_STOP:
            return CCCI_STATUS_STOP;
        case ST_FLIGHT:
            return CCCI_STATUS_FLIGHT;
        default:
            return CCCI_STATUS_UNDEFINED;
    }
}

static int g_md;
static int g_status;
static int g_evdo_dt_support;
static time_t g_bootup_time;
static char g_tag[24];
static int g_mon_fd = -1;
/* Set by a ready-state EE; the next full BOOT_READY writes report case 2. */
static int g_ee_reported;
/* Set when the early-exception path starts emdlogger1. */
static int g_mdlogger_started;
/* Open extension: whether emdlogger1 may be started at all, read once from
 * CCCI_PROP_MDLOG_ENABLE at start-up.  Default off. */
static int g_mdlog_enable;
/* Per-phone NVRAM record ids, read from ccci.conf at start-up. */
static int g_nvram_md_type_lid = CCCI_DEFAULT_NVRAM_MD_TYPE_LID;
static char g_nvram_sbp_path[256] = CCCI_DEFAULT_NVRAM_SBP_PATH;

static int prop_get(const char* name, char* value, const char* def);

static void config_load(void) {
    struct mtkoss_config* cfg = mtkoss_config_load("ccci");
    char value[92];

    if (cfg) {
        g_nvram_md_type_lid =
                (int)mtkoss_config_int(cfg, "nvram_md_type_lid", CCCI_DEFAULT_NVRAM_MD_TYPE_LID);
        snprintf(g_nvram_sbp_path, sizeof(g_nvram_sbp_path), "%s",
                 mtkoss_config_str(cfg, "nvram_sbp_path", CCCI_DEFAULT_NVRAM_SBP_PATH));
        mtkoss_config_free(cfg);
    }
    g_mdlog_enable = prop_get(CCCI_PROP_MDLOG_ENABLE, value, "0") > 0 && !strcmp(value, "1");
}

static void logp(int prio, const char* fmt, ...) {
    char buf[256];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    __android_log_print(prio, g_tag, "%s", buf);
}

static int prop_get(const char* name, char* value, const char* def) {
    int n;

    value[0] = 0;
    n = __system_property_get(name, value);
    if (n <= 0 && def) {
        snprintf(value, 92, "%s", def);
        return (int)strlen(value);
    }
    return n;
}

static void set_status(int st) {
    char key[40];

    g_status = st;
    snprintf(key, sizeof(key), CCCI_PROP_MD_STATUS_FMT, g_md + 1);
    logp(ANDROID_LOG_INFO, "set md status:%s=%s ", key, status_name(st));
    __system_property_set(key, status_name(st));
    /* The third modem also publishes net.cdma.mdmstat. */
    if (g_md == 2) {
        logp(ANDROID_LOG_INFO, "set md status:%s=%s", CCCI_PROP_NET_CDMA_MDMSTAT, status_name(st));
        __system_property_set(CCCI_PROP_NET_CDMA_MDMSTAT, status_name(st));
    }
}

/*
 * wait_for_property: poll a property every 100 ms, at most wait_msec/100
 * times. Returns 1 when the wanted value (or any value, when want == NULL)
 * showed up.
 */
static int wait_for_property(const char* name, const char* want, int wait_msec) {
    char value[96];
    int loops = wait_msec / 100;
    int i;

    if (loops < 1) loops = 1;
    for (i = 0; i < loops; i++) {
        int n = prop_get(name, value, NULL);

        if (n > 0 && (want == NULL || !strcmp(value, want))) return 1;
        if (i + 1 < loops) usleep(100 * 1000);
    }
    logp(ANDROID_LOG_ERROR, "wait_for_property() failed!name:%s, desired_value:%s", name,
         want ? want : "(any)");
    return 0;
}

/* /sys/kernel/ccci/version: one digit, the CCCI port version. */
static int port_version(void) {
    char buf[2];
    int fd, n;

    fd = open(CCCI_VERSION_NODE, O_RDONLY);
    if (fd < 0) return 1;
    n = (int)read(fd, buf, 2);
    close(fd);
    if (n <= 0) return 0;
    return buf[0] - '0';
}

/* kcfg_setting: "[KEY]:VALUE" lines, see ccci_util_lib_sys.c:503 */
static int kcfg_value(const char* key, int def) {
    char buf[1024];
    char pat[48];
    char* p;
    int fd, n;

    fd = open(CCCI_KCFG_NODE, O_RDONLY);
    if (fd < 0) return def;
    n = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return def;
    buf[n] = 0;
    snprintf(pat, sizeof(pat), "[%s]:", key);
    p = strstr(buf, pat);
    if (!p) return def;
    return atoi(p + strlen(pat));
}

/*
 * Firmware images probed at start-up, in the kernel's MD_LOAD_TYPE order.
 * The value passed to CCCI_IOC_SET_MD_IMG_EXIST is the loader number.
 * See SPEC.md, ccci_mdinit section 8.
 */
struct md_img {
    const char* type_str;
    unsigned int type;
};

static const struct md_img md_imgs[] = {
#define CCCI_FW_IMAGE_ENTRY(type, name) {name, type},
        CCCI_FW_IMAGE_TYPE_TABLE(CCCI_FW_IMAGE_ENTRY)
#undef CCCI_FW_IMAGE_ENTRY
};

/* Fill the loader-number array the kernel ioctl receives. */
static void probe_md_images(unsigned int* found_list, unsigned int* found) {
    char img_name[32];
    char path[128];
    size_t i;

    memset(found_list, 0, CCCI_MAX_IMG_NUM * sizeof(unsigned int));
    *found = 0;
    for (i = 0; i < sizeof(md_imgs) / sizeof(md_imgs[0]); i++) {
        snprintf(img_name, sizeof(img_name), CCCI_FW_IMAGE_FORMAT, 1, md_imgs[i].type_str);
        snprintf(path, sizeof(path), "%s%s", CCCI_FW_IMAGE_CIP_DIR, img_name);
        if (access(path, F_OK) != 0) {
            snprintf(path, sizeof(path), "%s%s", CCCI_FW_IMAGE_DIR, img_name);
            if (access(path, F_OK) != 0) {
                logp(ANDROID_LOG_DEBUG, "looking for %s...", path);
                continue;
            }
        }
        logp(ANDROID_LOG_INFO, "looking for %s...", path);
        logp(ANDROID_LOG_INFO, "find %s", path);
        found_list[*found] = md_imgs[i].type;
        (*found)++;
    }
}

static int open_monitor(void) {
    int tries = 600;

    while (tries-- > 0) {
        int fd = open(md_monitor_dev[g_md], O_RDWR);

        if (fd >= 0) return fd;
        usleep(10 * 1000);
    }
    return -1;
}

static void boot_modem(void) {
    char id = (char)('0' + g_md);
    int fd = open(CCCI_BOOT_NODE, O_RDWR);

    logp(ANDROID_LOG_INFO, "boot modem%d", g_md + 1);
    if (fd < 0) {
        logp(ANDROID_LOG_ERROR, "fail to open %s: %d", CCCI_BOOT_NODE, errno);
        perror(CCCI_BOOT_NODE);
        return;
    }
    if (write(fd, &id, 1) != 1) {
        logp(ANDROID_LOG_ERROR, "fail to write %s to %s: %d", "md id", CCCI_BOOT_NODE, errno);
        perror(CCCI_BOOT_NODE);
    }
    close(fd);
}

static int ccci_ioctl(unsigned long req, unsigned int* arg) {
    unsigned int zero = 0;
    int ret;

    ret = ioctl(g_mon_fd, req, arg ? arg : &zero);
    if (ret < 0) logp(ANDROID_LOG_ERROR, "ioctl 0x%lx failed, errno=%d", req, errno);
    return ret;
}

/*
 * Project-config values used when the EVDO_DT feature is enabled; the caller
 * uses its own default when a query fails.  See SPEC.md, ccci_mdinit.
 */
static int prj_cfg_value(const char* name, int def) {
    const char* v = NULL;

    if (!strcmp(name, CCCI_PRJ_CFG_SLOT1))
        v = CCCI_PRJ_CFG_SLOT1_VALUE;
    else if (!strcmp(name, CCCI_PRJ_CFG_SLOT2))
        v = CCCI_PRJ_CFG_SLOT2_VALUE;
    if (v == NULL) return def;
    return v[0] - '0';
}

/*
 * Send the mdlog boot-data buffer before the boot-node write and on start.
 * The kernel has no such request on this port and answers ENOTTY; the stock
 * blob discards that answer (FUN_00009820 in bin/ccci_mdinit returns 0 without
 * looking at it), so no failure is logged here either.  Sending it with the
 * blob's zero-filled buffer keeps the request on the wire identical.
 * See SPEC.md, ccci_mdinit section 2.
 */
static void mdlog_boot_data(void) {
    unsigned char buf[64];

    memset(buf, 0, sizeof(buf));
    buf[0] = (unsigned char)MDLOG_BOOT_DATA;
    (void)ioctl(g_mon_fd, CCCI_IOC_MDLOG_BOOT_DATA, buf);
}

/* ---------------------------------------------------------------- settings */

/* Log a ccci_setting record: one line for the title and one per field. */
static void setting_dump(const char* title, const struct ccci_setting* st) {
    logp(ANDROID_LOG_INFO, "ccci_setting_dump:%s", title);
    logp(ANDROID_LOG_INFO, "SIM_mode:0x%x", (unsigned int)st->sim_mode);
    logp(ANDROID_LOG_INFO, "slot1_mode:0x%x", (unsigned int)st->slot1_mode);
    logp(ANDROID_LOG_INFO, "slot2_mode:0x%x", (unsigned int)st->slot2_mode);
}

/*
 * Read the default SIM-switch mode from the ssw "mode" attribute
 * (ssw_single_v2/sim_switch.c:76-111).  A failed open or short read yields 0.
 */
static int ssw_default_mode(void) {
    char buf[8];
    int fd, n, mode = 0;

    fd = open(MTK_SSW_MODE_NODE, O_RDONLY);
    if (fd < 0) {
        logp(ANDROID_LOG_INFO, "Open mtk_ssw fail!");
        return 0;
    }
    logp(ANDROID_LOG_INFO, "%s open OK", MTK_SSW_MODE_NODE);
    memset(buf, 0, sizeof(buf));
    n = (int)read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0) {
        logp(ANDROID_LOG_INFO, "Can't read ssw default!");
        return 0;
    }
    mode = (unsigned char)buf[2] - '0';
    logp(ANDROID_LOG_INFO, "ssw default is %d!", mode);
    return mode & 0xff;
}

/*
 * Boot-time SIM set-up: read or create the 12-byte ccci_setting record, sync
 * the SIM switch mode with the kernel and update the slot configuration.
 * See SPEC.md, ccci_mdinit section 2.
 */
static void cal_boot_setting(void) {
    struct ccci_setting rec;
    struct ccci_setting kern;
    unsigned int slot_cfg[4];
    unsigned int type = 0, ssw, value;
    int fd, n, changed = 0;
    int slot1_default = 1, slot2_default = 1;
    struct stat stbuf;

    if (stat(CCCI_CFG_DIR, &stbuf) < 0) {
        logp(ANDROID_LOG_INFO, "No " CCCI_SETTINGS_DIR " dir.");
        if (mkdir(CCCI_CFG_DIR, 0700) < 0) logp(ANDROID_LOG_INFO, "mkdir for ccci_cfg failed.");
    }

    memset(&rec, 0xff, sizeof(rec));
    fd = open(CCCI_SETTING_FILE, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        logp(ANDROID_LOG_ERROR, "open setting file fail: %d", errno);
        logp(ANDROID_LOG_ERROR, "cal_boot_setting,ccci_setting_init failed,errno=%d.", errno);
    } else {
        n = (int)read(fd, &rec, sizeof(rec));
        if (n != (int)sizeof(rec)) {
            memset(&rec, 0xff, sizeof(rec));
            logp(ANDROID_LOG_INFO, "Using default setting");
        }
        close(fd);
    }

    memset(&kern, 0, sizeof(kern));
    if (ioctl(g_mon_fd, CCCI_IOC_GET_CFG_SETTING, &kern) < 0) {
        logp(ANDROID_LOG_ERROR, "cal_boot_setting,CCCI_IOC_GET_CFG_SETTING failed,errno=%d.",
             errno);
    } else {
        setting_dump("Kernel ccci_cfg", &kern);
    }

    if (g_evdo_dt_support) {
        /* EVDO_DT projects get the two slot defaults from project config. */
        slot1_default = prj_cfg_value(CCCI_PRJ_CFG_SLOT1, 1);
        slot2_default = prj_cfg_value(CCCI_PRJ_CFG_SLOT2, 1);
    }

    logp(ANDROID_LOG_INFO, "Begin to set sim mode!");
    ssw = (unsigned int)ssw_default_mode();
    type = 0;
    if (ioctl(g_mon_fd, CCCI_IOC_SIM_SWITCH_TYPE, &type) < 0)
        logp(ANDROID_LOG_ERROR, "ioctl SIM_SWITCH_TYPE failed, errno=%d", errno);

    value = ssw | (type << 16);
    if (rec.sim_mode == -1) {
        /* nothing stored yet: keep the switch position */
        logp(ANDROID_LOG_INFO, "Using ssw default(0x%x)!", value);
        rec.sim_mode = (int)value;
        changed = 1;
        if (ioctl(g_mon_fd, CCCI_IOC_STORE_SIM_MODE, &rec.sim_mode) < 0)
            logp(ANDROID_LOG_ERROR, "store sim mode failed, errno=%d", errno);
    } else if ((unsigned int)rec.sim_mode == value) {
        logp(ANDROID_LOG_INFO, "No need store mode(0x%x) to kernel!", value);
    } else {
        unsigned int old = (unsigned int)rec.sim_mode | (type << 16);
        unsigned int mode = old;

        if (ioctl(g_mon_fd, CCCI_IOC_SIM_SWITCH, &mode) < 0)
            logp(ANDROID_LOG_ERROR, "ioctl SIM_SWITCH failed, errno=%d", errno);
        rec.sim_mode = (int)value;
        changed = 1;
        logp(ANDROID_LOG_INFO, "storing mode(0x%x) to kernel!", old);
        if (ioctl(g_mon_fd, CCCI_IOC_STORE_SIM_MODE, &mode) < 0)
            logp(ANDROID_LOG_ERROR, "store sim mode failed, errno=%d", errno);
    }

    /* The slot words are only supplied on EVDO_DT projects. */
    if (g_evdo_dt_support) {
        char prop[32];

        if (rec.slot1_mode == -1) rec.slot1_mode = slot1_default;
        if (rec.slot2_mode == -1) rec.slot2_mode = slot2_default;
        snprintf(prop, sizeof(prop), "%d", rec.slot1_mode);
        __system_property_set(CCCI_PROP_TELEPHONY_MODE_SLOT1, prop);
        snprintf(prop, sizeof(prop), "%d", rec.slot2_mode);
        __system_property_set(CCCI_PROP_TELEPHONY_MODE_SLOT2, prop);
    }

    /*
     * CCCI_IOC_UPDATE_SIM_SLOT_CFG: word 0 is the changed flag, the slot
     * words only carry values on EVDO_DT projects (port_char.c:796-816).
     */
    slot_cfg[0] = (unsigned int)changed;
    slot_cfg[1] = (unsigned int)rec.sim_mode;
    slot_cfg[2] = g_evdo_dt_support ? (unsigned int)rec.slot1_mode : 0;
    slot_cfg[3] = g_evdo_dt_support ? (unsigned int)rec.slot2_mode : 0;
    if (ioctl(g_mon_fd, CCCI_IOC_UPDATE_SIM_SLOT_CFG, slot_cfg) < 0)
        logp(ANDROID_LOG_ERROR, "ioctl UPDATE_SIM_SLOT_CFG failed, errno=%d", errno);
    setting_dump("Update kernel ccci cfg", &rec);
}

/* CCCI_MD_MSG_CFG_UPDATE: copy the kernel setting back to the settings file. */
static void setting_update(void) {
    struct ccci_setting kern;
    int fd, n;

    memset(&kern, 0, sizeof(kern));
    if (ioctl(g_mon_fd, CCCI_IOC_GET_CFG_SETTING, &kern) < 0) {
        logp(ANDROID_LOG_ERROR, "ccci_setting_update,CCCI_IOC_GET_CFG_SETTING failed,errno=%d.",
             errno);
        return;
    }
    setting_dump("Kernel ccci_cfg", &kern);
    logp(ANDROID_LOG_INFO, "Setting write");
    fd = open(CCCI_SETTING_FILE, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        logp(ANDROID_LOG_ERROR, "Open setting file fail:%d", errno);
        return;
    }
    n = (int)write(fd, &kern, sizeof(kern));
    if (n != (int)sizeof(kern)) logp(ANDROID_LOG_ERROR, "Setting write fail:%d", errno);
    close(fd);
}

/* ------------------------------------------------------------ modem type */

/*
 * Read the four-byte MD type record from NVRAM; return -1 when it is absent
 * so the kernel keeps the type selected from the firmware it finds.
 */
static int nvram_md_type(void) {
    int fd = -1, size = 0, rec_size = 0, type = -1;
    int n;

    if (g_nvram_md_type_lid < 0) {
        logp(ANDROID_LOG_ERROR, "No md type nvram LID configured");
        return -1;
    }
    if (NVM_GetFileDesc(&fd, g_nvram_md_type_lid, &size, &rec_size, 0) < 0 || fd < 0) {
        logp(ANDROID_LOG_ERROR, "Fail to get md type nvram file descriptor");
        return -1;
    }
    if (size < (int)sizeof(int)) {
        logp(ANDROID_LOG_ERROR, "Fail to read md type nvram file");
        NVM_CloseFileDesc(fd);
        return -1;
    }
    n = (int)read(fd, &type, sizeof(type));
    NVM_CloseFileDesc(fd);
    if (n != (int)sizeof(type)) {
        logp(ANDROID_LOG_ERROR, "Fail to read md type nvram file");
        return -1;
    }
    logp(ANDROID_LOG_INFO, "get md%d type in nvram(%d)", g_md + 1, type);
    /* A fresh NVRAM holds 0; reloading it leaves the kernel without a modem image. */
    if (type < 1 || type > 16) {
        logp(ANDROID_LOG_ERROR, "md type %d in nvram is not a modem type, keeping the kernel's", type);
        return -1;
    }
    return type;
}

/* ------------------------------------------------------------- time sync */

/* The last time the modem was told the time, four bytes in the timezone file. */
static int load_timezone(int* tz) {
    int fd, n;

    logp(ANDROID_LOG_INFO, "load_timezone++");
    fd = open(CCCI_TIMEZONE_FILE, O_RDONLY);
    if (fd < 0) {
        logp(ANDROID_LOG_ERROR, "Open time zone setting fail(R):%d(%d)", fd, errno);
        return -1;
    }
    n = (int)read(fd, tz, sizeof(*tz));
    if (n != (int)sizeof(*tz)) {
        logp(ANDROID_LOG_ERROR, "Read time zone setting fail(R):%d(%d)", n, errno);
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static void save_timezone(int tz) {
    int fd, n;

    logp(ANDROID_LOG_INFO, "save_timezone++");
    fd = open(CCCI_TIMEZONE_FILE, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        logp(ANDROID_LOG_ERROR, "Open time zone setting fail:%d(%d)", fd, errno);
        return;
    }
    n = (int)write(fd, &tz, sizeof(tz));
    if (n != (int)sizeof(tz))
        logp(ANDROID_LOG_ERROR, "Write time zone setting fail:%d(%d)", n, errno);
    close(fd);
}

static int g_ipc_fd = -1;
static pthread_mutex_t g_time_lock = PTHREAD_MUTEX_INITIALIZER;

/*
 * Time-sync thread: block in CCCI_IPC_WAIT_TIME_UPDATE and answer with
 * CCCI_IPC_UPDATE_TIME carrying the time as the argument (port_ipc.c:164-183).
 */
static void* time_update_thread(void* arg) {
    int tz = (int)(long)arg;

    logp(ANDROID_LOG_INFO, "Umonitor_time_update_thread begin to run");
    for (;;) {
        struct timeval tv;
        int ret;

        pthread_mutex_lock(&g_time_lock);
        ret = ioctl(g_ipc_fd, CCCI_IPC_WAIT_TIME_UPDATE, 0);
        if (ret == 0) {
            gettimeofday(&tv, NULL);
            if (tz != (int)tv.tv_sec) {
                tz = (int)tv.tv_sec;
                save_timezone(tz);
            }
            if (ioctl(g_ipc_fd, CCCI_IPC_UPDATE_TIME, (void*)(long)tz) < 0)
                logp(ANDROID_LOG_ERROR, "Update time to md by ipc port fail(%d)", errno);
        } else if (errno != EINTR) {
            logp(ANDROID_LOG_ERROR, "Update time to md by ipc port fail(%d)", errno);
        }
        pthread_mutex_unlock(&g_time_lock);
    }
    return NULL;
}

/*
 * Open the IPC time port, send the initial time zone and start the update
 * thread.  See SPEC.md, ccci_mdinit section 2.
 *
 * The value sent here ends up in the modem's boot-time record as its time zone
 * (port_ipc.c:180-182, modem_cldma.c:3178), so it must not be a time.  When no
 * stored value exists the stock blob passes an uninitialised stack word
 * (0x9f9c: gettimeofday with its arguments swapped) which was 0 on the phone;
 * we send 0 on purpose instead of pretending the epoch is a time zone.
 */
static void time_srv_init(void) {
    pthread_t th;
    int tz = 0;

    logp(ANDROID_LOG_INFO, "time_srv_init++");
    g_ipc_fd = open(IPC_TIME_DEV, O_RDWR);
    if (g_ipc_fd < 0) {
        logp(ANDROID_LOG_ERROR, "Open ipc port %d fail", 2);
        return;
    }
    if (load_timezone(&tz) < 0) tz = 0;
    if (ioctl(g_ipc_fd, CCCI_IPC_UPDATE_TIMEZONE, (void*)(long)tz) < 0)
        logp(ANDROID_LOG_ERROR, "Set default tz by ipc port fail(%d)", errno);
    if (pthread_create(&th, NULL, time_update_thread, (void*)(long)tz) == 0) pthread_detach(th);
}

/* Start/stop one init service through ctl.* and poll init.svc.<name>. */
static void service_cmd(const char* cmd, const char* name, const char* prop, const char* want,
                        int wait_msec) {
    char value[96];
    int n = prop_get(prop, value, NULL);

    /* Always write the ctl command; only the wait for the state is conditional. */
    logp(ANDROID_LOG_INFO, "%s %s, current state:%s", cmd, prop, n > 0 ? value : "(none)");
    __system_property_set(cmd, name);
    if (n > 0 && !strcmp(value, want)) return;
    wait_for_property(prop, want, wait_msec);
}

static void start_service(const char* name, int wait_msec) {
    char prop[64];

    snprintf(prop, sizeof(prop), CCCI_PROP_INIT_SVC_FMT, name);
    service_cmd(CCCI_PROP_CTL_START, name, prop, "running", wait_msec);
}

static void stop_service(const char* name, int wait_msec) {
    char prop[64];

    snprintf(prop, sizeof(prop), CCCI_PROP_INIT_SVC_FMT, name);
    service_cmd(CCCI_PROP_CTL_STOP, name, prop, "stopped", wait_msec);
}

/*
 * Stop the four upper-layer services: poll debug.md.reset for at most
 * 6 x 50 ms when it stays "0", then stop emdlogger1 and release the wake lock.
 */
static void stop_up_layers4(void) {
    char buf[16];
    int i;

    logp(ANDROID_LOG_INFO, "stop all up layer service");
    stop_service(CCCI_SERVICE_RIL_DAEMON_MTK, 300);
    stop_service(CCCI_SERVICE_CCCI_FSD, 0);
    stop_service(CCCI_SERVICE_GSM0710MUXD, 0);
    if (prop_get(CCCI_PROP_DEBUG_MD_RESET, buf, "0") > 0 && !strcmp(buf, "0")) {
        for (i = 0; i < 6; i++) {
            prop_get(CCCI_PROP_DEBUG_MD_RESET, buf, "0");
            if (strcmp(buf, "0")) break;
            usleep(50 * 1000);
        }
    }
    /* With modem logging off nothing was ever started, so there is nothing
     * to stop and no 2 s wait for a log flush the modem reset would need. */
    if (g_mdlog_enable) stop_service(CCCI_SERVICE_EMDLOGGER1, 2000);
    g_mdlogger_started = 0;
    release_wake_lock(CCCI_SERVICE_CCCI_FSD);
}

static void stop_up_layers3(void) {
    if (g_mdlogger_started) {
        stop_up_layers4();
        return;
    }
    logp(ANDROID_LOG_INFO, "stop all up layer service");
    stop_service(CCCI_SERVICE_RIL_DAEMON_MTK, 300);
    stop_service(CCCI_SERVICE_CCCI_FSD, 0);
    stop_service(CCCI_SERVICE_GSM0710MUXD, 0);
    release_wake_lock(CCCI_SERVICE_CCCI_FSD);
}

static void stop_fsd_only(void) {
    stop_service(CCCI_SERVICE_CCCI_FSD, 0);
    if (g_mdlogger_started) {
        stop_service(CCCI_SERVICE_EMDLOGGER1, 2000);
        g_mdlogger_started = 0;
    }
    release_wake_lock(CCCI_SERVICE_CCCI_FSD);
}

/* Start the upper-layer services in the order init expects. */
static void start_up_layers(void) {
    logp(ANDROID_LOG_INFO, "start all ccci up layer services");
    if (!g_mdlogger_started) {
        if (g_mdlog_enable) {
            logp(ANDROID_LOG_INFO, "start mdlogger");
            start_service(CCCI_SERVICE_EMDLOGGER1, 0);
        } else {
            logp(ANDROID_LOG_INFO, "mdlog off (" CCCI_PROP_MDLOG_ENABLE "), not starting mdlogger");
        }
    }
    logp(ANDROID_LOG_INFO, "Current muxd: %s, rild:%s", CCCI_SERVICE_GSM0710MUXD,
         CCCI_SERVICE_RIL_DAEMON_MTK);
    start_service(CCCI_SERVICE_GSM0710MUXD, 2000);
}

/*
 * Boot-stage timing: BOOT_UP records the start time and BOOT_READY publishes
 * starttime = "<seconds>s <ctime>" with ctime()'s trailing newline.
 */
#define STARTTIME_LEN 0x5c

static void record_bootup_time(void) {
    time(&g_bootup_time);
}

static void publish_starttime(void) {
    char key[40], value[STARTTIME_LEN];
    time_t now;

    time(&now);
    snprintf(key, sizeof(key), CCCI_PROP_MD_STARTTIME_FMT, g_md + 1);
    snprintf(value, sizeof(value), "%lds %s", (long)(now - g_bootup_time), ctime(&now));
    logp(ANDROID_LOG_INFO, "set %s", key);
    __system_property_set(key, value);
}

/* BOOT_UP: record the time, publish bootup and send runtime data, retrying once. */
static void boot_up(void) {
    record_bootup_time();
    set_status(ST_BOOTUP);
    logp(ANDROID_LOG_INFO, "modem boot up, set runtime data");
    if (ccci_ioctl(CCCI_IOC_SEND_RUN_TIME_DATA, NULL) == 0) return;
    logp(ANDROID_LOG_ERROR, "Set runtime data fail, try again after 1s ");
    sleep(1);
    ccci_ioctl(CCCI_IOC_SEND_RUN_TIME_DATA, NULL);
}

/*
 * Notify rild of an MD exception only when persist.ril.ee.delay is positive;
 * the sleep happens after the signal ioctl.
 */
static void notify_rild(void) {
    char key[24], value[32], delay[16];
    unsigned int sig;
    int pid, seconds;

    if (prop_get(CCCI_PROP_RIL_EE_DELAY, delay, CCCI_RIL_EE_DELAY_DEFAULT) <= 0 ||
        !strcmp(delay, CCCI_RIL_EE_DELAY_DEFAULT)) {
        logp(ANDROID_LOG_INFO, "Do not notify rild about MD EE");
        return;
    }
    seconds = atoi(delay);
    logp(ANDROID_LOG_INFO, "Wait rild %ds to aware MD EE", seconds);
    if (seconds <= 0) return;

    snprintf(key, sizeof(key), CCCI_PROP_RIL_PID_FMT, g_md + 1);
    if (prop_get(key, value, NULL) <= 0) {
        logp(ANDROID_LOG_ERROR, "get rild_pid property failed. rild_pid_key=%s", key);
        return;
    }
    pid = atoi(value);
    if (pid <= 0) return;
    sig = ((unsigned int)SIGUSR2 << 16) | (unsigned int)(pid & 0xFFFF);
    logp(ANDROID_LOG_INFO, "send SIGUSR2 to ril %d/%d", pid, SIGUSR2);
    ccci_ioctl(CCCI_IOC_SEND_SIGNAL_TO_USER, &sig);
    sleep(seconds);
}

/*
 * EXCEPTION in ready sets the EE flag and notifies rild; in early states it
 * starts emdlogger1 when modem logging is enabled; other states ignore it.
 * Nothing else in the exception handling depends on emdlogger1: the ready-
 * state branch never touches it, and the early branch only starts it to
 * capture the modem log, which is exactly what the mdlog property turns off.
 */
static void exception(void) {
    logp(ANDROID_LOG_ERROR, "CCCI_MD_MSG_EXCEPTION");
    if (g_status == ST_READY) {
        g_ee_reported = 1;
        notify_rild();
    } else if (g_status == ST_BOOTUP || g_status == ST_RESET || g_status == ST_INIT_DONE) {
        if (g_mdlog_enable) {
            logp(ANDROID_LOG_INFO, "start mdlogger when MD exception early happens at %s",
                 g_status == ST_BOOTUP ? "boot_up_state"
                                       : g_status == ST_RESET ? "reset_state" : "init_done_state");
            g_mdlogger_started = 1;
            start_service(CCCI_SERVICE_EMDLOGGER1, 2000);
        } else {
            logp(ANDROID_LOG_INFO, "mdlog off (" CCCI_PROP_MDLOG_ENABLE
                                   "), not starting mdlogger on early exception");
        }
    }
}

/*
 * Read boot_mode (mt_boot_common.c:126-128) and return whether the phone
 * booted into META mode (first byte '1').
 */
static int boot_mode_meta(void) {
    char b[3];
    int fd, n;

    fd = open(BOOT_MODE_NODE, O_RDONLY);
    if (fd < 0) {
        logp(ANDROID_LOG_INFO, "fail to open %s: %d", BOOT_MODE_NODE, errno);
        perror(BOOT_MODE_NODE);
        return 0;
    }
    n = (int)read(fd, b, sizeof(b));
    close(fd);
    if (n <= 0) {
        logp(ANDROID_LOG_INFO, "fail to read %s", BOOT_MODE_NODE);
        perror(BOOT_MODE_NODE);
        return 0;
    }
    return b[0] == CCCI_BOOT_MODE_META_CHAR;
}

/*
 * Look up the SBP record by path and log the result.  The record layout is
 * unknown, so it is not pushed; the kernel supplies the default
 * (port_char.c:840-874).  See SPEC.md, ccci_mdinit section 7.
 */
static void sbp_code(void) {
    int meta = boot_mode_meta();
    int lid = -1;

    if (g_nvram_sbp_path[0]) lid = NVM_GetLIDByName(g_nvram_sbp_path);
    logp(ANDROID_LOG_INFO, "Store sbp file start... metamode:%d,md_sbp_lid:%d", meta, lid);
    if (lid < 0) {
        logp(ANDROID_LOG_ERROR, "Error!! get sbp lid fail!!!%d", lid);
        return;
    }
    logp(ANDROID_LOG_INFO, "Store sbp file End.");
}

static void ready(void) {
    if (g_status == ST_BOOTUP) {
        logp(ANDROID_LOG_INFO, "modem ready");
        /* Publish starttime before the status and the upper layers. */
        publish_starttime();
        set_status(ST_READY);
        if (g_ee_reported) {
            logp(ANDROID_LOG_INFO, "set " CCCI_PROP_MUX_REPORT_CASE " 2");
            __system_property_set(CCCI_PROP_MUX_REPORT_CASE, CCCI_MUX_REPORT_CASE_RESET);
            g_ee_reported = 0;
        }
        if (!boot_mode_meta())
            start_up_layers();
        else
            logp(ANDROID_LOG_INFO, "skip start up layer in meta mode");
    } else {
        /* BOOT_READY in any other state only updates the starttime. */
        publish_starttime();
    }
}

static void start_md_sequence(int report_active, int skip_delay) {
    char v[16];

    set_status(ST_RESET);
    if (report_active) {
        unsigned int type = 0;

        if (ioctl(g_mon_fd, CCCI_IOC_GET_MD_TYPE, &type) == 0) {
            snprintf(v, sizeof(v), "%u", type);
            __system_property_set(CCCI_PROP_RIL_ACTIVE_MD, v);
        } else {
            logp(ANDROID_LOG_ERROR, "[Active MD]get md type fail: %d(%d)", -1, errno);
        }
    }
    start_service(CCCI_SERVICE_CCCI_FSD, 2000);
    if (!skip_delay) sleep(1);
    logp(ANDROID_LOG_INFO, "Begin to start md");
    mdlog_boot_data();
    while (ccci_ioctl(CCCI_IOC_DO_START_MD, NULL) != 0) {
        logp(ANDROID_LOG_ERROR, "Triggert modem reset ioctl fail, try again after 1s");
        sleep(1);
    }
}

/* Poll ril.getccci.response up to five times, 100 ms apart. */
static void wait_rild_response(void) {
    char buf[16];
    int i;

    for (i = 0; i < 5; i++) {
        if (prop_get(CCCI_PROP_RIL_GETCCCI_RESPONSE, buf, NULL) > 0) return;
        if (i + 1 < 5) usleep(100 * 1000);
    }
}

/*
 * Handle the optional reset-wait property: "none" waits nothing, 1..9 sleeps
 * that many seconds, anything else logs the invalid value.
 */
static void reset_wait_property(void) {
    char buf[16];
    int seconds;

    if (prop_get(CCCI_PROP_MEDITEK_DEBUG_MD_RESET_WAIT, buf, CCCI_RIL_EE_DELAY_DEFAULT) <= 0)
        return;
    if (!strcmp(buf, CCCI_RIL_EE_DELAY_DEFAULT)) return;
    seconds = atoi(buf);
    logp(ANDROID_LOG_INFO, "Wait modem %ds to reset md", seconds);
    if (seconds >= 1 && seconds <= 9)
        sleep((unsigned int)seconds);
    else
        logp(ANDROID_LOG_INFO, "Wait modem time invalid:%s", buf);
}

static void monitor_loop(void) {
    struct ccci_header hdr;
    unsigned int read_fail = 0;
    int n;

    for (;;) {
        n = (int)read(g_mon_fd, &hdr, sizeof(hdr));
        if (n != (int)sizeof(hdr)) {
            if (n < 0 && errno == EINTR) continue;
            /* Pause between failed reads and give up after MON_READ_LIMIT. */
            read_fail++;
            logp(ANDROID_LOG_ERROR, "read fail ret=%d errno=%d (%u/%d)", n, errno, read_fail,
                 MON_READ_LIMIT);
            if (read_fail >= MON_READ_LIMIT) {
                logp(ANDROID_LOG_ERROR, "monitor read failed %u times, giving up", read_fail);
                exit(1);
            }
            usleep(MON_READ_PAUSE_MS * 1000);
            continue;
        }
        read_fail = 0;
        if (hdr.data[0] != CCCI_MAGIC_NUM || hdr.chan_seq != CCCI_MONITOR_CH_ID) {
            logp(ANDROID_LOG_ERROR, "[Error]Invalid pattern, data[0]:%08x channel:%08x",
                 hdr.data[0], hdr.chan_seq);
            continue;
        }
        switch (hdr.data[1]) {
            case CCCI_MD_MSG_SEND_BATTERY_INFO:
                if (ccci_ioctl(CCCI_IOC_SEND_BATTERY_INFO, NULL) == 0)
                    logp(ANDROID_LOG_INFO, "send md battery info OK");
                break;
            case CCCI_MD_MSG_NOTIFY:
                logp(ANDROID_LOG_INFO, "Get notify case: %d", hdr.reserved);
                break;
            case CCCI_MD_MSG_CFG_UPDATE:
                logp(ANDROID_LOG_INFO, "CFG UPDATE: 0x%x", hdr.reserved);
                setting_update();
                break;
            case CCCI_MD_MSG_BOOT_UP:
                if (g_status == ST_INIT_DONE || g_status == ST_RESET) {
                    boot_up();
                } else {
                    record_bootup_time();
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            case CCCI_MD_MSG_BOOT_READY:
                ready();
                break;
            case CCCI_MD_MSG_EXCEPTION:
                exception();
                break;
            case CCCI_MD_MSG_RESET:
                switch (g_status) {
                    case ST_READY:
                        logp(ANDROID_LOG_INFO, "reset modem at boot ready state");
                        set_status(ST_WAIT_RESET);
                        if (!boot_mode_meta()) {
                            reset_wait_property();
                            if (ioctl(g_mon_fd, CCCI_IOC_DO_STOP_MD, 0) < 0)
                                logp(ANDROID_LOG_ERROR, "Stop md fail");
                            stop_up_layers4();
                        }
                        break;
                    case ST_BOOTUP:
                        logp(ANDROID_LOG_INFO, "reset modem at boot up state");
                        set_status(ST_WAIT_RESET);
                        if (!boot_mode_meta()) {
                            reset_wait_property();
                            if (ioctl(g_mon_fd, CCCI_IOC_DO_STOP_MD, 0) < 0)
                                logp(ANDROID_LOG_ERROR, "Stop md fail");
                            stop_fsd_only();
                        }
                        break;
                    case ST_STOP:
                        start_md_sequence(0, 0);
                        break;
                    default:
                        logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                        break;
                }
                break;
            case CCCI_MD_MSG_RESET_RETRY:
                if (g_status == ST_RESET || g_status == ST_INIT_DONE) {
                    set_status(ST_WAIT_RESET);
                    if (!boot_mode_meta()) stop_up_layers3();
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            case CCCI_MD_MSG_READY_TO_RESET:
                if (g_status == ST_WAIT_RESET) {
                    logp(ANDROID_LOG_INFO, "All up layer ready, begin to reset");
                    start_md_sequence(1, 1);
                } else if (g_status == ST_WAIT_STOP) {
                    logp(ANDROID_LOG_INFO, "All up layer ready, the stop is complete");
                    set_status(ST_STOP);
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            case CCCI_MD_MSG_STOP_MD_REQUEST:
                switch (g_status) {
                    case ST_READY:
                        logp(ANDROID_LOG_INFO, "stop modem at boot ready state");
                        set_status(ST_WAIT_STOP);
                        if (!boot_mode_meta()) stop_up_layers4();
                        break;
                    case ST_BOOTUP:
                        logp(ANDROID_LOG_INFO, "stop modem at boot up state");
                        set_status(ST_WAIT_STOP);
                        if (!boot_mode_meta()) stop_up_layers3();
                        break;
                    case ST_RESET:
                        set_status(ST_WAIT_STOP);
                        if (!boot_mode_meta()) stop_up_layers3();
                        break;
                    case ST_INIT_DONE:
                        set_status(ST_WAIT_STOP);
                        if (!boot_mode_meta()) stop_up_layers3();
                        break;
                    case ST_WAIT_RESET:
                        set_status(ST_STOP);
                        break;
                    default:
                        logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                        break;
                }
                break;
            case CCCI_MD_MSG_START_MD_REQUEST:
                if (g_status == ST_STOP) {
                    logp(ANDROID_LOG_INFO, "start modem at stop state");
                    start_md_sequence(0, 0);
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            case CCCI_MD_MSG_BOOT_TIMEOUT:
                if (g_status == ST_BOOTUP) {
                    set_status(ST_WAIT_RESET);
                    if (!boot_mode_meta()) stop_up_layers3();
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore time out message");
                }
                break;
            case CCCI_MD_MSG_ENTER_FLIGHT_MODE:
                if (g_status == ST_READY) {
                    set_status(ST_FLIGHT);
                    stop_fsd_only();
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            case CCCI_MD_MSG_LEAVE_FLIGHT_MODE:
                if (g_status == ST_FLIGHT) {
                    set_status(ST_WAIT_RESET);
                    wait_rild_response();
                    stop_up_layers4();
                } else {
                    logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                }
                break;
            default:
                logp(ANDROID_LOG_INFO, "Ignore msg:%08x", hdr.data[1]);
                break;
        }
    }
}

int main(int argc, char** argv) {
    unsigned int md_state = 0;
    unsigned int img_list[CCCI_MAX_IMG_NUM];
    unsigned int img_found = 0;
    char value[96];

    g_md = 0;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '2' && argv[1][1] == 0)
            g_md = argv[1][0] - '0';
        else
            logp(ANDROID_LOG_ERROR, "[Error]Invalid md sys id(%d)!", atoi(argv[1]));
    } else {
        logp(ANDROID_LOG_INFO, "[Warning]wrong parameter, so use original version!");
    }
    if (g_md >= MD_DEV_MAX) g_md = 0;
    config_load();
    snprintf(g_tag, sizeof(g_tag), "ccci_mdinit(%d)", g_md + 1);
    logp(ANDROID_LOG_INFO, "md_init ver:1.20");

    set_status(ST_INIT);

    /* Read the feature flags from the kernel kcfg file. */
    g_evdo_dt_support = kcfg_value(CCCI_KCFG_KEY_EVDO_DT, 0);
    logp(ANDROID_LOG_INFO, "[ft_evdo_dt_support]:%d", g_evdo_dt_support);
    (void)kcfg_value(CCCI_KCFG_KEY_LTE_DC, 0);

    logp(ANDROID_LOG_INFO, "ccci port version:%d", port_version());

    wait_for_property(CCCI_PROP_RO_CRYPTO_STATE, NULL, 5000);
    prop_get(CCCI_PROP_RO_CRYPTO_STATE, value, "");
    logp(ANDROID_LOG_INFO, CCCI_PROP_RO_CRYPTO_STATE "=%s", value);
    if (!strcmp(value, CCCI_CRYPTO_STATE_ENCRYPTED)) {
        logp(ANDROID_LOG_INFO, "waiting " CCCI_PROP_VOLD_DECRYPT "=" CCCI_VOLD_DECRYPT_FRAMEWORK);
        wait_for_property(CCCI_PROP_VOLD_DECRYPT, CCCI_VOLD_DECRYPT_FRAMEWORK, 10000);
    } else {
        logp(ANDROID_LOG_INFO, "unencrypted!!");
    }
    if (!wait_for_property(CCCI_PROP_SERVICE_NVRAM_INIT, CCCI_SERVICE_NVRAM_READY, 30000)) {
        logp(ANDROID_LOG_ERROR, "Get nvram restore ready fail! Warning for nvram!");
        aee_system_exception(g_tag, "external.ccci_mdinit", 1,
                             "Nvram restore is not completed and blocked md to boot!");
    }

    set_status(ST_INIT_DONE);

    g_mon_fd = open_monitor();
    if (g_mon_fd < 0) {
        logp(ANDROID_LOG_ERROR, "open %s fail: %d", md_monitor_dev[g_md], errno);
        perror(md_monitor_dev[g_md]);
        /* the stock blob returns -1 from this path, with no ioctl */
        return 255;
    }

    probe_md_images(img_list, &img_found);
    logp(ANDROID_LOG_INFO, "md_img_exist %u %u %u %u", img_list[0], img_list[1], img_list[2],
         img_list[3]);
    if (ioctl(g_mon_fd, CCCI_IOC_SET_MD_IMG_EXIST, img_list) < 0)
        logp(ANDROID_LOG_ERROR, "ioctl SET_MD_IMG_EXIST failed, errno=%d", errno);

    /* Boot order: md type, SBP lookup, SIM settings, time port, mdlog, boot node. */
    logp(ANDROID_LOG_INFO, "Begin to set md type!");
    if (!boot_mode_meta()) {
        int md_type = nvram_md_type();

        if (md_type != -1) {
            logp(ANDROID_LOG_INFO, "storing md%d type(%d) to kernel!", g_md, md_type);
            if (ioctl(g_mon_fd, CCCI_IOC_RELOAD_MD_TYPE, &md_type) < 0)
                logp(ANDROID_LOG_ERROR, "reload md type failed, errno=%d", errno);
        } else {
            logp(ANDROID_LOG_ERROR, "Error: Fail to get modem type from nvram!");
        }
    }
    logp(ANDROID_LOG_INFO, "Current muxd: %s, rild:%s", CCCI_SERVICE_GSM0710MUXD,
         CCCI_SERVICE_RIL_DAEMON_MTK);
    sbp_code();

    cal_boot_setting();

    /* Start the time-sync port before sending the mdlog boot data. */
    time_srv_init();
    mdlog_boot_data();

    boot_modem();

    if (ccci_ioctl(CCCI_IOC_GET_MD_INFO, &md_state) < 0) md_state = 0;
    if (md_state == 0)
        logp(ANDROID_LOG_INFO, "MD version is not ready now");
    else
        logp(ANDROID_LOG_INFO, "md%d version in kernel(0x%x)", g_md + 1, md_state);

    monitor_loop();
    return 0;
}
