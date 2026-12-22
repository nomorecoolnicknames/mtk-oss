// SPDX-License-Identifier: Apache-2.0
//
// mnld: the open GPS daemon of the MT6737T/MT6625L combination, a drop-in for
// the stock /system/xbin/mnld.  It owns /dev/stpgps (the STP GPS channel), the
// legacy /sys/class/gpsdrv/gps/* knobs, the cached navigation data under
// /data/misc/gps, the NMEA pipe /dev/gps that the GPS HAL reads and the two
// sockets the HAL talks to.  SPEC.md sections 7 and 8 are the contract.
//
// The engine behind /dev/stpgps is closed: this daemon speaks its frame
// format (chip_stream.h), builds the start-up and the 1 Hz cycle the way the
// stock libmnl.so builds them (mnld_frames.c), decodes what the chip sends, and
// turns the per-channel measurements and the navigation words into a
// position (gnss_fix.c).  It reports a fix only when its own solution from the
// chip's data passes the checks there; otherwise the NMEA stays "no fix".

#ifndef MNLD_H
#define MNLD_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "chip_stream.h"
#include "ephemeris.h"
#include "gnss_fix.h"
#include "pvt.h"

#define MNLD_MAX_SATS 32
#define MNLD_PATH_MAX 128
#define MNLD_HAL_MSG 1024

/* Payload sizes the recorded daemon sends (SPEC.md section 7). */
#define MNLD_CFG_CMD 0x08
#define MNLD_CFG_LEN 106
#define MNLD_CFG_SMALL_LEN 10
#define MNLD_CFG_TINY_LEN 2
#define MNLD_CFG_WORD_LEN 4
#define MNLD_DOWNLOAD_CMD 0x0C
#define MNLD_DOWNLOAD_SEQ 2      /* LE16 sequence number at payload offset 0 */
#define MNLD_ANSWER_MS 1000      /* longest wait for a chip answer */
#define MNLD_TICK_CMD 0x1C
#define MNLD_STOP_CMD 0x05
#define MNLD_STOP_SUB 0x04      /* 05/2 "04 00" at the end of a session */
#define MNLD_FRAG_MAX 128       /* download fragments, halves included */
#define MNLD_NVRAM_LEN 52

/* Byte layout of the configuration tables read from libmnl.so
 * (chip.config_table_*): ten 72-byte rows, ten u32 thresholds, five float
 * clocks, three u16[5].  The engine image has its own 8-byte header, right in
 * front of it. */
#define MNLD_TAB_ROWS 0
#define MNLD_TAB_THRESH 720
#define MNLD_TAB_FREQ 760
#define MNLD_TAB_A 780
#define MNLD_TAB_B 790
#define MNLD_TAB_C 800
#define MNLD_TAB_CONFIG_SIZE 810
#define MNLD_IMAGE_HEAD 8
#define MNLD_TAB_SV_ORDER_SIZE 32

/* The fields of the 52-byte NVRAM GPS record the frames use. */
typedef struct {
    uint32_t tcxo_hz;   /* offset 0x18 */
    uint8_t lna_mode;   /* offset 0x21 */
    int valid;
} mnld_nvram_t;

typedef struct {
    uint8_t clock[MNLD_TAB_CONFIG_SIZE];
    int clock_ok;
    uint8_t sv_order[MNLD_TAB_SV_ORDER_SIZE];
    int sv_order_ok;
    uint8_t head[MNLD_IMAGE_HEAD]; /* in front of the engine image */
    int head_ok;
} mnld_tables_t;

/* What differs between the chips of the family (platform gnss_releases.h). */
typedef struct {
    int id;           /* 0: unknown */
    int gnss_mode;
    int clock_flags;
    int glonass;
} mnld_chip_t;

typedef struct {
    char chip_dev[MNLD_PATH_MAX];
    char nmea_dev[MNLD_PATH_MAX];
    char pwrctl[MNLD_PATH_MAX];
    char state[MNLD_PATH_MAX];
    char nvram_file[MNLD_PATH_MAX];
    char calib_file[MNLD_PATH_MAX];
    char gps_dir[MNLD_PATH_MAX];
    char sock_dir[MNLD_PATH_MAX];
    char agps_dir[MNLD_PATH_MAX];
    char download_file[MNLD_PATH_MAX];
    long download_offset;
    long download_size;
    char download_sha256[65];
    char tables_file[MNLD_PATH_MAX];
    long config_table_offset;
    char config_table_sha256[65];
    long sv_order_offset;
    char sv_order_sha256[65];
    int libmnl_known;            /* regions came from gnss_releases.h */
    char libmnl_sha256[65];      /* set when the build is not in the list */
    int chip_id;                 /* chip.id, or the published chip id; 0: none */
    mnld_chip_t chip;
    int interval_ms;             /* 05/5 subcommand 15 of the start; 0: not sent */
    int tick_ms;
    int ticks_max;      /* stop after this many cycles; 0 = run until signalled */
    int rx_buffer;
    int verbose;
    char log_file[MNLD_PATH_MAX];
    long log_file_max;
} mnld_cfg_t;

/* Channels of the epoch being received: 0x28 opens it, 0x29 adds one
 * channel each, 0x2c closes it (SPEC.md 5.5). */
typedef struct {
    uint32_t tick_ms;     /* receiver millisecond tick from 0x28 */
    int n;
    chip_meas_t ch[MNLD_MAX_SATS];
} mnld_epoch_t;

typedef struct {
    mnld_cfg_t cfg;
    int chip_fd;
    int nmea_fd;
    int hal_fd;           /* /data/gps_mnl/hal2mnld, the HAL -> mnld socket */
    int hal_peer;         /* destination for mnld -> HAL messages */
    int agps_fd;          /* optional link to mtk_agpsd */
    chip_splitter_t split;
    uint8_t split_raw[8192];
    uint8_t split_payload[CHIP_SPLITTER_PAYLOAD_MAX];
    int rx_obfuscated;    /* chip payloads arrive obfuscated (after download) */
    mnld_nvram_t nv;
    mnld_tables_t tab;
    uint16_t frag[MNLD_FRAG_MAX];
    int nfrag;
    uint32_t chip_tick;   /* receiver tick of the last 0x2c */
    uint32_t tick_sent;   /* last value sent in 00/4 */
    mnld_epoch_t epoch;   /* being received */
    mnld_epoch_t last;    /* last complete epoch */
    gps_eph_builder_t nav[33];
    gps_ephemeris_t eph[33];
    int eph_valid[33];
    unsigned nmea_seq;
    int started;
    int stopping;
    int fix_valid;
    gnss_fix_t fix;
    uint32_t fix_tick_ms;
    uint32_t epochs_closed;   /* 0x2c count; NMEA drops a fix when it stops */
    uint32_t nmea_epochs_seen;
    int nmea_idle;
    pthread_mutex_t lock;
    volatile unsigned rx_count[256]; /* frames received per command id */
    uint32_t rx_frames, tx_frames, decode_errors, dropped;
    uint32_t nmea_writes, tick_count;
} mnld_state_t;

/* mnld_chip.c */
int mnld_chip_power(const mnld_cfg_t *cfg, int on);
int mnld_chip_state(const mnld_cfg_t *cfg, int on);
int mnld_chip_open(mnld_state_t *st);
void mnld_chip_close(mnld_state_t *st);
int mnld_chip_ioctl_probe(mnld_state_t *st);
int mnld_chip_tty_probe(mnld_state_t *st);
int mnld_chip_read_aiding(mnld_state_t *st, uint8_t **image, size_t *image_len);
int mnld_chip_boot_config(mnld_state_t *st, uint32_t elapsed_ms);
int mnld_chip_download(mnld_state_t *st, const uint8_t *image, size_t len);
int mnld_chip_periodic(mnld_state_t *st, int first);
int mnld_chip_burst(mnld_state_t *st);
int mnld_chip_sub(mnld_state_t *st, uint8_t sub, uint32_t arg);
int mnld_chip_simple(mnld_state_t *st, uint8_t cmd, uint8_t b0);
int mnld_chip_send(mnld_state_t *st, uint8_t cmd, const uint8_t *payload,
                   size_t len);
int mnld_chip_read_frame(mnld_state_t *st, int timeout_ms,
                         chip_frame_view_t *view);
void mnld_chip_dispatch(mnld_state_t *st, const chip_frame_view_t *view);
int mnld_chip_state_read(mnld_state_t *st);
int mnld_chip_stop(mnld_state_t *st);
int mnld_chip_wait(mnld_state_t *st, uint8_t cmd, unsigned count, int timeout_ms);

/* mnld_frames.c */
void mnld_nvram_parse(const uint8_t *rec, size_t len, mnld_nvram_t *nv);
int mnld_frag_plan(const uint8_t *img, size_t len, uint16_t *lens, int max);
int mnld_build_cfg(const mnld_tables_t *tab, const mnld_nvram_t *nv, const mnld_chip_t *chip,
                   uint16_t nfrag, uint8_t out[MNLD_CFG_LEN]);
void mnld_build_sub(uint8_t sub, uint32_t arg, uint8_t out[5]);
void mnld_build_time(double utc, int valid, uint8_t out[17]);
int mnld_build_svlist(const mnld_tables_t *tab, const mnld_chip_t *chip, uint8_t out[94]);

/* mnld_nmea.c */
int mnld_nmea_open(mnld_state_t *st);
void mnld_nmea_close(mnld_state_t *st);
int mnld_nmea_emit(mnld_state_t *st, uint32_t elapsed_ms);

/* mnld_hal.c */
int mnld_hal_open(mnld_state_t *st);
void mnld_hal_close(mnld_state_t *st);
int mnld_hal_poll(mnld_state_t *st, int timeout_ms);
int mnld_hal_send(mnld_state_t *st, uint32_t id, const void *body, size_t len);
int mnld_hal_status(mnld_state_t *st, int status);

/* mnld_main.c */
void mnld_log(const mnld_cfg_t *cfg, const char *fmt, ...);

#endif
