// SPDX-License-Identifier: Apache-2.0
/*
 * Differential test for the Bluetooth vendor initialisation.
 *
 *   run32 ... hci_diff --impl blob --scen <scenario>
 *   run32 ... hci_diff --impl new  --scen <scenario>
 *
 * Both runs see the same fake controller: fakewcn.c turns the STP device into
 * an H4 device, answering in pieces or staying silent as the scenario says.
 * The stock library builds HC_BT_HDR frames and calls callbacks->xmit_cb, so
 * this harness plays the stack and writes the frame; the replacement writes
 * through its own transport.  The compared result is the bytes each writes to
 * the device.  The scenario comes from $FWCN_SCEN.
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <pthread.h>
#include <time.h>

#include "../bt_radio.h"
#include "../bt_session.h"

/* ---------------------------------------------------------------- outcomes */
/* 0: the firmware configuration reported success
 * 1: it reported failure
 * 2: it was still waiting when the harness gave up (the stock library waits
 *    for ever; the replacement has a bound and reports failure)
 * 3: the device could not be opened at all
 */
enum { kOk = 0, kFailed = 1, kPending = 2, kNoDevice = 3 };

static const int kHarnessWaitMs = 3000;

/* ------------------------------------------------------------ stock driver */
/* bt_vendor_callbacks_t offsets on ILP32: size 0, fwcfg_cb 4, scocfg_cb 8,
 * lpm_cb 12, audio_state_cb 16, alloc 20, dealloc 24, xmit_cb 28, epilog_cb 32,
 * a2dp_offload_cb 36 (SPEC.md section 28). */
struct HC_BT_HDR {
    uint16_t event;
    uint16_t len;
    uint16_t offset;
    uint16_t layer_specific;
    uint8_t data[];
};

typedef void (*tINT_CMD_CBACK)(void* p_evt);

struct bt_vendor_callbacks_t {
    size_t size;
    void (*fwcfg_cb)(uint8_t result);
    void (*scocfg_cb)(uint8_t result);
    void (*lpm_cb)(void);
    void (*audio_state_cb)(uint8_t state);
    void* (*alloc)(int size);
    void (*dealloc)(void* p);
    uint8_t (*xmit_cb)(uint16_t opcode, void* p_buf, tINT_CMD_CBACK cback);
    void (*epilog_cb)(uint8_t result);
    void (*a2dp_offload_cb)(void);
};

static int g_fd = -1;
static volatile int g_fw_done;
static volatile uint8_t g_fw_result;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;

static void fwcfg_cb(uint8_t result) {
    pthread_mutex_lock(&g_lock);
    g_fw_result = result;
    g_fw_done = 1;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

static void scocfg_cb(uint8_t result) {
    (void)result;
}
static void lpm_cb(void) {}
static void audio_state_cb(uint8_t state) {
    (void)state;
}
static void* alloc_cb(int size) {
    return new uint8_t[size];
}
static void dealloc_cb(void* p) {
    delete[] static_cast<uint8_t*>(p);
}
static void epilog_cb(uint8_t result) {
    (void)result;
}
static void a2dp_offload_cb(void) {}

/* Read one complete H4 event from the device, the way the stack would. */
static int read_event_body(uint8_t* body, size_t max, size_t* body_len) {
    uint8_t buf[600];
    size_t have = 0;
    int waited_ms = 0;

    while (waited_ms < 500) {
        ssize_t n = read(g_fd, &buf[have], sizeof(buf) - have);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) {
                usleep(1000);
                waited_ms++;
                continue;
            }
            return -1;
        }
        have += (size_t)n;
        if (have >= 3 && buf[0] == 0x04) {
            size_t plen = buf[2];
            if (have >= 3 + plen) {
                if (2 + plen > max) return -1;
                memcpy(body, &buf[1], 2 + plen); /* code, plen, params */
                *body_len = 2 + plen;
                return 0;
            }
        }
        usleep(1000);
        waited_ms++;
    }
    return -1;
}

/* The stack side of the stock command path. */
static uint8_t xmit_cb(uint16_t opcode, void* p_buf, tINT_CMD_CBACK cback) {
    HC_BT_HDR* hdr = static_cast<HC_BT_HDR*>(p_buf);
    uint8_t frame[300];
    uint8_t body[300];
    size_t body_len = 0;

    if (hdr->len + 1 > sizeof(frame)) return 0;
    frame[0] = 0x01; /* H4: command */
    memcpy(&frame[1], hdr->data, hdr->len);
    if (write(g_fd, frame, hdr->len + 1) != (ssize_t)(hdr->len + 1)) return 0;

    if (read_event_body(body, sizeof(body), &body_len) != 0)
        return 1; /* sent, but this controller is not answering */

    HC_BT_HDR* evt = reinterpret_cast<HC_BT_HDR*>(new uint8_t[8 + body_len]);
    evt->event = 0x1000; /* MSG_HC_TO_STACK_HCI_EVT */
    evt->len = (uint16_t)body_len;
    evt->offset = 0;
    evt->layer_specific = 0;
    memcpy(evt->data, body, body_len);
    (void)opcode;
    cback(evt);
    return 1;
}

static struct bt_vendor_callbacks_t g_cbs = {
        sizeof(struct bt_vendor_callbacks_t),
        fwcfg_cb,
        scocfg_cb,
        lpm_cb,
        audio_state_cb,
        alloc_cb,
        dealloc_cb,
        xmit_cb,
        epilog_cb,
        a2dp_offload_cb,
};

static int run_blob(void) {
    typedef void (*set_cbs_fn)(struct bt_vendor_callbacks_t*);
    typedef int (*init_uart_fn)(void);
    typedef int (*fw_cfg_fn)(void);
    typedef void (*close_uart_fn)(void);

    void* h = dlopen("/system/lib/libbluetooth_mtk.so", RTLD_NOW);
    if (h == NULL) {
        printf("error=dlopen %s\n", dlerror());
        return kNoDevice;
    }
    set_cbs_fn set_cbs = (set_cbs_fn)dlsym(h, "set_callbacks");
    init_uart_fn init_uart = (init_uart_fn)dlsym(h, "init_uart");
    fw_cfg_fn mtk_fw_cfg = (fw_cfg_fn)dlsym(h, "mtk_fw_cfg");
    close_uart_fn close_uart = (close_uart_fn)dlsym(h, "close_uart");
    if (!set_cbs || !init_uart || !mtk_fw_cfg) {
        printf("error=dlsym\n");
        return kNoDevice;
    }

    g_fd = init_uart();
    if (g_fd < 0) {
        printf("error=device\n");
        return kNoDevice;
    }
    set_cbs(&g_cbs);
    if (mtk_fw_cfg() < 0) {
        printf("error=fw_cfg\n");
        return kNoDevice;
    }

    /* The stock library waits for its completion for ever; bound it here. */
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += kHarnessWaitMs / 1000;
    pthread_mutex_lock(&g_lock);
    while (!g_fw_done) {
        if (pthread_cond_timedwait(&g_cond, &g_lock, &deadline) != 0) break;
    }
    int done = g_fw_done;
    uint8_t result = g_fw_result;
    pthread_mutex_unlock(&g_lock);

    if (close_uart) close_uart();

    printf("harness=blob\n");
    if (!done) {
        printf("result=%d\n", kPending);
        return kPending;
    }
    printf("result=%d\n", result == 0 ? kOk : kFailed);
    return result == 0 ? kOk : kFailed;
}

/* -------------------------------------------------------------- new driver */

class Sink : public connbt::EventSink {
  public:
    Sink() : done(false), ok(false), events(0) {}
    void OnHciEvent(const uint8_t* pkt, size_t len) override {
        (void)pkt;
        (void)len;
        events++;
    }
    void OnAclData(const uint8_t* pkt, size_t len) override {
        (void)pkt;
        (void)len;
    }
    void OnScoData(const uint8_t* pkt, size_t len) override {
        (void)pkt;
        (void)len;
    }
    void OnFirmwareConfigured(bool success) override {
        pthread_mutex_lock(&g_lock);
        done = true;
        ok = success;
        pthread_cond_broadcast(&g_cond);
        pthread_mutex_unlock(&g_lock);
    }
    bool done;
    bool ok;
    int events;
};

static int run_new(void) {
    Sink sink;
    connbt::Session session;

    printf("harness=new\n");
    if (!session.Open(&sink)) {
        printf("result=%d\n", kNoDevice);
        return kNoDevice;
    }
    session.StartFirmwareConfig();

    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += kHarnessWaitMs / 1000;
    pthread_mutex_lock(&g_lock);
    while (!sink.done) {
        if (pthread_cond_timedwait(&g_cond, &g_lock, &deadline) != 0) break;
    }
    bool done = sink.done;
    bool ok = sink.ok;
    pthread_mutex_unlock(&g_lock);

    int rc;
    if (!done) {
        printf("result=%d\n", kPending);
        rc = kPending;
    } else {
        printf("result=%d\n", ok ? kOk : kFailed);
        rc = ok ? kOk : kFailed;
    }
    session.Close();
    fflush(stdout);
    return rc;
}

int main(int argc, char** argv) {
    const char* impl = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--impl") && i + 1 < argc) impl = argv[++i];
    }
    if (impl == NULL) {
        fprintf(stderr, "usage: %s --impl blob|new\n", argv[0]);
        return 64;
    }
    if (!strcmp(impl, "blob")) return run_blob();
    if (!strcmp(impl, "new")) return run_new();
    fprintf(stderr, "unknown impl %s\n", impl);
    return 64;
}
