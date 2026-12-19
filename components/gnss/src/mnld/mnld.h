// SPDX-License-Identifier: Apache-2.0
//
// mnld: the open GPS daemon of the MT6737T/MT6625L combination, a drop-in for
// the stock /system/xbin/mnld.  It owns /dev/stpgps (the STP GPS channel), the
// legacy /sys/class/gpsdrv/gps/* knobs, the cached navigation data under
// /data/misc/gps, the NMEA pipe /dev/gps that the GPS HAL reads and the two
// sockets the HAL talks to.  SPEC.md sections 7 and 8 are the contract.
//
// The engine behind /dev/stpgps is closed: this daemon speaks its frame
// format (chip_stream.h), reproduces the start-up and the 1 Hz cycle the stock
// daemon was recorded sending, decodes everything the chip sends back, and
// keeps the per-satellite measurements in a table for the PVT core.  The
// measurement units are not recovered yet, so no position is produced: see
// "open questions" in NOTES.md.

#ifndef MNLD_H
#define MNLD_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "chip_stream.h"
#include "ephemeris.h"
#include "pvt.h"

#define MNLD_MAX_SATS 32
#define MNLD_MAX_EPH 32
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
#define MNLD_DOWNLOAD_MAX 1402   /* largest recorded fragment payload */
#define MNLD_TICK_CMD 0x1C
#define MNLD_STOP_CMD 0x05
#define MNLD_STOP_SUB 0x02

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
    int download_max;
    int tick_ms;
    int ticks_max;      /* stop after this many cycles; 0 = run until signalled */
    int rx_buffer;
    /* Measurement scaling.  0 means "units not recovered": the daemon decodes
     * and stores the measurements but builds no observations, so the PVT core
     * is never given made-up ranges. */
    double pseudorange_scale_m;
    double sat_clock_scale_s;
    int verbose;
} mnld_cfg_t;

typedef struct {
    uint8_t channel;      /* 0x29 payload byte 0 */
    uint8_t remap;        /* 0x29 payload byte 1 */
    uint8_t raw[55];
    int seen;
    int ephemeris;        /* index into mnld_state_t.eph, -1 for none */
} mnld_meas_t;

typedef struct {
    int prn;
    int valid;
    gps_ephemeris_t eph;
    gps_how_t how;
} mnld_eph_t;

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
    mnld_meas_t meas[MNLD_MAX_SATS];
    mnld_eph_t eph[MNLD_MAX_EPH];
    unsigned nmea_seq;
    unsigned meas_next;
    int started;
    int stopping;
    int fix_valid;
    gnss_pvt_t pvt;
    pthread_mutex_t lock;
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
int mnld_chip_periodic(mnld_state_t *st, uint32_t elapsed_ms);
int mnld_chip_send(mnld_state_t *st, uint8_t cmd, const uint8_t *payload,
                   size_t len);
int mnld_chip_read_frame(mnld_state_t *st, int timeout_ms,
                         chip_frame_view_t *view);
void mnld_chip_dispatch(mnld_state_t *st, const chip_frame_view_t *view);
int mnld_chip_state_read(mnld_state_t *st);
int mnld_chip_stop(mnld_state_t *st);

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
