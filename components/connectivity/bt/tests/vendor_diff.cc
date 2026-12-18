// SPDX-License-Identifier: Apache-2.0
/*
 * Differential harness for libbt-vendor.so through the generic AOSP HAL.
 *
 *   run32 ... vendor_diff --lib libbt-vendor.so [--cycles N] [--probe-ops]
 *
 * It drives the loaded library as vendor_interface.cc does: dlopen/dlsym,
 * get_local_address, init, POWER_CTRL, USERIAL_OPEN, the H4 transport over
 * the returned fd, FW_CFG, Send's LPM wake, the callback table,
 * HandleIncomingEvent, OnFirmwareConfigured and Close (SPEC.md section 32).
 * Every callback, op return, HAL action and the bytes passed to or from the
 * library are printed in a canonical text form; the shim trace adds what
 * crossed open/read/write/property/NVRAM.  tests/run.sh filters out the
 * implementations' own log lines and compares the two runs.
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <time.h>

#include "../bt_vendor_lib.h"

namespace {

const int kMaxPacket = 1024;
const int kFwWaitMs = 5000;

struct LocalState {
    const char* lib_path;
    int cycles;
    bool probe_ops;
};

LocalState g_opt;

pthread_mutex_t g_trace_lock = PTHREAD_MUTEX_INITIALIZER;

void trace(const char* fmt, ...) {
    va_list ap;
    pthread_mutex_lock(&g_trace_lock);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
    pthread_mutex_unlock(&g_trace_lock);
}

void hex_to(char* out, size_t outlen, const uint8_t* d, size_t n) {
    size_t i, o = 0;
    for (i = 0; i < n && o + 3 < outlen; i++)
        o += (size_t)snprintf(out + o, outlen - o, "%02x", d[i]);
    if (outlen) out[o < outlen ? o : outlen - 1] = 0;
}

/* ------------------------------------------------------------- HAL state */
/* HAL globals: internal_command, lpm wake/timeout.  lpm_timeout_ms is static
 * and persists across Shutdown/Initialize, so it is kept across cycles. */

struct InternalCommand {
    tINT_CMD_CBACK cb;
    uint16_t opcode;
};
InternalCommand g_internal = {NULL, 0};

bool g_lpm_wake_deasserted = true;
uint32_t g_lpm_timeout_ms = 0;
bool g_recent_activity_flag = false;

void* g_handle = NULL;
const bt_vendor_interface_t* g_lib = NULL;
bool g_vendor_interface_live = false;
int g_hal_fd = -1;

bool g_initialized_ok = false;
bool g_initialize_complete_pending = false;
bool g_fw_done = false;
bool g_sco_done = false;
uint8_t g_sco_result = 0xff;
pthread_mutex_t g_wait_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_wait_cond = PTHREAD_COND_INITIALIZER;

void hal_on_firmware_configured(uint8_t result);
void hal_handle_event(const uint8_t* packet, size_t len);

/* --------------------------------------------------------------- callbacks */

void firmware_config_cb(bt_vendor_op_result_t result) {
    trace("cb fwcfg_cb result=%u", (unsigned)result);
    hal_on_firmware_configured((uint8_t)result);
}

void sco_config_cb(bt_vendor_op_result_t result) {
    trace("cb scocfg_cb result=%u", (unsigned)result);
    pthread_mutex_lock(&g_wait_lock);
    g_sco_result = (uint8_t)result;
    g_sco_done = true;
    pthread_cond_broadcast(&g_wait_cond);
    pthread_mutex_unlock(&g_wait_lock);
}

void low_power_mode_cb(bt_vendor_op_result_t result) {
    trace("cb lpm_cb result=%u", (unsigned)result);
}

void sco_audiostate_cb(bt_vendor_op_result_t result) {
    trace("cb audio_state_cb result=%u", (unsigned)result);
}

void* buffer_alloc_cb(int size) {
    void* p = new uint8_t[size];
    trace("cb alloc size=%d", size);
    return p;
}

void buffer_free_cb(void* buffer) {
    trace("cb dealloc");
    delete[] reinterpret_cast<uint8_t*>(buffer);
}

uint8_t transmit_cb(uint16_t opcode, void* buffer, tINT_CMD_CBACK callback);

void epilog_cb(bt_vendor_op_result_t result) {
    trace("cb epilog_cb result=%u", (unsigned)result);
}

void a2dp_offload_cb(bt_vendor_op_result_t result, bt_vendor_opcode_t op, uint8_t av_handle) {
    trace("cb a2dp_offload_cb result=%u op=%d handle=%u", (unsigned)result, (int)op,
          (unsigned)av_handle);
}

const bt_vendor_callbacks_t lib_callbacks = {
        sizeof(lib_callbacks), firmware_config_cb, sco_config_cb,
        low_power_mode_cb,     sco_audiostate_cb,  buffer_alloc_cb,
        buffer_free_cb,        transmit_cb,        epilog_cb,
        a2dp_offload_cb,
};

/* ------------------------------------------------------------ H4/HAL send */

/* H4Protocol::Send with one write per packet. */
int hal_send(uint8_t type, const uint8_t* data, size_t length) {
    uint8_t frame[2048];
    ssize_t ret;

    if (length + 1 > sizeof(frame)) {
        trace("hal_send too_large len=%zu", length);
        return -1;
    }
    frame[0] = type;
    memcpy(&frame[1], data, length);
    ret = write(g_hal_fd, frame, length + 1);
    trace("hal_send type=%u len=%zu -> %d", (unsigned)type, length, (int)ret);
    return (int)ret;
}

/* VendorInterface::Send without the fd watcher thread (synchronous here). */
size_t hal_vendor_send(uint8_t type, const uint8_t* data, size_t length) {
    g_recent_activity_flag = true;
    if (g_lpm_wake_deasserted) {
        trace("hal configure_timeout ms=%u", g_lpm_timeout_ms);
        g_lpm_wake_deasserted = false;
        bt_vendor_lpm_wake_state_t wakeState = BT_VND_LPM_WAKE_ASSERT;
        int rc = g_lib->op(BT_VND_OP_LPM_WAKE_SET_STATE, &wakeState);
        trace("op BT_VND_OP_LPM_WAKE_SET_STATE param=%u -> %d", (unsigned)wakeState, rc);
    }
    {
        ssize_t ret = hal_send(type, data, length);
        return ret < 0 ? 0 : (size_t)ret;
    }
}

/* H4Protocol + HciPacketizer read path: 1 type byte, preamble, payload. */
bool hal_read_exact(void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(g_hal_fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            trace("hal_read error errno=%d", errno);
            return false;
        }
        if (n == 0) {
            trace("hal_read eof");
            return false;
        }
        got += (size_t)n;
    }
    return true;
}

void hal_read_and_dispatch(void) {
    uint8_t type;
    uint8_t preamble[2];
    uint8_t packet[300];
    size_t plen;

    if (!hal_read_exact(&type, 1)) return;
    trace("hal_read type=0x%02x", type);
    if (type != 4) {
        trace("hal_read unimplemented_type=%u", (unsigned)type);
        return;
    }
    if (!hal_read_exact(preamble, 2)) return;
    plen = preamble[1];
    if (plen + 2 > sizeof(packet)) {
        trace("hal_read packet_too_large plen=%zu", plen);
        return;
    }
    memcpy(packet, preamble, 2);
    if (plen > 0 && !hal_read_exact(&packet[2], plen)) return;
    hal_handle_event(packet, 2 + plen);
}

/* Wrap a packet with the HC_BT_HDR header. */
HC_BT_HDR* wrap_packet_and_copy(uint16_t event, const uint8_t* data, size_t len) {
    size_t size = len + sizeof(HC_BT_HDR);
    uint8_t* mem = new uint8_t[size];
    HC_BT_HDR* p = reinterpret_cast<HC_BT_HDR*>(mem);
    p->offset = 0;
    p->len = (uint16_t)len;
    p->layer_specific = 0;
    p->event = event;
    memcpy(p->data, data, len);
    return p;
}

/* Match a command-complete event to the pending internal command. */
bool internal_command_event_match(const uint8_t* packet, size_t len) {
    uint8_t event_code;
    size_t opcode_offset;
    uint16_t opcode;

    if (len < 1) return false;
    event_code = packet[0];
    if (event_code != 0x0e) {
        trace("hal internal_event_unhandled type=0x%02x", event_code);
        return false;
    }
    opcode_offset = 2 + 1; /* HCI_EVENT_PREAMBLE_SIZE + num packets */
    if (len < opcode_offset + 2) return false;
    opcode = (uint16_t)(packet[opcode_offset] | (packet[opcode_offset + 1] << 8));
    return opcode == g_internal.opcode;
}

/* Forward an event to the pending internal command or the stack. */
void hal_handle_event(const uint8_t* packet, size_t len) {
    if (g_internal.cb != NULL && internal_command_event_match(packet, len)) {
        HC_BT_HDR* bt_hdr = wrap_packet_and_copy(4, packet, len);
        tINT_CMD_CBACK saved_cb = g_internal.cb;
        g_internal.cb = NULL;
        trace("hal event_to_internal_command opcode=0x%04x len=%zu", (unsigned)g_internal.opcode,
              len);
        saved_cb(bt_hdr);
    } else {
        char hex[2 * kMaxPacket + 8];
        hex_to(hex, sizeof(hex), packet, len);
        trace("hal event_to_stack len=%zu %s", len, hex);
    }
}

/* transmit_cb: save the callback, send, then read the reply synchronously. */
uint8_t transmit_cb(uint16_t opcode, void* buffer, tINT_CMD_CBACK callback) {
    HC_BT_HDR* bt_hdr = reinterpret_cast<HC_BT_HDR*>(buffer);
    char hex[2 * kMaxPacket + 8];

    hex_to(hex, sizeof(hex), bt_hdr->data, bt_hdr->len);
    trace("cb xmit_cb opcode=0x%04x len=%u data=%s", (unsigned)opcode, (unsigned)bt_hdr->len, hex);
    g_internal.cb = callback;
    g_internal.opcode = opcode;
    trace("hal internal_command opcode=0x%04x", (unsigned)opcode);
    hal_vendor_send(1, bt_hdr->data, bt_hdr->len);
    delete[] reinterpret_cast<uint8_t*>(buffer);
    /* The real fs-watcher thread would have read the answer asynchronously;
     * reading here keeps the same syscall and callback order and is
     * reproducible. */
    hal_read_and_dispatch();
    return 1;
}

/* OnFirmwareConfigured. */
void hal_on_firmware_configured(uint8_t result) {
    trace("hal OnFirmwareConfigured result=%u", (unsigned)result);
    if (g_initialize_complete_pending) {
        g_initialize_complete_pending = false;
        g_initialized_ok = (result == 0);
        trace("hal initializationComplete success=%d", g_initialized_ok ? 1 : 0);
    }
    {
        uint32_t timeout = 0;
        int rc = g_lib->op(BT_VND_OP_GET_LPM_IDLE_TIMEOUT, &timeout);
        g_lpm_timeout_ms = timeout;
        trace("op BT_VND_OP_GET_LPM_IDLE_TIMEOUT param=%u -> %d", (unsigned)timeout, rc);
    }
    trace("hal lpm_timeout_ms %u", (unsigned)g_lpm_timeout_ms);
    {
        bt_vendor_lpm_mode_t mode = BT_VND_LPM_ENABLE;
        int rc = g_lib->op(BT_VND_OP_LPM_SET_MODE, &mode);
        trace("op BT_VND_OP_LPM_SET_MODE param=%u -> %d", (unsigned)mode, rc);
    }
    trace("hal configure_timeout ms=%u", (unsigned)g_lpm_timeout_ms);

    pthread_mutex_lock(&g_wait_lock);
    g_fw_done = true;
    pthread_cond_broadcast(&g_wait_cond);
    pthread_mutex_unlock(&g_wait_lock);
}

/* Local address from the standard properties (bluetooth_address.cc). */
bool string_to_bytes(const char* addr_str, uint8_t* addr) {
    char trailing = 0;
    if (addr_str == NULL) return false;
    if (strnlen(addr_str, 17) != 17) return false;
    return sscanf(addr_str, "%02hhx:%02hhx:%02hhx:%02hhx:%02hhx:%02hhx%1c", &addr[0], &addr[1],
                  &addr[2], &addr[3], &addr[4], &addr[5], &trailing) == 6;
}

extern "C" int property_get(const char* key, char* value, const char* default_value);

bool get_local_address(uint8_t* local_addr) {
    char property[128] = {0};

    if (property_get("ro.bt.bdaddr_path", property, NULL) > 0 && property[0]) {
        trace("hal bdaddr_path %s", property);
        int fd = open(property, O_RDONLY);
        if (fd != -1) {
            char address[18] = {0};
            ssize_t n = read(fd, address, 17);
            trace("hal bdaddr_read %d", (int)n);
            close(fd);
            address[17] = '\0';
            if (string_to_bytes(address, local_addr)) {
                char hex[16];
                hex_to(hex, sizeof(hex), local_addr, 6);
                trace("hal local_bda %s", hex);
                return true;
            }
            trace("hal bdaddr_invalid");
        }
    }
    if (property_get("ro.boot.btmacaddr", property, NULL) > 0 &&
        string_to_bytes(property, local_addr)) {
        char hex[16];
        hex_to(hex, sizeof(hex), local_addr, 6);
        trace("hal local_bda %s", hex);
        return true;
    }
    if (property_get("persist.service.bdroid.bdaddr", property, NULL) > 0 &&
        string_to_bytes(property, local_addr)) {
        char hex[16];
        hex_to(hex, sizeof(hex), local_addr, 6);
        trace("hal local_bda %s", hex);
        return true;
    }
    return false;
}

/* HAL initialize: dlopen, init, POWER_CTRL, USERIAL_OPEN, FW_CFG. */
bool hal_initialize(void) {
    uint8_t local_bda[6];
    int status;
    int power_state;
    int fd_list[CH_MAX];
    int fd_count;
    int i;

    if (g_vendor_interface_live) {
        trace("hal initialize_rejected already_live");
        return false;
    }
    g_vendor_interface_live = true;
    g_initialize_complete_pending = true;
    g_initialized_ok = false;
    g_internal.cb = NULL;
    g_internal.opcode = 0;

    {
        const char* base = strrchr(g_opt.lib_path, '/');
        trace("hal dlopen %s", base ? base + 1 : g_opt.lib_path);
    }
    g_handle = dlopen(g_opt.lib_path, RTLD_NOW);
    if (!g_handle) {
        trace("hal dlopen_failed %s", dlerror());
        return false;
    }
    g_lib = reinterpret_cast<const bt_vendor_interface_t*>(
            dlsym(g_handle, "BLUETOOTH_VENDOR_LIB_INTERFACE"));
    if (!g_lib) {
        trace("hal dlsym_failed %s", dlerror());
        return false;
    }
    trace("hal interface size=%zu", g_lib->size);

    if (!get_local_address(local_bda)) {
        trace("hal fatal_no_bluetooth_address");
        return false;
    }
    status = g_lib->init(&lib_callbacks, local_bda);
    trace("hal init status=%d", status);
    if (status) {
        trace("hal unable_to_initialize_vendor_library status=%d", status);
        return false;
    }
    trace("hal vendor_library_loaded");

    power_state = BT_VND_PWR_ON;
    trace("hal op BT_VND_OP_POWER_CTRL param=%d", power_state);
    status = g_lib->op(BT_VND_OP_POWER_CTRL, &power_state);
    trace("op BT_VND_OP_POWER_CTRL -> %d", status);

    memset(fd_list, 0, sizeof(fd_list));
    trace("hal op BT_VND_OP_USERIAL_OPEN");
    fd_count = g_lib->op(BT_VND_OP_USERIAL_OPEN, &fd_list);
    trace("op BT_VND_OP_USERIAL_OPEN -> %d fd0=%d", fd_count, fd_list[0]);
    if (fd_count < 1 || fd_count > CH_MAX - 1) {
        trace("hal invalid_fd_count %d", fd_count);
        return false;
    }
    for (i = 0; i < fd_count; i++) {
        if (fd_list[i] == -1) {
            trace("hal invalid_fd %d", fd_list[i]);
            return false;
        }
    }
    if (fd_count != 1) {
        trace("hal mct_not_supported fd_count=%d", fd_count);
        return false;
    }
    g_hal_fd = fd_list[0];

    g_lpm_wake_deasserted = true;

    trace("hal op BT_VND_OP_FW_CFG");
    status = g_lib->op(BT_VND_OP_FW_CFG, NULL);
    trace("op BT_VND_OP_FW_CFG -> %d", status);
    return true;
}

/* HAL shutdown: LPM off, USERIAL_CLOSE, POWER_CTRL off, cleanup. */
void hal_shutdown(void) {
    trace("hal Shutdown");
    if (g_lib != NULL) {
        bt_vendor_lpm_mode_t mode = BT_VND_LPM_DISABLE;
        int rc = g_lib->op(BT_VND_OP_LPM_SET_MODE, &mode);
        trace("op BT_VND_OP_LPM_SET_MODE param=%u -> %d", (unsigned)mode, rc);
    }
    g_hal_fd = -1;
    if (g_lib != NULL) {
        int rc = g_lib->op(BT_VND_OP_USERIAL_CLOSE, NULL);
        trace("op BT_VND_OP_USERIAL_CLOSE -> %d", rc);
        int power_state = BT_VND_PWR_OFF;
        rc = g_lib->op(BT_VND_OP_POWER_CTRL, &power_state);
        trace("op BT_VND_OP_POWER_CTRL param=%d -> %d", power_state, rc);
        g_lib->cleanup();
        trace("hal cleanup_done");
        g_lib = NULL;
    }
    if (g_handle != NULL) {
        dlclose(g_handle);
        g_handle = NULL;
        trace("hal dlclose");
    }
    g_vendor_interface_live = false;
}

bool wait_flag(bool* flag, int timeout_ms, const char* what) {
    struct timespec deadline;
    int rc = 0;

    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeout_ms / 1000;
    deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g_wait_lock);
    while (!*flag && rc == 0) rc = pthread_cond_timedwait(&g_wait_cond, &g_wait_lock, &deadline);
    bool ok = *flag;
    pthread_mutex_unlock(&g_wait_lock);
    if (!ok) trace("hal wait_timeout what=%s ms=%d", what, timeout_ms);
    return ok;
}

/* Probe the ops the HAL never calls (SCO_CFG, EPILOG, audio/A2DP/unknown),
 * kept out of the normal sequence so those cases stay HAL-driven. */
void probe_unused_ops(void) {
    int rc;
    uint8_t mode = BT_VND_LPM_ENABLE;
    uint8_t state = 0;
    uint8_t op8[8] = {0};
    uint8_t a2dp[32];
    int pwr = BT_VND_PWR_ON;

    memset(a2dp, 0, sizeof(a2dp));
    trace("probe SCO_CFG");
    rc = g_lib->op(BT_VND_OP_SCO_CFG, NULL);
    trace("op BT_VND_OP_SCO_CFG -> %d", rc);
    if (wait_flag(&g_sco_done, 2000, "scocfg_cb")) {
        trace("probe scocfg_done result=%u", (unsigned)g_sco_result);
        /* Let the stock SCO worker leave its callback before cleanup. */
        usleep(50000);
    }

    trace("probe EPILOG");
    rc = g_lib->op(BT_VND_OP_EPILOG, NULL);
    trace("op BT_VND_OP_EPILOG -> %d", rc);

    trace("probe LPM/audio/a2dp");
    rc = g_lib->op(BT_VND_OP_LPM_SET_MODE, &mode);
    trace("op BT_VND_OP_LPM_SET_MODE param=%u -> %d", (unsigned)mode, rc);
    rc = g_lib->op(BT_VND_OP_LPM_WAKE_SET_STATE, &state);
    trace("op BT_VND_OP_LPM_WAKE_SET_STATE param=%u -> %d", (unsigned)state, rc);
    rc = g_lib->op(BT_VND_OP_SET_AUDIO_STATE, op8);
    trace("op BT_VND_OP_SET_AUDIO_STATE -> %d", rc);
    rc = g_lib->op(BT_VND_OP_A2DP_OFFLOAD_START, a2dp);
    trace("op BT_VND_OP_A2DP_OFFLOAD_START -> %d", rc);
    rc = g_lib->op(BT_VND_OP_A2DP_OFFLOAD_STOP, a2dp);
    trace("op BT_VND_OP_A2DP_OFFLOAD_STOP -> %d", rc);
    rc = g_lib->op((bt_vendor_opcode_t)99, &pwr);
    trace("op unknown=99 -> %d", rc);
}

}  // namespace

int main(int argc, char** argv) {
    int i;
    int cycle;
    int failures = 0;

    g_opt.lib_path = NULL;
    g_opt.cycles = 1;
    g_opt.probe_ops = false;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--lib") && i + 1 < argc)
            g_opt.lib_path = argv[++i];
        else if (!strcmp(argv[i], "--cycles") && i + 1 < argc)
            g_opt.cycles = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--probe-ops"))
            g_opt.probe_ops = true;
    }
    if (g_opt.lib_path == NULL) {
        fprintf(stderr, "usage: %s --lib <path> [--cycles N] [--probe-ops]\n", argv[0]);
        return 64;
    }
    bool probe = g_opt.probe_ops;

    for (cycle = 0; cycle < g_opt.cycles; cycle++) {
        bool waited;
        bool ok;

        trace("cycle %d", cycle + 1);
        pthread_mutex_lock(&g_wait_lock);
        g_fw_done = false;
        g_initialized_ok = false;
        g_sco_done = false;
        g_sco_result = 0xff;
        pthread_mutex_unlock(&g_wait_lock);

        if (!hal_initialize()) {
            trace("cycle_result initialize_failed");
            failures++;
            if (g_handle) {
                dlclose(g_handle);
                g_handle = NULL;
            }
            g_lib = NULL;
            g_vendor_interface_live = false;
            break;
        }
        waited = wait_flag(&g_fw_done, kFwWaitMs, "fwcfg_cb");
        ok = waited && g_initialized_ok;
        trace("cycle_result fw_done=%d init_ok=%d", waited ? 1 : 0, ok ? 1 : 0);
        if (!waited) failures++;
        /* Let the worker leave Finish()/Run() before Shutdown dlcloses. */
        usleep(50000);
        if (probe) probe_unused_ops();
        hal_shutdown();
    }
    fflush(stdout);
    return failures ? 1 : 0;
}
