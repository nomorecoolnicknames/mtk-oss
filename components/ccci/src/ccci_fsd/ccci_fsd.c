// SPDX-License-Identifier: Apache-2.0
/*
 * ccci_fsd - serve the modem's file-system requests over the CCCI FS port.
 *
 * The modem sends file requests on /dev/ccci_fs and this daemon performs them
 * inside the NVRAM partition trees.  See SPEC.md, "ccci_fsd" and "PROTOCOL".
 */
#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/system_properties.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <ccci_abi.h>
#include <ccci_defaults.h>
#include <ccci_framework.h>
#include <ccci_ports.h>
#include <ccci_sysfs.h>
#include <mtkoss_config.h>

#define FS_FRAME_READ (CCCI_MTU + 4)
#define FS_FRAME_MAX CCCI_MTU
#define FS_HDR sizeof(struct ccci_header)
#define FS_OP_AT FS_HDR          /* the op word, repeated in every frame */
#define FS_PAYLOAD (FS_HDR + 4)  /* first payload byte of a frame */
#define FS_BODY_MAX 16432        /* largest reassembled body, PROTOCOL.md */
#define FS_PATH_MAX 512
#define FS_HANDLES 160

#define FS_MORE 0x80000000u
#define FS_OP_FLAG 0xffff0000u /* the reply carries this in the op */

/* Protocol return codes (not -errno); see SPEC.md, ccci_fsd section 4. */
#define FS_OK 0
#define FS_ERR_NOT_FOUND (-9)       /* ENOENT on any path argument */
#define FS_ERR_INVALID_HANDLE (-10) /* handle not open */
#define FS_ERR_FAIL (-18)           /* operation refused, file not writable */
#define FS_ERR_INVALID_DRIVE (-19)  /* drive letter not Z:, X: or Y: */
#define FS_ERR_INVALID_PATH (-16)   /* path contains ".." */
#define FS_ERR_NOT_IMPL (-2)
#define FS_ERR_NO_STATFS (-4) /* get-cluster-size always answers this */
#define FS_ERR_OTP (-12)      /* /dev/otp cannot be opened */

enum fs_op {
    FS_OP_OPEN = 0x1001,
    FS_OP_SEEK = 0x1002,
    FS_OP_READ = 0x1003,
    FS_OP_WRITE = 0x1004,
    FS_OP_CLOSE = 0x1005,
    FS_OP_CLOSE_ALL = 0x1006,
    FS_OP_CREATE_DIR = 0x1007,
    FS_OP_REMOVE_DIR = 0x1008,
    FS_OP_GET_FILE_SIZE = 0x1009,
    FS_OP_GET_FOLDER_SIZE = 0x100a,
    FS_OP_RENAME = 0x100b,
    FS_OP_MOVE = 0x100c,
    FS_OP_COUNT = 0x100d,
    FS_OP_GET_DISK_INFO = 0x100e,
    FS_OP_DELETE = 0x100f,
    FS_OP_GET_ATTRIBUTES = 0x1010,
    FS_OP_OPEN_OUT = 0x1011,
    FS_OP_FIND_FIRST = 0x1012,
    FS_OP_FIND_NEXT = 0x1013,
    FS_OP_FIND_CLOSE = 0x1014,
    FS_OP_NOP_15 = 0x1015,
    FS_OP_CONST_ONE = 0x1016,
    FS_OP_CLOSE_ALL_QUIET = 0x1017,
    FS_OP_XDELETE = 0x1018,
    FS_OP_NOP_19 = 0x1019,
    FS_OP_GET_DRIVE = 0x101a,
    FS_OP_GET_CLUSTER_SIZE = 0x101b,
    FS_OP_NOP_1C = 0x101c,
    FS_OP_OTP_1D = 0x101d,
    FS_OP_OTP_WRITE = 0x101e,
    FS_OP_OTP_QUERY = 0x101f,
    FS_OP_OTP_LOCK = 0x1020,
    FS_OP_RESTORE = 0x1021,
    FS_OP_ITEM = 0x1022,
};

static const char* const fs_op_name[] = {
        [0x1001] = "open",
        [0x1002] = "seek",
        [0x1003] = "read",
        [0x1004] = "write",
        [0x1005] = "close",
        [0x1006] = "close-all",
        [0x1007] = "create-dir",
        [0x1008] = "remove-dir",
        [0x1009] = "get-file-size",
        [0x100a] = "get-folder-size",
        [0x100b] = "rename",
        [0x100c] = "move",
        [0x100d] = "count",
        [0x100e] = "get-disk-info",
        [0x100f] = "delete",
        [0x1010] = "get-attributes",
        [0x1011] = "open-out",
        [0x1012] = "find-first",
        [0x1013] = "find-next",
        [0x1014] = "find-close",
        [0x1015] = "nop-15",
        [0x1016] = "const-one",
        [0x1017] = "close-all-quiet",
        [0x1018] = "xdelete",
        [0x1019] = "nop-19",
        [0x101a] = "get-drive",
        [0x101b] = "get-cluster-size",
        [0x101c] = "nop-1c",
        [0x101d] = "otp-1d",
        [0x101e] = "otp-write",
        [0x101f] = "otp-query",
        [0x1020] = "otp-lock",
        [0x1021] = "restore",
        [0x1022] = "item",
};

struct fs_handle {
    bool used;
    bool dir;
    bool sync; /* opened with create or truncate: the blob flushes it on close */
    int fd;
    DIR* dp;
    char path[FS_PATH_MAX];
    char pattern[64];
    /* the last find record handed out, repeated when the directory ends */
    uint8_t last_record[52];
};

#define FS_MAX_PARTITIONS 8
#define FS_MAX_SUFFIXES 8
#define FS_MAX_STARTUP_DIRS 8
#define FS_CONFIG_MAX 2048

struct fs_partition {
    char drive[8];
    char root[PATH_MAX];
};

static struct fs_partition fs_partitions[FS_MAX_PARTITIONS];
static size_t fs_partition_count;
static char md_suffixes[FS_MAX_SUFFIXES][8];
static size_t md_suffix_count;
static char startup_dirs[FS_MAX_STARTUP_DIRS][PATH_MAX];
static size_t startup_dir_count;
static char conf_dsp_fallback[PATH_MAX];

static void config_load(void) {
    char buf[FS_CONFIG_MAX];
    const char* value;
    struct mtkoss_config* cfg = mtkoss_config_load("ccci");
    char* save;
    char* word;

    /* Partitions: "drive=root" words, in archive order. */
    value = mtkoss_config_str(cfg, "fsd_partitions", CCCI_DEFAULT_FSD_PARTITIONS);
    snprintf(buf, sizeof(buf), "%s", value);
    save = NULL;
    for (word = strtok_r(buf, " \t", &save); word && fs_partition_count < FS_MAX_PARTITIONS;
         word = strtok_r(NULL, " \t", &save)) {
        char* eq = strchr(word, '=');
        if (!eq || eq == word || !eq[1]) continue;
        *eq = '\0';
        if (strlen(word) >= sizeof(fs_partitions[fs_partition_count].drive)) continue;
        snprintf(fs_partitions[fs_partition_count].drive,
                 sizeof(fs_partitions[fs_partition_count].drive), "%s", word);
        snprintf(fs_partitions[fs_partition_count].root,
                 sizeof(fs_partitions[fs_partition_count].root), "%s", eq + 1);
        fs_partition_count++;
    }

    /* MD suffix list: '-' means no suffix for that modem index. */
    value = mtkoss_config_str(cfg, "fsd_md_suffixes", CCCI_DEFAULT_FSD_MD_SUFFIXES);
    snprintf(buf, sizeof(buf), "%s", value);
    save = NULL;
    for (word = strtok_r(buf, " \t", &save); word && md_suffix_count < FS_MAX_SUFFIXES;
         word = strtok_r(NULL, " \t", &save)) {
        snprintf(md_suffixes[md_suffix_count], sizeof(md_suffixes[md_suffix_count]), "%s",
                 strcmp(word, "-") == 0 ? "" : word);
        md_suffix_count++;
    }

    value = mtkoss_config_str(cfg, "fsd_dsp_fallback", CCCI_DEFAULT_FSD_DSP_FALLBACK);
    snprintf(conf_dsp_fallback, sizeof(conf_dsp_fallback), "%s", value);

    value = mtkoss_config_str(cfg, "fsd_startup_dirs", CCCI_DEFAULT_FSD_STARTUP_DIRS);
    snprintf(buf, sizeof(buf), "%s", value);
    save = NULL;
    for (word = strtok_r(buf, " \t", &save); word && startup_dir_count < FS_MAX_STARTUP_DIRS;
         word = strtok_r(NULL, " \t", &save)) {
        snprintf(startup_dirs[startup_dir_count], sizeof(startup_dirs[startup_dir_count]), "%s",
                 word);
        startup_dir_count++;
    }
    mtkoss_config_free(cfg);
}

static const char* conf_dev = CCCI_DEV_FS;
static char conf_roots[FS_MAX_PARTITIONS][PATH_MAX];
static char conf_status_prop[32];
static bool conf_verbose;
static int conf_md;

static struct fs_handle handles[FS_HANDLES];

static volatile sig_atomic_t stop_requested;

static void log_msg(const char* fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

#define trace(...)                              \
    do {                                        \
        if (conf_verbose) log_msg(__VA_ARGS__); \
    } while (0)

static uint32_t get_le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t get_le16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static void put_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put_le16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* ---- the device and the wake lock ---- */

static void wake_lock(const char* name) {
    int fd = open(CCCI_SYSFS_WAKE_LOCK, O_WRONLY | O_CLOEXEC);

    if (fd >= 0) {
        if (write(fd, name, strlen(name)) < 0) trace("fsd: wake_lock write failed\n");
        close(fd);
    }
}

static void wake_unlock(const char* name) {
    int fd = open(CCCI_SYSFS_WAKE_UNLOCK, O_WRONLY | O_CLOEXEC);

    if (fd >= 0) {
        if (write(fd, name, strlen(name)) < 0) trace("fsd: wake_unlock write failed\n");
        close(fd);
    }
}

/* ---- properties ---- */

/* Current value of mtk.md<N>.status, or false when it has none. */
static bool md_status(char* value, size_t len) {
    char v[PROP_VALUE_MAX];

    if (__system_property_get(conf_status_prop, v) <= 0) return false;
    snprintf(value, len, "%s", v);
    return true;
}

/*
 * Wait until the monitor daemon has moved the modem status off "init".
 *
 * The stock daemon polls for that and nothing else (FUN_00001334..0x1388:
 * property_get, then strcmp with "init", 100 ms between tries).  It must not
 * wait for "ready": mtk.md<N>.status only becomes "ready" after the modem's
 * boot handshake, and the modem's boot needs this daemon to answer its file
 * requests, so waiting for "ready" here deadlocks the modem.  ccci_mdinit
 * publishes init -> init_done -> bootup -> ready (SPEC.md section 7).
 */
static void wait_md_status_leaves_init(void) {
    char value[PROP_VALUE_MAX];

    while (!stop_requested) {
        if (__system_property_get(conf_status_prop, value) > 0 && strcmp(value, CCCI_STATUS_INIT))
            return;
        usleep(100000);
    }
}

/* ---- path translation ---- */

/*
 * Decode a UTF-16LE path segment with a two-byte terminator included in its
 * length; ASCII paths are refused.
 */
static int fs_decode_path(const uint8_t* seg, uint32_t len, char* out, size_t outsz) {
    uint32_t i;
    size_t o = 0;

    if (len < 2 || len % 2) return -EINVAL;
    for (i = 0; i + 1 < len; i += 2) {
        uint16_t c = get_le16(seg + i);

        if (c == 0) break;
        if (c > 0x7e || c < 0x20) return -EINVAL; /* not a name this daemon can serve */
        if (o + 1 >= outsz) return -ENAMETOOLONG;
        out[o++] = (char)c;
    }
    out[o] = '\0';
    if (o == 0) return -EINVAL;
    return 0;
}

/* ---- the MD image postfix, which names the DSP firmware ---- */

/*
 * The kernel knows which modem image this phone runs and reports its postfix
 * string: CCCI_IOC_GET_EXT_MD_POST_FIX copies IMG_POSTFIX_LEN bytes of
 * md->post_fix (port_char.c:771-777, mt_ccci_common.h:363 and :780), which
 * ccci_util_lib_load_img.c:936 builds as "<md>_<type>_n" -- "1_lwg_n" on the
 * phone.  The stock daemon asks for it on every DSP request and ignores the
 * name the modem sends (phone trace: request W:\dsp_5_wl_n.bin, open
 * /system/etc/firmware/dsp_1_lwg_n.bin).  An empty answer means this kernel
 * cannot tell us; see fs_open_translate() for what happens then.
 */
static int conf_dev_fd = -1;

static const char* md_post_fix(void) {
    static char post[CCCI_IMG_POSTFIX_LEN + 1];
    int ret;

    memset(post, 0, sizeof(post));
    if (conf_dev_fd < 0) return post;
    ret = ioctl(conf_dev_fd, CCCI_IOC_GET_EXT_MD_POST_FIX, post);
    if (ret < 0) {
        trace("fsd: CCCI_IOC_GET_EXT_MD_POST_FIX failed: %d\n", errno);
        post[0] = '\0';
    }
    post[CCCI_IMG_POSTFIX_LEN] = '\0';
    return post;
}

/*
 * True when any component below "root" in "full" is a symbolic link.  lstat()
 * is enough: the partition roots themselves are real directories created at
 * start-up.
 */
static bool fs_contains_symlink(const char* root, const char* full) {
    char cur[PATH_MAX];
    const char* p = full + strlen(root);
    size_t o;

    if (snprintf(cur, sizeof(cur), "%s", root) >= (int)sizeof(cur)) return true;
    o = strlen(cur);
    while (*p == '/') p++;
    while (*p) {
        const char* slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);
        struct stat st;

        if (o + 1 + len >= sizeof(cur)) return true;
        cur[o] = '/';
        memcpy(cur + o + 1, p, len);
        cur[o + 1 + len] = '\0';
        if (!lstat(cur, &st) && S_ISLNK(st.st_mode)) return true;
        o += 1 + len;
        p = slash ? slash + 1 : p + len;
    }
    return false;
}

static int fs_translate(const uint8_t* seg, uint32_t len, char* out, size_t outsz);

/* Partition root configured for a drive letter, or NULL. */
static const char* fs_drive_root(char letter) {
    size_t i;

    for (i = 0; i < fs_partition_count; i++)
        if (letter == fs_partitions[i].drive[0]) return conf_roots[i];
    return NULL;
}

/*
 * Translation for the two operations that open a file: open and item access.
 *
 * A W: path (the DSP firmware drive) does not use the name the modem sent.
 * The stock daemon asks the kernel for the modem image postfix and opens
 * "<W: root>/dsp_<postfix>.bin" (phone trace: request W:\dsp_5_wl_n.bin, open
 * /system/etc/firmware/dsp_1_lwg_n.bin), then the same name below
 * /custom/etc/firmware ("DSP image %s not exist, try CIP path %s", rodata
 * 0x12ef0).  Other operations -- attributes, find, create -- use the plain
 * translation, which is what the stock daemon does there.
 *
 * When the kernel reports no postfix there is no name to build; serving the
 * path the modem sent is the only answer left, where the blob would format
 * leftover stack bytes into the name.
 */
static int fs_open_translate(const uint8_t* seg, uint32_t len, char* out, size_t outsz) {
    char dos[FS_PATH_MAX];
    const char* root;
    const char* post;
    char dsp[FS_PATH_MAX];

    if (fs_decode_path(seg, len, dos, sizeof(dos))) return fs_translate(seg, len, out, outsz);
    if (dos[0] != 'W' || dos[1] != ':') return fs_translate(seg, len, out, outsz);
    root = fs_drive_root('W');
    if (!root) return fs_translate(seg, len, out, outsz);
    if (strstr(dos, "..")) return FS_ERR_INVALID_PATH;
    post = md_post_fix();
    if (!post[0]) return fs_translate(seg, len, out, outsz);

    if (snprintf(dsp, sizeof(dsp), "%s/dsp_%s.bin", root, post) >= (int)sizeof(dsp))
        return FS_ERR_INVALID_PATH;
    if (access(dsp, F_OK)) {
        /* "DSP image %s not exist, try CIP path %s" */
        if (!conf_dsp_fallback[0]) return FS_ERR_NOT_FOUND;
        if (snprintf(dsp, sizeof(dsp), "%s/dsp_%s.bin", conf_dsp_fallback, post) >=
            (int)sizeof(dsp))
            return FS_ERR_INVALID_PATH;
        root = conf_dsp_fallback;
    }
    if (snprintf(out, outsz, "%s", dsp) >= (int)outsz) return FS_ERR_INVALID_PATH;
    if (fs_contains_symlink(root, out)) return FS_ERR_FAIL;
    return 0;
}

/*
 * Translate a DOS-style path to its partition root.  Drive letters map to one
 * partition each with no fallback; an unknown drive is FS_ERR_INVALID_DRIVE
 * and ".." is FS_ERR_INVALID_PATH.  See SPEC.md, ccci_fsd section 7.
 *
 * A doubled separator is left in place instead of being refused: the modem
 * asks for "X:\\ST33A004" and the stock daemon opens "/protect_f/md//ST33A004"
 * (phone trace), which the kernel resolves like the single-separator name.
 */
static int fs_translate(const uint8_t* seg, uint32_t len, char* out, size_t outsz) {
    char dos[FS_PATH_MAX];
    const char* root;
    const char* p;
    size_t o;

    if (fs_decode_path(seg, len, dos, sizeof(dos))) return FS_ERR_INVALID_DRIVE;

    root = (dos[1] == ':') ? fs_drive_root(dos[0]) : NULL;
    if (!root) return FS_ERR_INVALID_DRIVE;

    if (strstr(dos, "..")) return FS_ERR_INVALID_PATH;

    p = dos + 2;
    if (*p == '\\' || *p == '/') p++;

    if (snprintf(out, outsz, "%s", root) >= (int)outsz) return FS_ERR_INVALID_PATH;
    o = strlen(out);
    if (o && out[o - 1] != '/' && *p) {
        if (o + 1 >= outsz) return FS_ERR_INVALID_PATH;
        out[o++] = '/';
        out[o] = '\0';
    }
    for (; *p; p++) {
        char c = (*p == '\\') ? '/' : *p;

        if (o + 1 >= outsz) return FS_ERR_INVALID_PATH;
        out[o++] = c;
    }
    out[o] = '\0';

    /*
     * Refuse a symbolic link below the partition root.  The stock daemon
     * follows links, which lets a planted link escape the partition; this
     * is a deliberate safety difference (SPEC.md, deliberate differences).
     */
    if (fs_contains_symlink(root, out)) return FS_ERR_FAIL;

    return 0;
}

/* ---- handles ---- */

static void handle_close(struct fs_handle* h) {
    if (!h->used) return;
    if (h->dp) closedir(h->dp);
    if (h->fd >= 0) close(h->fd);
    memset(h, 0, sizeof(*h));
    h->fd = -1;
}

static struct fs_handle* handle_get(int32_t idx) {
    if (idx < 1 || idx > FS_HANDLES) return NULL;
    if (!handles[idx - 1].used) {
        trace("fsd: handle %d not used (used=%d fd=%d)\n", idx, handles[idx - 1].used,
              handles[idx - 1].fd);
        return NULL;
    }
    return &handles[idx - 1];
}

static int32_t handle_alloc(void) {
    int i;

    for (i = 0; i < FS_HANDLES; i++) {
        if (!handles[i].used) {
            memset(&handles[i], 0, sizeof(handles[i]));
            handles[i].used = true;
            handles[i].fd = -1;
            return i + 1;
        }
    }
    return FS_ERR_FAIL;
}

static void handle_close_all(void) {
    int i;

    for (i = 0; i < FS_HANDLES; i++) handle_close(&handles[i]);
}

/* ---- reply assembly ---- */

struct fs_reply {
    uint8_t* buf;
    size_t cap;
    size_t len;
    uint32_t count;
    bool seg_open;
};

static void reply_init(struct fs_reply* r, uint8_t* buf, size_t cap) {
    r->buf = buf;
    r->cap = cap;
    r->len = FS_PAYLOAD + 4; /* header, op, count */
    r->count = 0;
    r->seg_open = false;
}

static void reply_seg(struct fs_reply* r, const void* data, size_t n) {
    size_t pad = (4 - n % 4) % 4;

    if (r->len + 4 + n + pad > r->cap) {
        log_msg("fsd: reply overflow\n");
        return;
    }
    put_le32(r->buf + r->len, (uint32_t)n);
    r->len += 4;
    if (n && data)
        memcpy(r->buf + r->len, data, n);
    else if (n)
        memset(r->buf + r->len, 0, n); /* "n zero bytes" segment */
    memset(r->buf + r->len + n, 0, pad);
    r->len += n + pad;
    r->count++;
}

static void reply_u32(struct fs_reply* r, int32_t v) {
    uint8_t b[4];

    put_le32(b, (uint32_t)v);
    reply_seg(r, b, 4);
}

static void reply_finish(struct fs_reply* r, const uint32_t hdr[4], uint32_t op) {
    put_le32(r->buf + 0, hdr[0] & ~FS_MORE);
    put_le32(r->buf + 4, (uint32_t)r->len);
    put_le32(r->buf + 8, hdr[2] + 1); /* reply hdr8 is request hdr8 + 1 */
    put_le32(r->buf + 12, hdr[3]);
    put_le32(r->buf + 16, op | FS_OP_FLAG);
    put_le32(r->buf + 20, r->count);
}

/* ---- the operations ---- */

struct fs_req {
    const uint8_t* body;
    uint32_t body_len;
    uint32_t count;
    uint32_t off;
};

static bool req_seg_peek(struct fs_req* q, const uint8_t** data, uint32_t* len);

/* A scalar argument is a 4-byte segment holding the little-endian value. */
static bool req_u32(struct fs_req* q, int32_t* out) {
    const uint8_t* data;
    uint32_t len;

    if (!req_seg_peek(q, &data, &len)) return false;
    if (len < 4) return false;
    *out = (int32_t)get_le32(data);
    return true;
}

static bool req_seg_peek(struct fs_req* q, const uint8_t** data, uint32_t* len) {
    if (q->off + 4 > q->body_len) return false;
    *len = get_le32(q->body + q->off);
    q->off += 4;
    if (q->off + *len > q->body_len) return false;
    *data = q->body + q->off;
    q->off += *len + ((4 - *len % 4) % 4);
    return true;
}

static bool req_seg(struct fs_req* q, const uint8_t** data, uint32_t* len) {
    return req_seg_peek(q, data, len);
}

static bool req_path(struct fs_req* q, char* out, size_t outsz, int* err) {
    const uint8_t* data;
    uint32_t len;

    if (!req_seg(q, &data, &len)) {
        *err = FS_ERR_INVALID_PATH;
        return false;
    }
    *err = fs_translate(data, len, out, outsz);
    return *err == 0;
}

/* req_path() for the operations that open a file (see fs_open_translate). */
static bool req_path_open(struct fs_req* q, char* out, size_t outsz, int* err) {
    const uint8_t* data;
    uint32_t len;

    if (!req_seg(q, &data, &len)) {
        *err = FS_ERR_INVALID_PATH;
        return false;
    }
    *err = fs_open_translate(data, len, out, outsz);
    return *err == 0;
}

static int32_t path_attr(const char* path) {
    struct stat st;

    if (stat(path, &st)) return FS_ERR_NOT_FOUND;
    return S_ISDIR(st.st_mode) ? 0x10 : 0x00;
}

static int32_t dir_count(const char* path) {
    struct stat st;

    if (stat(path, &st)) {
        log_msg("Count: [error]Get stat error on file: %s\n", path);
        return FS_ERR_NOT_FOUND;
    }
    if (!S_ISDIR(st.st_mode)) {
        log_msg("Count: [error]file mode isn't S_IFDIR %s: mode=0x%x\n", path,
                (unsigned)st.st_mode);
        return FS_ERR_FAIL;
    }
    /* Count always answers 0, as the stock daemon does (SPEC.md, ccci_fsd). */
    return 0;
}

static int32_t dir_size(const char* path) {
    DIR* dp = opendir(path);
    struct dirent* de;
    struct stat st;
    struct statfs sfs;
    int64_t total = 0;
    char child[FS_PATH_MAX];

    if (!dp) {
        if (stat(path, &st)) return FS_ERR_NOT_FOUND;
        return (int32_t)st.st_size;
    }

    while ((de = readdir(dp))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (snprintf(child, sizeof(child), "%s/%s", path, de->d_name) >= (int)sizeof(child))
            continue;
        if (lstat(child, &st)) continue;
        if (S_ISDIR(st.st_mode))
            total += dir_size(child);
        else
            total += (int64_t)st.st_blocks * 512;
    }
    closedir(dp);

    /* Round the directory size up to the filesystem block size. */
    if (!statfs(path, &sfs) && sfs.f_bsize > 0 && total % sfs.f_bsize)
        total += sfs.f_bsize - total % sfs.f_bsize;
    return (int32_t)total;
}

static void op_open(struct fs_req* q, struct fs_reply* r, bool with_out) {
    char path[FS_PATH_MAX];
    int32_t mode, dummy;
    int err = 0;
    struct fs_handle* h;
    int32_t idx;
    int flags;
    uint8_t tail[8] = {0};

    if (!req_path_open(q, path, sizeof(path), &err) || !req_u32(q, &mode) ||
        (with_out && !req_u32(q, &dummy))) {
        if (!err) err = FS_ERR_INVALID_DRIVE;
        trace("fsd: open: bad arguments (%d)\n", err);
        reply_u32(r, err);
        if (with_out) reply_seg(r, tail, sizeof(tail));
        return;
    }

    /*
     * Open-mode word: 0 -> O_RDWR, 0x10000 -> create, 0x20000 -> create and
     * truncate (overrides 0x10000), 0x10000000 -> nonblock, other bits
     * ignored; create mode is 0660.  See SPEC.md, ccci_fsd section 4.1.
     */
    if (mode == 0)
        flags = O_RDWR;
    else if (mode & 0x10000)
        flags = O_RDWR | O_CREAT;
    else
        flags = O_RDONLY;
    if (mode & 0x20000) flags = O_RDWR | O_CREAT | O_TRUNC;
    if (mode & 0x10000000) flags |= O_NONBLOCK;

    idx = handle_alloc();
    if (idx < 0) {
        reply_u32(r, idx);
        if (with_out) reply_seg(r, tail, sizeof(tail));
        return;
    }
    h = &handles[idx - 1];
    h->fd = open(path, flags, 0660);
    if (h->fd < 0) {
        int e = errno;
        int32_t code;

        /* Map errno to the protocol return codes. */
        switch (e) {
            case ENOENT:
                code = FS_ERR_NOT_FOUND;
                break; /* -9 */
            case EACCES:
                code = FS_ERR_INVALID_PATH;
                break; /* -16 */
            case EMFILE:
                code = -5;
                break;
            default:
                code = (e >= 2 && e <= 24) ? FS_ERR_FAIL : FS_ERR_FAIL;
                break;
        }
        trace("Open: [error]fail open %s: %d\n", path, e);
        handle_close(h);
        reply_u32(r, code);
        if (with_out) reply_seg(r, tail, sizeof(tail));
        return;
    }
    snprintf(h->path, sizeof(h->path), "%s", path);
    /*
     * The stock daemon flushes the file on close only when the handle was
     * opened with the create or the truncate bit; a handle opened read/write
     * with mode 0 is not flushed even after a write (test case `flush`, and
     * the phone trace's 29 fsyncs out of 31 closes).
     */
    h->sync = (mode & (0x10000 | 0x20000)) != 0;
    reply_u32(r, idx);
    if (with_out) reply_seg(r, tail, sizeof(tail));
}

static void op_read(struct fs_req* q, struct fs_reply* r, uint8_t* scratch, size_t scratch_sz) {
    int32_t idx, want;
    struct fs_handle* h;
    ssize_t got = -1;
    uint8_t nread[4];

    if (!req_u32(q, &idx) || !req_u32(q, &want)) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        reply_u32(r, 0);
        reply_seg(r, NULL, 0);
        return;
    }
    h = handle_get(idx);
    if (!h || h->dir || h->fd < 0) {
        trace("Read: [error]Invalid handle for %s: %d, %d, %d\n", h ? h->path : "(null)", idx,
              h ? -1 : -1, 0);
        reply_u32(r, h && h->dir ? FS_ERR_FAIL : FS_ERR_INVALID_HANDLE);
        reply_u32(r, h && h->dir ? -1 : 0);
        reply_seg(r, NULL, 0);
        return;
    }
    if (want < 0) want = 0;
    if ((size_t)want > scratch_sz) want = (int32_t)scratch_sz;
    if (want) got = read(h->fd, scratch, (size_t)want);
    if (got < 0) {
        trace("Read: [error]fail read %s: %d\n", h->path, errno);
        reply_u32(r, FS_ERR_FAIL);
        reply_u32(r, 0);
        reply_seg(r, NULL, 0);
        return;
    }
    put_le32(nread, (uint32_t)got);
    reply_u32(r, FS_OK);
    reply_seg(r, nread, 4); /* the count is echoed as a segment */
    reply_seg(r, got ? scratch : NULL, (size_t)got);
}

static void op_write(struct fs_req* q, struct fs_reply* r) {
    int32_t idx;
    const uint8_t* data;
    uint32_t len;
    int32_t want;
    struct fs_handle* h;
    ssize_t put;

    if (!req_u32(q, &idx) || !req_seg(q, &data, &len) || !req_u32(q, &want)) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        reply_u32(r, -1);
        return;
    }
    if (want >= 0 && (uint32_t)want < len) len = (uint32_t)want;
    h = handle_get(idx);
    if (!h || h->dir || h->fd < 0) {
        trace("Write: [error]Invalid handle for %s: %d, %d, %d\n", h ? h->path : "(null)", idx,
              h ? -1 : -1, 0);
        reply_u32(r, h && h->dir ? FS_ERR_FAIL : FS_ERR_INVALID_HANDLE);
        reply_u32(r, -1);
        return;
    }
    put = write(h->fd, data, len);
    if (put < 0) {
        trace("Write: [error]fail write %s(%d): %d\n", h->path, h->fd, errno);
        reply_u32(r, FS_ERR_FAIL);
        reply_u32(r, -1);
        return;
    }
    reply_u32(r, FS_OK);
    reply_u32(r, (int32_t)put);
}

static void op_seek(struct fs_req* q, struct fs_reply* r) {
    int32_t idx, off, whence;
    struct fs_handle* h;
    off_t pos;

    if (!req_u32(q, &idx) || !req_u32(q, &off) || !req_u32(q, &whence)) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        return;
    }
    h = handle_get(idx);
    if (!h || h->dir || h->fd < 0) {
        trace("Seek: [error]Invalid handle for %s: %d, %d, %d\n", h ? h->path : "(null)", idx,
              h ? -1 : -1, 0);
        reply_u32(r, h && h->dir ? FS_ERR_FAIL : FS_ERR_INVALID_HANDLE);
        return;
    }
    pos = lseek(h->fd, (off_t)off, whence);
    if (pos < 0) {
        trace("Seek: [error]fail lseek %s: %d\n", h->path, errno);
        reply_u32(r, FS_ERR_FAIL);
        return;
    }
    reply_u32(r, (int32_t)pos);
}

static void op_close(struct fs_req* q, struct fs_reply* r) {
    int32_t idx;
    struct fs_handle* h;

    if (!req_u32(q, &idx)) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        return;
    }
    h = handle_get(idx);
    if (!h) {
        trace("Close: [error]Invalid handle for (null): %d, %d, %d\n", idx, -1, 0);
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        return;
    }
    if (!h->dir && h->fd >= 0 && h->sync) fsync(h->fd);
    handle_close(h);
    reply_u32(r, FS_OK);
}

static void op_file_size(struct fs_req* q, struct fs_reply* r) {
    int32_t idx;
    struct fs_handle* h;
    struct stat st;

    if (!req_u32(q, &idx)) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        reply_u32(r, 0);
        return;
    }
    h = handle_get(idx);
    if (!h || h->dir || h->fd < 0) {
        trace("GetFileSize: [error]Invalid handle %s: %d, %d, %d\n", h ? h->path : "(null)", idx,
              h ? -1 : -1, 0);
        reply_u32(r, h && h->dir ? FS_ERR_FAIL : FS_ERR_INVALID_HANDLE);
        reply_u32(r, 0);
        return;
    }
    if (fstat(h->fd, &st)) {
        trace("GetFileSize: [error]fail get file size %s: %d\n", h->path, errno);
        reply_u32(r, FS_ERR_FAIL);
        reply_u32(r, 0);
        return;
    }
    reply_u32(r, FS_OK);
    reply_u32(r, (int32_t)st.st_size);
}

static void op_create_dir(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;

    if (!req_path(q, path, sizeof(path), &err)) {
        reply_u32(r, err);
        return;
    }
    if (mkdir(path, 0770)) {
        trace("CreateDir: [error]fail create Dir %s: %d\n", path, errno);
        reply_u32(r, FS_ERR_FAIL);
        return;
    }
    reply_u32(r, FS_OK);
}

static void op_remove_dir(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;
    struct stat st;

    if (!req_path(q, path, sizeof(path), &err)) {
        reply_u32(r, err);
        return;
    }
    if (stat(path, &st)) {
        reply_u32(r, FS_ERR_NOT_FOUND);
        return;
    }
    if (rmdir(path)) {
        trace("RemoveDir: [error]fail remove Directory %s: %d\n", path, errno);
        reply_u32(r, FS_ERR_FAIL);
        return;
    }
    reply_u32(r, FS_OK);
}

static void op_unlink(struct fs_req* q, struct fs_reply* r, const char* what) {
    char path[FS_PATH_MAX];
    int err = 0;

    if (!req_path(q, path, sizeof(path), &err)) {
        reply_u32(r, err);
        return;
    }
    if (unlink(path)) {
        trace("%s: [error]fail delete file %s: %d\n", what, path, errno);
        reply_u32(r, (errno == ENOENT) ? FS_ERR_NOT_FOUND : FS_ERR_FAIL);
        return;
    }
    reply_u32(r, FS_OK);
}

static void op_rename(struct fs_req* q, struct fs_reply* r) {
    char old[FS_PATH_MAX], new[FS_PATH_MAX];
    int err = 0;

    if (!req_path(q, old, sizeof(old), &err) || !req_path(q, new, sizeof(new), &err)) {
        reply_u32(r, err ? err : FS_ERR_NOT_FOUND);
        return;
    }
    if (access(old, F_OK)) {
        reply_u32(r, FS_ERR_NOT_FOUND);
        return;
    }
    if (rename(old, new)) {
        trace("Rename: fail Rename file: %s->%s: %d\n", old, new, errno);
        reply_u32(r, FS_ERR_FAIL);
        return;
    }
    reply_u32(r, FS_OK);
}

static void op_move(struct fs_req* q, struct fs_reply* r) {
    char old[FS_PATH_MAX], new[FS_PATH_MAX];
    int32_t flag;
    int err = 0;

    if (!req_path(q, old, sizeof(old), &err) || !req_path(q, new, sizeof(new), &err) ||
        !req_u32(q, &flag)) {
        reply_u32(r, err ? err : FS_ERR_NOT_FOUND);
        return;
    }
    /*
     * Only flag 1 moves; a rename has the same effect as the stock daemon's
     * copy through a temporary file and cannot lose data.
     */
    if (flag != 1 || !strcmp(old, new)) {
        reply_u32(r, FS_ERR_NOT_IMPL);
        return;
    }
    if (access(old, F_OK)) {
        reply_u32(r, FS_ERR_NOT_FOUND);
        return;
    }
    if (rename(old, new)) {
        trace("Move: [error]move %s->%s: %d\n", old, new, errno);
        reply_u32(r, FS_ERR_FAIL);
        return;
    }
    reply_u32(r, FS_OK);
}

static void op_attributes(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;

    if (!req_path(q, path, sizeof(path), &err)) {
        reply_u32(r, err);
        return;
    }
    reply_u32(r, path_attr(path));
}

static void op_folder_size(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;
    int32_t dummy;

    if (!req_path(q, path, sizeof(path), &err) || !req_u32(q, &dummy)) {
        reply_u32(r, err ? err : FS_ERR_NOT_FOUND);
        return;
    }
    if (access(path, F_OK)) {
        reply_u32(r, FS_ERR_NOT_FOUND);
        return;
    }
    reply_u32(r, dir_size(path));
}

static void op_count(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;
    int32_t dummy;

    if (!req_path(q, path, sizeof(path), &err) || !req_u32(q, &dummy)) {
        reply_u32(r, err ? err : FS_ERR_NOT_FOUND);
        return;
    }
    reply_u32(r, dir_count(path));
}

/*
 * 84-byte disk info: the size is fixed, the field layout is a guess and the
 * harness compares only the size and return code.  See SPEC.md, ccci_fsd.
 */
static void op_disk_info(struct fs_reply* r) {
    struct statfs sfs;
    uint8_t b[84];

    memset(b, 0, sizeof(b));
    if (statfs(conf_roots[0], &sfs)) {
        reply_u32(r, FS_ERR_NO_STATFS);
        reply_seg(r, b, sizeof(b));
        return;
    }
    put_le32(b + 48, (uint32_t)sfs.f_blocks);
    put_le32(b + 52, (uint32_t)sfs.f_bfree);
    put_le32(b + 56, (uint32_t)sfs.f_bsize);
    put_le32(b + 60, (uint32_t)sfs.f_bavail);
    put_le32(b + 64, (uint32_t)sfs.f_files);
    reply_u32(r, FS_OK);
    reply_seg(r, b, sizeof(b));
}

/*
 * 0x1022, the modem's item access ("cmpt_Read" in the stock daemon, rodata
 * 0x13f64).  Its request is the DOS path plus a 40-byte descriptor that the
 * blob copies to its stack whole (0x312c..0x317c copies 40 bytes) and then
 * interprets word by word:
 *
 *   +0   operation flags, one bit per step of the sequence the blob logs
 *        ("cmpt_Read, miss read flag" 0x13ffc, "miss close flag" 0x13fe0):
 *        1 open, 2 fstat, 4 seek, 8 read, 16 close.  The modem sends 0x1f
 *        (open, size, seek, read, close) and 0x13 (open, size, close).
 *   +20  byte offset for the seek
 *   +32  byte count for the read
 *   +4, +8, +12, +24, +28, +36 hold modem-side values (0x700/0x100, pointers
 *        into the modem's own memory) that the daemon never looks at; they
 *        change from request to request with no effect on the reply, which the
 *        differential test checks by varying them.
 *
 * The reply is four segments: 8 bytes of { flags, 0 } (all zero when the
 * request failed), the file size, the byte count actually read, then those
 * bytes.  The stock daemon opens the file read-only for every request and
 * closes it again, so the modem's offset and length are absolute and need no
 * handle.  A descriptor without the close bit, or one that names a directory,
 * is refused with -18; a missing file answers -9 and an unknown drive -19.
 *
 * See SPEC.md, ccci_fsd section 8.
 */
#define FS_ITEM_DESC 40
#define FS_ITEM_SZ 2      /* the descriptor asks for the file size */
#define FS_ITEM_READ 8    /* the descriptor asks for data */
#define FS_ITEM_CLOSE 16  /* the descriptor asks for the close */
#define FS_ITEM_MAX_DATA (FS_FRAME_MAX - 64)

/*
 * A failed item request answers four segments too: { 0, code } in place of
 * { flags, 0 }, then 0, 0 and an empty data segment.
 */
static void item_reply_error(struct fs_reply* r, int32_t code) {
    uint8_t head[8];

    put_le32(head, 0);
    put_le32(head + 4, (uint32_t)code);
    reply_seg(r, head, sizeof(head));
    reply_u32(r, 0);
    reply_u32(r, 0);
    reply_seg(r, NULL, 0);
}

static void op_item(struct fs_req* q, struct fs_reply* r, uint8_t* scratch, size_t scratch_sz) {
    char path[FS_PATH_MAX];
    const uint8_t* desc;
    uint32_t desc_len;
    int err = 0;
    uint32_t flags, offset, want;
    uint8_t head[8];
    struct stat st;
    int fd;
    ssize_t got = 0;
    int32_t size = 0;

    if (!req_path_open(q, path, sizeof(path), &err)) {
        item_reply_error(r, err ? err : FS_ERR_INVALID_PATH);
        return;
    }
    if (!req_seg(q, &desc, &desc_len) || desc_len < FS_ITEM_DESC) {
        /* The blob reads 40 bytes out of the segment without checking. */
        item_reply_error(r, FS_ERR_FAIL);
        return;
    }
    flags = get_le32(desc);
    offset = get_le32(desc + 20);
    want = get_le32(desc + 32);

    if (!(flags & FS_ITEM_CLOSE)) {
        trace("cmpt_Read: [error]miss close flag: %#x\n", flags);
        item_reply_error(r, FS_ERR_FAIL);
        return;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        trace("cmpt_Read: [error]fail open %s: %d\n", path, errno);
        item_reply_error(r, (errno == ENOENT) ? FS_ERR_NOT_FOUND : FS_ERR_FAIL);
        return;
    }
    if (fstat(fd, &st) || S_ISDIR(st.st_mode)) {
        trace("cmpt_Read: [error]not a file %s\n", path);
        close(fd);
        item_reply_error(r, FS_ERR_FAIL);
        return;
    }
    if (flags & FS_ITEM_SZ) size = (int32_t)st.st_size;

    if (flags & FS_ITEM_READ) {
        if (want > scratch_sz) want = scratch_sz;
        if (want > FS_ITEM_MAX_DATA) want = FS_ITEM_MAX_DATA;
        if (offset > (uint32_t)st.st_size) offset = (uint32_t)st.st_size;
        got = -1;
        if (lseek(fd, (off_t)offset, SEEK_SET) >= 0) got = want ? read(fd, scratch, want) : 0;
        if (got < 0) {
            trace("cmpt_Read: [error]fail read %s: %d\n", path, errno);
            close(fd);
            item_reply_error(r, FS_ERR_FAIL);
            return;
        }
    }
    close(fd);

    put_le32(head, flags);
    put_le32(head + 4, 0);
    reply_seg(r, head, sizeof(head));
    reply_u32(r, size);
    reply_u32(r, (int32_t)got);
    reply_seg(r, got > 0 ? scratch : NULL, got > 0 ? (size_t)got : 0);
}

static void op_cluster_size(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX];
    int err = 0;
    struct statfs sfs;

    if (!req_path(q, path, sizeof(path), &err)) {
        reply_u32(r, err);
        return;
    }
    /* Always answer FS_ERR_NO_STATFS, as the stock daemon does. */
    if (statfs(path, &sfs))
        reply_u32(r, FS_ERR_NO_STATFS);
    else
        reply_u32(r, FS_ERR_NO_STATFS);
}

/*
 * 52-byte find record: size at offset 28 and two time blocks whose exact
 * encoding is unknown; the harness masks those 16 bytes.
 */
static void find_record(uint8_t* b, const struct stat* st) {
    struct tm tm;
    uint16_t dos_time = 0, dos_date = 0;

    memset(b, 0, 52);
    if (localtime_r(&st->st_mtime, &tm)) {
        dos_time = (uint16_t)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec >> 1));
        dos_date = (uint16_t)(((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    }
    put_le16(b + 14, dos_time);
    put_le16(b + 16, dos_date);
    put_le16(b + 22, dos_time);
    put_le16(b + 24, dos_date);
    put_le32(b + 28, (uint32_t)st->st_size);
}

static void op_find_first(struct fs_req* q, struct fs_reply* r) {
    char path[FS_PATH_MAX], dir[FS_PATH_MAX];
    const uint8_t* tmp;
    uint32_t tmplen;
    int err = 0;
    int32_t a1, a2, a3;
    struct fs_handle* h;
    int32_t idx;
    char* slash;
    uint8_t rec[52];

    if (!req_path(q, path, sizeof(path), &err) || !req_u32(q, &a1) || !req_u32(q, &a2) ||
        !req_u32(q, &a3)) {
        reply_u32(r, err ? err : FS_ERR_NOT_FOUND);
        reply_seg(r, NULL, 52);
        reply_seg(r, NULL, 0);
        return;
    }
    snprintf(dir, sizeof(dir), "%s", path);
    slash = strrchr(dir, '/');
    if (slash && strchr(slash, '*')) {
        snprintf(dir + (slash - dir), sizeof(dir) - (size_t)(slash - dir), "%s", "");
    } else if (!slash) {
        reply_u32(r, FS_ERR_NOT_FOUND);
        reply_seg(r, NULL, 52);
        reply_seg(r, NULL, 0);
        return;
    }
    (void)tmp;
    (void)tmplen;

    idx = handle_alloc();
    if (idx < 0) {
        reply_u32(r, idx);
        reply_seg(r, NULL, 52);
        reply_seg(r, NULL, 0);
        return;
    }
    h = &handles[idx - 1];
    h->dir = true;
    h->dp = opendir(*dir ? dir : "/");
    if (!h->dp) {
        trace("FindFirst: [error]fail open %s: %d\n", dir, errno);
        handle_close(h);
        reply_u32(r, FS_ERR_NOT_FOUND);
        reply_seg(r, NULL, 52);
        reply_seg(r, NULL, 0);
        return;
    }
    snprintf(h->path, sizeof(h->path), "%s", dir);
    snprintf(h->pattern, sizeof(h->pattern), "%s", slash ? slash + 1 : "*");
    /* the first entry that matches the pattern decides found/not found */
    for (;;) {
        struct dirent* de = readdir(h->dp);
        struct stat st;
        char full[FS_PATH_MAX];

        if (!de) {
            trace("FindFirst: [error]no more files...\n");
            handle_close(h);
            reply_u32(r, FS_ERR_NOT_FOUND);
            reply_seg(r, NULL, 52);
            reply_seg(r, NULL, 0);
            return;
        }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (snprintf(full, sizeof(full), "%s/%s", dir, de->d_name) >= (int)sizeof(full)) continue;
        if (stat(full, &st)) continue;
        /* The stock daemon never lists a directory (see SPEC.md, find record). */
        if (S_ISDIR(st.st_mode)) continue;
        find_record(rec, &st);
        memcpy(h->last_record, rec, sizeof(rec));
        /* find-first answers 1 and find-next 0 in their result segment. */
        reply_u32(r, 1);
        reply_seg(r, rec, sizeof(rec));
        reply_seg(r, NULL, 0);
        return;
    }
}

static void op_find_next(struct fs_req* q, struct fs_reply* r) {
    int32_t idx;
    struct fs_handle* h;
    uint8_t rec[52];

    if (!req_u32(q, &idx) || !(h = handle_get(idx)) || !h->dp) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        reply_seg(r, NULL, 52);
        reply_seg(r, NULL, 0);
        return;
    }
    for (;;) {
        struct dirent* de = readdir(h->dp);
        struct stat st;
        char full[FS_PATH_MAX];

        if (!de) {
            /*
             * At end of directory answer -6 and repeat the last
             * record, matching the stock daemon.
             */
            trace("FindNext: [error]no more files...\n");
            reply_u32(r, -6);
            reply_seg(r, h->last_record, sizeof(h->last_record));
            reply_seg(r, NULL, 0);
            return;
        }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (snprintf(full, sizeof(full), "%s/%s", h->path, de->d_name) >= (int)sizeof(full))
            continue;
        if (stat(full, &st)) continue;
        if (S_ISDIR(st.st_mode)) continue;
        find_record(rec, &st);
        /* find-next answers 0 in its result segment. */
        reply_u32(r, 0);
        reply_seg(r, rec, sizeof(rec));
        reply_seg(r, NULL, 0);
        return;
    }
}

static void op_find_close(struct fs_req* q, struct fs_reply* r) {
    int32_t idx;
    struct fs_handle* h;

    if (!req_u32(q, &idx) || !(h = handle_get(idx)) || !h->dp) {
        reply_u32(r, FS_ERR_INVALID_HANDLE);
        return;
    }
    handle_close(h);
    reply_u32(r, FS_OK);
}

static void dispatch(const uint8_t* body, uint32_t body_len, uint32_t op, struct fs_reply* r) {
    struct fs_req q = {body, body_len, 0, 4}; /* segments follow count */
    static uint8_t scratch[4096];

    if (body_len >= 4) q.count = get_le32(body);

    switch (op) {
        case FS_OP_OPEN:
            op_open(&q, r, false);
            break;
        case FS_OP_OPEN_OUT:
            op_open(&q, r, true);
            break;
        case FS_OP_READ:
            op_read(&q, r, scratch, sizeof(scratch));
            break;
        case FS_OP_WRITE:
            op_write(&q, r);
            break;
        case FS_OP_SEEK:
            op_seek(&q, r);
            break;
        case FS_OP_CLOSE:
            op_close(&q, r);
            break;
        case FS_OP_CLOSE_ALL:
            handle_close_all();
            reply_u32(r, FS_OK);
            break;
        case FS_OP_CLOSE_ALL_QUIET:
            handle_close_all();
            break;
        case FS_OP_GET_FILE_SIZE:
            op_file_size(&q, r);
            break;
        case FS_OP_CREATE_DIR:
            op_create_dir(&q, r);
            break;
        case FS_OP_REMOVE_DIR:
            op_remove_dir(&q, r);
            break;
        case FS_OP_DELETE:
            op_unlink(&q, r, "Delete");
            break;
        case FS_OP_RENAME:
            op_rename(&q, r);
            break;
        case FS_OP_MOVE:
            op_move(&q, r);
            break;
        case FS_OP_GET_ATTRIBUTES:
            op_attributes(&q, r);
            break;
        case FS_OP_GET_FOLDER_SIZE:
            op_folder_size(&q, r);
            break;
        case FS_OP_COUNT:
            op_count(&q, r);
            break;
        case FS_OP_GET_DISK_INFO:
            op_disk_info(r);
            break;
        case FS_OP_GET_CLUSTER_SIZE:
            op_cluster_size(&q, r);
            break;
        case FS_OP_FIND_FIRST:
            op_find_first(&q, r);
            break;
        case FS_OP_FIND_NEXT:
            op_find_next(&q, r);
            break;
        case FS_OP_FIND_CLOSE:
            op_find_close(&q, r);
            break;
        case FS_OP_CONST_ONE:
            trace("fsd: op %#x %s\n", op, (op <= 0x1022 && fs_op_name[op]) ? fs_op_name[op] : "?");
            reply_u32(r, 1);
            break;
        case FS_OP_NOP_15:
        case FS_OP_NOP_19:
        case FS_OP_NOP_1C:
            reply_u32(r, FS_OK);
            break;
        case FS_OP_GET_DRIVE:
            reply_u32(r, FS_ERR_NOT_IMPL);
            break;
        case FS_OP_XDELETE:
            reply_u32(r, FS_ERR_NOT_IMPL);
            break;
        case FS_OP_RESTORE:
            /* Restore needs an undocumented libnvram format and is refused. */
            trace("fsd: restore refused\n");
            reply_u32(r, FS_ERR_FAIL);
            break;
        case FS_OP_ITEM:
            op_item(&q, r, scratch, sizeof(scratch));
            break;
        case FS_OP_OTP_1D:
        case FS_OP_OTP_WRITE:
        case FS_OP_OTP_QUERY:
        case FS_OP_OTP_LOCK:
            /*
             * OTP operations touch eFuses; refuse them with the codes the
             * stock daemon returns when /dev/otp is absent.
             */
            trace("fsd: otp op %#x refused\n", op);
            if (op == FS_OP_OTP_1D) {
                reply_u32(r, -1);
            } else if (op == FS_OP_OTP_QUERY) {
                reply_u32(r, FS_ERR_OTP);
                reply_u32(r, 0);
            } else {
                reply_u32(r, FS_ERR_OTP);
                if (op == FS_OP_OTP_WRITE) reply_seg(r, NULL, 0);
            }
            break;
        default:
            trace("Main: [error]Unknow File Op ID (%d)\n", op);
            reply_u32(r, FS_ERR_NOT_IMPL);
            break;
    }
}

/*
 * Reassemble one message from the frames the kernel hands over.
 *
 * A frame is 16 header bytes, the op word, then payload; a message longer than
 * one frame is split so that every frame but the last has bit 31 of hdr0 set.
 * Every frame repeats the 16-byte header *and* the op word, so the payload
 * starts at offset 20 (FS_PAYLOAD) in each of them, and the reassembled body is
 * the count word followed by the segments.  The stock daemon copies the same
 * way: on the phone the modem's 16256-byte write of CALIBRAT/EL08_000 arrives
 * as five frames, and the bytes the blob wrote to the file are frame[20:] of
 * each frame one after the other (tests/ccci_fsd, case `write`).
 *
 * Only one message is in flight at a time: the daemon reads a frame, answers,
 * and reads the next one.
 */
static uint8_t msg_body[FS_BODY_MAX];
static uint32_t msg_len;
static bool msg_open;

static const uint8_t* assemble(const uint8_t* frame_buf, size_t n, uint32_t* body_len, uint32_t* op,
                               uint32_t hdr[4]) {
    const uint8_t* payload;
    uint32_t payload_n;

    if (n < FS_PAYLOAD) return NULL;

    hdr[0] = get_le32(frame_buf + 0);
    hdr[1] = get_le32(frame_buf + 4);
    hdr[2] = get_le32(frame_buf + 8);
    hdr[3] = get_le32(frame_buf + 12);

    *body_len = 0;
    *op = get_le32(frame_buf + FS_OP_AT);

    if (hdr[1] < FS_PAYLOAD || hdr[1] > n) {
        msg_open = false;
        msg_len = 0;
        return NULL;
    }
    payload = frame_buf + FS_PAYLOAD;
    payload_n = hdr[1] - FS_PAYLOAD;

    if (!msg_open) {
        msg_open = true;
        msg_len = 0;
    }
    if (msg_len + payload_n > FS_BODY_MAX) {
        trace("fsd: message longer than %d bytes, dropped\n", FS_BODY_MAX);
        msg_open = false;
        msg_len = 0;
        return NULL;
    }
    memcpy(msg_body + msg_len, payload, payload_n);
    msg_len += payload_n;

    if (hdr[0] & FS_MORE) return NULL;

    msg_open = false;
    *body_len = msg_len;
    return msg_body;
}

static void serve(int fd) {
    static uint8_t in[FS_FRAME_READ + 64];
    static uint8_t out[FS_FRAME_MAX + 64];
    struct fs_reply r;
    uint32_t hdr[4];

    for (;;) {
        ssize_t n;
        const uint8_t* body;
        uint32_t body_len, op;
        size_t total;

        if (stop_requested) return;
        n = read(fd, in, sizeof(in));
        if (n <= 0) return;

        body = assemble(in, (size_t)n, &body_len, &op, hdr);
        if (!body) continue;

        /* The DSP file name comes from an ioctl on this descriptor. */
        conf_dev_fd = fd;
        wake_lock(CCCI_FSD_WAKE_LOCK);
        reply_init(&r, out, sizeof(out));
        dispatch(body, body_len, op, &r);
        reply_finish(&r, hdr, op);
        total = r.len;
        if (write(fd, out, total) != (ssize_t)total)
            trace("fsd: write of %zu bytes failed: %d\n", total, errno);
        wake_unlock(CCCI_FSD_WAKE_LOCK);
    }
}

/* ---- start-up ---- */

static void mkdir_p(const char* path, mode_t mode) {
    char tmp[PATH_MAX];
    char* p;

    snprintf(tmp, sizeof(tmp), "%s", path);
    for (p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, mode) && errno != EEXIST) trace("fsd: mkdir %s: %d\n", tmp, errno);
        *p = '/';
    }
    if (mkdir(tmp, mode) && errno != EEXIST) trace("fsd: mkdir %s: %d\n", tmp, errno);
}

/*
 * Set up the partition roots for the modem index in argv[1] (0 MD1, 1 MD2,
 * 2 MD3) and create the NVRAM directories.  See SPEC.md, ccci_fsd.
 *
 * The MD suffix only belongs on the NVRAM trees, whose configured root is
 * ".../md": the stock daemon's per-MD tables (.data 0x18280 for MD1, 0x18320
 * for MD2, 0x183c0 for MD3) differ only in those three entries, while the DSP
 * firmware root and the common tree stay the same for every MD.
 */
static int setup_roots(int md) {
    size_t i;

    if (md < 0 || (size_t)md >= md_suffix_count) {
        log_msg("Invalid md sys id(%d)!\n", md);
        return -1;
    }
    conf_md = md;
    snprintf(conf_status_prop, sizeof(conf_status_prop), CCCI_FSD_STATUS_PROP_FMT, md + 1);
    for (i = 0; i < fs_partition_count; i++) {
        const char* root = fs_partitions[i].root;
        size_t len = strlen(root);
        bool suffixed = len >= 3 && !strcmp(root + len - 3, "/md");

        snprintf(conf_roots[i], sizeof(conf_roots[i]), "%s%s", root,
                 suffixed ? md_suffixes[md] : "");
    }

    for (i = 0; i < startup_dir_count; i++) mkdir_p(startup_dirs[i], 0770);
    return 0;
}

static void on_signal(int sig) {
    (void)sig;
    stop_requested = 1;
}

int main(int argc, char** argv) {
    int md = 0;
    int fd;
    unsigned int i;

    config_load();
    if (argc >= 2) md = atoi(argv[1]);
    if (argc != 2) {
        log_msg("[Warning]Parameter number not correct,use old version!\n");
        md = 0;
    }
    if (setup_roots(md)) return 1;
    if (getenv("FSD_VERBOSE")) conf_verbose = true;

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);

    /* Log the CCCI version read from the kernel node. */
    fd = open(CCCI_SYSFS_VERSION, O_RDONLY);
    if (fd >= 0) {
        char b[2] = {0, 0};

        if (read(fd, b, 2) <= 0) b[0] = '0';
        close(fd);
        log_msg("md_fsd Ver:v2.02, CCCI Ver:%d\n", b[0] - '0');
    } else {
        log_msg("md_fsd Ver:v2.02, CCCI Ver:1\n");
    }

    /*
     * Open the port first, then wait for the monitor daemon.  The stock blob
     * does it in this order (open at FUN_00001270..0x1294, the status wait
     * after it at 0x1360..0x1388) and the kernel logs that open two seconds
     * before ccci_mdinit starts the modem.  Reversing it deadlocks: see
     * wait_md_status_leaves_init().  The device comes and goes with the modem,
     * so both opens retry every 10 ms, 600 times.
     */
    for (i = 0; i < 600 && !stop_requested; i++) {
        fd = open(conf_dev, O_RDWR | O_CLOEXEC);
        if (fd >= 0) break;
        usleep(10000);
    }
    wait_md_status_leaves_init();
    while (!stop_requested) {
        char status[PROP_VALUE_MAX];

        if (fd < 0) {
            for (i = 0; i < 600 && !stop_requested; i++) {
                fd = open(conf_dev, O_RDWR | O_CLOEXEC);
                if (fd >= 0) break;
                usleep(10000);
            }
            if (fd < 0) break;
            wait_md_status_leaves_init();
        }
        /* The modem is up: whatever it had open belongs to the old session. */
        if (md_status(status, sizeof(status)) && !strcmp(status, CCCI_FSD_STATUS_READY))
            handle_close_all();
        serve(fd);
        handle_close_all();
        close(fd);
        fd = -1;
        if (!stop_requested) sleep(1);
    }
    if (fd >= 0) close(fd);
    return 0;
}
