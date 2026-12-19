// SPDX-License-Identifier: Apache-2.0
//
// mnld main: the order in which the daemon does things, taken from a recording
// of the stock daemon on the phone (SPEC.md section 7.1):
//
//   pwrctl "2"
//   NVRAM 52-byte GPS record, 16-byte calibration block
//   open /dev/stpgps, ioctls 11, 10, 9
//   open /dev/gps
//   cached navigation data (ARC.BIN, mtkgps.dat, cache.dat), state "2"
//   tty probe, start-up configuration frame, engine download
//   stop subcommand, then the 1 Hz frame group, NMEA and the HAL socket
//
// Shutdown reverses it: stop subcommand, close /dev/gps, close /dev/stpgps,
// pwrctl "0", state "0", last HAL message.

#include "mnld.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "mtkoss_config.h"

static volatile sig_atomic_t g_stop;

void mnld_log(const mnld_cfg_t *cfg, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (!cfg || cfg->verbose) {
        fprintf(stderr, "mnld: ");
        vfprintf(stderr, fmt, ap);
        fprintf(stderr, "\n");
    }
    va_end(ap);
}

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static uint32_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)(tv.tv_sec * 1000u + (uint32_t)(tv.tv_usec / 1000));
}

static void config_load(mnld_cfg_t *cfg, const char *conf_path)
{
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->chip_dev, sizeof(cfg->chip_dev), "/dev/stpgps");
    snprintf(cfg->nmea_dev, sizeof(cfg->nmea_dev), "/dev/gps");
    snprintf(cfg->pwrctl, sizeof(cfg->pwrctl),
             "/sys/class/gpsdrv/gps/pwrctl");
    snprintf(cfg->state, sizeof(cfg->state), "/sys/class/gpsdrv/gps/state");
    snprintf(cfg->nvram_file, sizeof(cfg->nvram_file),
             "/data/nvram/APCFG/APRDEB/GPS");
    snprintf(cfg->calib_file, sizeof(cfg->calib_file),
             "/data/nvram/md/NVRAM/CALIBRAT/EL6N_000");
    snprintf(cfg->gps_dir, sizeof(cfg->gps_dir), "/data/misc/gps");
    snprintf(cfg->sock_dir, sizeof(cfg->sock_dir), "/data/gps_mnl");
    snprintf(cfg->agps_dir, sizeof(cfg->agps_dir), "/data/agps_supl");
    cfg->download_max = MNLD_DOWNLOAD_MAX;
    cfg->tick_ms = 1000;
    cfg->rx_buffer = 512;

    struct mtkoss_config *c =
        conf_path ? mtkoss_config_load_path(conf_path) : mtkoss_config_load("gnss");
    if (!c)
        return;
    const char *s;
    if ((s = mtkoss_config_str(c, "chip.dev", NULL)))
        snprintf(cfg->chip_dev, sizeof(cfg->chip_dev), "%s", s);
    if ((s = mtkoss_config_str(c, "nmea.dev", NULL)))
        snprintf(cfg->nmea_dev, sizeof(cfg->nmea_dev), "%s", s);
    if ((s = mtkoss_config_str(c, "chip.pwrctl", NULL)))
        snprintf(cfg->pwrctl, sizeof(cfg->pwrctl), "%s", s);
    if ((s = mtkoss_config_str(c, "chip.state", NULL)))
        snprintf(cfg->state, sizeof(cfg->state), "%s", s);
    if ((s = mtkoss_config_str(c, "chip.nvram", NULL)))
        snprintf(cfg->nvram_file, sizeof(cfg->nvram_file), "%s", s);
    if ((s = mtkoss_config_str(c, "chip.calib", NULL)))
        snprintf(cfg->calib_file, sizeof(cfg->calib_file), "%s", s);
    if ((s = mtkoss_config_str(c, "data.dir", NULL)))
        snprintf(cfg->gps_dir, sizeof(cfg->gps_dir), "%s", s);
    if ((s = mtkoss_config_str(c, "hal.socket_dir", NULL)))
        snprintf(cfg->sock_dir, sizeof(cfg->sock_dir), "%s", s);
    if ((s = mtkoss_config_str(c, "agps.socket_dir", NULL)))
        snprintf(cfg->agps_dir, sizeof(cfg->agps_dir), "%s", s);
    if ((s = mtkoss_config_str(c, "chip.download_file", NULL)))
        snprintf(cfg->download_file, sizeof(cfg->download_file), "%s", s);
    cfg->download_max = (int)mtkoss_config_int(c, "chip.download_max", 1402);
    cfg->tick_ms = (int)mtkoss_config_int(c, "chip.tick_ms", 1000);
    cfg->ticks_max = (int)mtkoss_config_int(c, "chip.ticks_max", 0);
    cfg->rx_buffer = (int)mtkoss_config_int(c, "chip.rx_buffer", 512);
    cfg->verbose = mtkoss_config_bool(c, "log.verbose", 1);
    mtkoss_config_free(c);
}

/* The three cached-data files the stock daemon reads before the chip comes up.
 * The open daemon reads them for their presence and size only: it does not
 * decode the cached navigation model, and it does not rewrite them (a
 * deliberate difference, SPEC.md section 9). */
static void aiding_read(const mnld_cfg_t *cfg)
{
    static const struct {
        const char *name;
        size_t sizes[3];
        int count;
    } files[] = {
        {"ARC.BIN", {4, 44, 16}, 3},
        {"mtkgps.dat", {0}, 1},
        {"cache.dat", {0}, 1},
    };
    char path[MNLD_PATH_MAX * 2];
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", cfg->gps_dir, files[i].name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            mnld_log(cfg, "aiding: %s: %s", files[i].name, strerror(errno));
            continue;
        }
        size_t total = 0;
        for (int k = 0; k < files[i].count; k++) {
            uint8_t buf[4096];
            size_t want = files[i].sizes[k] ? files[i].sizes[k] : sizeof(buf);
            if (want > sizeof(buf))
                want = sizeof(buf);
            ssize_t n = read(fd, buf, want);
            if (n <= 0)
                break;
            total += (size_t)n;
        }
        close(fd);
        mnld_log(cfg, "aiding: %s: %zu bytes read", files[i].name, total);
    }
}

static void save_cached(const mnld_cfg_t *cfg)
{
    /* Stock rewrites mtkgps.dat and cache.dat here; this daemon has no fresh
     * model to write and leaves the previous contents alone. */
    mnld_log(cfg, "aiding: cached data left untouched");
}

struct rx_arg {
    mnld_state_t *st;
};

static void *rx_thread(void *arg)
{
    struct rx_arg *a = arg;
    mnld_state_t *st = a->st;
    while (!g_stop && !st->stopping) {
        chip_frame_view_t view;
        int r = mnld_chip_read_frame(st, 200, &view);
        if (r < 0)
            break;
        if (r == 0)
            continue;
        mnld_chip_dispatch(st, &view);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    mnld_state_t st;
    memset(&st, 0, sizeof(st));
    st.chip_fd = st.nmea_fd = st.hal_fd = st.hal_peer = st.agps_fd = -1;
    pthread_mutex_init(&st.lock, NULL);

    const char *conf = NULL;
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--config") == 0) &&
            i + 1 < argc)
            conf = argv[++i];
        else if (strcmp(argv[i], "-q") == 0)
            st.cfg.verbose = 0;
    }
    config_load(&st.cfg, conf);
    if (argc > 1 && strcmp(argv[argc - 1], "-q") == 0)
        st.cfg.verbose = 0;

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    setvbuf(stderr, NULL, _IOLBF, 0);

    uint32_t t0 = now_ms();

    /* 1. power on. */
    if (mnld_chip_power(&st.cfg, 1) != 0)
        mnld_log(&st.cfg, "power: %s: %s", st.cfg.pwrctl, strerror(errno));

    /* 2. sockets towards the HAL, so a HAL that starts first is not lost. */
    if (mnld_hal_open(&st) != 0)
        return 1;

    /* 3. NVRAM record, calibration block and the engine image, all before the
     * device is opened, which is the recorded order. */
    uint8_t *image = NULL;
    size_t image_len = 0;
    mnld_chip_read_aiding(&st, &image, &image_len);

    /* 4. device nodes and cached data. */
    if (mnld_chip_open(&st) != 0) {
        mnld_log(&st.cfg, "chip: %s: %s", st.cfg.chip_dev, strerror(errno));
        mnld_hal_close(&st);
        return 1;
    }
    mnld_chip_ioctl_probe(&st);
    if (mnld_nmea_open(&st) != 0) {
        mnld_chip_close(&st);
        mnld_hal_close(&st);
        return 1;
    }
    aiding_read(&st.cfg);
    if (mnld_chip_state(&st.cfg, 1) != 0)
        mnld_log(&st.cfg, "state: %s: %s", st.cfg.state, strerror(errno));

    mnld_log(&st.cfg, "start-up: %u ms", now_ms() - t0);

    /* 5. the chip conversation, in the recorded order: probe, the start-up
     * configuration frame, probe, the engine download, probe, the subcommand. */
    mnld_chip_tty_probe(&st);
    mnld_chip_boot_config(&st, now_ms() - t0);
    mnld_chip_tty_probe(&st);
    if (image) {
        mnld_log(&st.cfg, "download: %zu bytes in %zu-byte fragments", image_len,
                 (size_t)st.cfg.download_max);
        mnld_chip_download(&st, image, image_len);
        free(image);
    } else {
        mnld_log(&st.cfg, "download: no image configured, skipped");
    }
    mnld_chip_tty_probe(&st);
    {
        /* The stop-subcommand frame the recording sends right after the
         * download (0x05, five payload bytes, contents not recovered). */
        uint8_t sub[5] = {0, 0, 0, 0, 0};
        mnld_chip_send(&st, 0x05, sub, sizeof(sub));
    }

    /* From here on the chip obfuscates every payload (libmnl stops skipping
     * func_958e once the download is done, SPEC.md 5.5). */
    st.rx_obfuscated = 1;
    pthread_t rx;
    struct rx_arg ra = {&st};
    pthread_create(&rx, NULL, rx_thread, &ra);

    uint32_t next_tick = now_ms();
    while (!g_stop) {
        uint32_t now = now_ms();
        if ((int32_t)(now - next_tick) >= 0) {
            /* One cycle, in the recorded order: frame group, NMEA to the HAL,
             * state attribute read back. */
            mnld_chip_periodic(&st, now - t0);
            mnld_nmea_emit(&st, now - t0);
            mnld_chip_state_read(&st);
            next_tick += (uint32_t)st.cfg.tick_ms;
        }
        if (mnld_hal_poll(&st, 20) < 0)
            break;
        if (st.cfg.ticks_max && st.tick_count >= (uint32_t)st.cfg.ticks_max)
            break;
    }

    /* HAL messages still queued are handled before the shutdown, so a slow
     * cycle cannot drop them. */
    while (mnld_hal_poll(&st, 0) > 0) {
    }

    /* 5. shutdown, in the recorded order. */
    mnld_log(&st.cfg, "stopping");
    st.stopping = 1;
    mnld_chip_stop(&st);
    save_cached(&st.cfg);
    mnld_nmea_close(&st);
    mnld_chip_close(&st);
    mnld_chip_power(&st.cfg, 0);
    mnld_chip_state(&st.cfg, 0);
    mnld_hal_status(&st, 2);
    mnld_hal_close(&st);
    pthread_join(rx, NULL);

    mnld_log(&st.cfg,
             "stats: rx=%u tx=%u decode_errors=%u nmea=%u ticks=%u dropped=%u",
             st.rx_frames, st.tx_frames, st.decode_errors, st.nmea_writes,
             st.tick_count, st.dropped);
    return 0;
}
