// SPDX-License-Identifier: Apache-2.0
/*
 * libbt-vendor: the vendor library the generic AOSP Bluetooth HAL dlopens and
 * drives through BLUETOOTH_VENDOR_LIB_INTERFACE.  It folds the vendor core
 * from bt_radio.cc into one library; SPEC.md sections 28-35 give the
 * interface, the HAL call sequence and the dependencies.
 */

#include "bt_vendor_lib.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#include <connectivity.h>

#include "bt_radio.h"

namespace {

/* Stock init_uart mode (0x902): one attempt, no retry, no O_CLOEXEC. */
const char kDevice[] = CONNECTIVITY_STP_BT_DEV;
const int kOpenFlags = O_RDWR | O_NOCTTY | O_NONBLOCK;

/* BT_VND_OP_GET_LPM_IDLE_TIMEOUT value (SPEC.md section 30). */
const uint32_t kLpmIdleTimeoutMs = 5000;

pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;
const bt_vendor_callbacks_t* g_cbs = NULL;
connbt::Sequencer* g_seq = NULL;
int g_fd = -1;
bool g_cleaning = false;
pthread_t g_sco_thread;
bool g_sco_thread_valid = false;

void CommandCompleteCallback(void* p_mem);

/* The sequencer talks to the HAL through the bt_vendor_callbacks_t, not to
 * the fd directly: the generic HAL owns the H4 framing and the reader. */
class CallbackTransport : public connbt::Transport {
  public:
    size_t WriteCommand(const connbt::Command& cmd) override {
        const bt_vendor_callbacks_t* cbs;

        pthread_mutex_lock(&g_state_lock);
        cbs = g_cbs;
        pthread_mutex_unlock(&g_state_lock);
        if (cbs == NULL || cbs->alloc == NULL || cbs->xmit_cb == NULL) return 0;

        void* mem = cbs->alloc(connbt::kCmdBufferSize);
        if (mem == NULL) return 0;
        HC_BT_HDR* hdr = static_cast<HC_BT_HDR*>(mem);
        hdr->event = cmd.event;
        hdr->len = cmd.len;
        hdr->offset = cmd.offset;
        hdr->layer_specific = cmd.layer_specific;
        if (cmd.len <= connbt::kCmdBufferSize - sizeof(HC_BT_HDR))
            memcpy(hdr->data, cmd.data, cmd.len);
        else
            hdr->len = (uint16_t)(connbt::kCmdBufferSize - sizeof(HC_BT_HDR));

        uint16_t opcode = (uint16_t)(cmd.data[0] | (cmd.data[1] << 8));
        uint8_t sent = cbs->xmit_cb(opcode, hdr, &CommandCompleteCallback);
        /* xmit_cb returns true/false; the sequencer compares a byte count
         * (H4 type byte plus command), as the stock builder does. */
        return sent ? (size_t)cmd.len + 1 : 0;
    }
};

CallbackTransport g_transport;

void CommandCompleteCallback(void* p_mem) {
    HC_BT_HDR* hdr = static_cast<HC_BT_HDR*>(p_mem);
    connbt::Sequencer* seq;
    const bt_vendor_callbacks_t* cbs;

    if (hdr == NULL) return;

    pthread_mutex_lock(&g_state_lock);
    seq = g_seq;
    cbs = g_cbs;
    if (seq != NULL && hdr->len >= 6) seq->HandleEvent(hdr->data, hdr->len);
    if (cbs != NULL && cbs->dealloc != NULL) cbs->dealloc(p_mem);
    pthread_mutex_unlock(&g_state_lock);
}

void OnFirmwareDone(void* ctx, bool ok) {
    const bt_vendor_callbacks_t* cbs;
    bool suppress;

    (void)ctx;
    pthread_mutex_lock(&g_state_lock);
    cbs = g_cbs;
    suppress = g_cleaning;
    pthread_mutex_unlock(&g_state_lock);
    if (!suppress && cbs != NULL && cbs->fwcfg_cb != NULL)
        cbs->fwcfg_cb(ok ? BT_VND_OP_RESULT_SUCCESS : BT_VND_OP_RESULT_FAIL);
}

int StartFirmwareConfig(void) {
    uint32_t chip_id = 0;
    connbt::Record rec;
    connbt::Sequencer* seq;
    bool started;

    if (connbt::ReadChipId(&chip_id) < 0) return -1;

    memset(&rec, 0, sizeof(rec));
    if (connbt::ReadNvramRecord(&rec) < 0) {
        /* Deliberate difference: the stock library falls back to its built-in
         * placeholder record; this implementation never invents an address.
         * The sequencer sees an all-zero record and reports fwcfg_cb(1). */
    }

    pthread_mutex_lock(&g_state_lock);
    if (g_seq != NULL) {
        pthread_mutex_unlock(&g_state_lock);
        return -1;
    }
    seq = new connbt::Sequencer(&g_transport, OnFirmwareDone, NULL);
    g_seq = seq;
    pthread_mutex_unlock(&g_state_lock);

    started = seq->Start(rec, chip_id);
    return started ? 0 : -1;
}

void* ScoThreadEntry(void* arg) {
    const bt_vendor_callbacks_t* cbs = static_cast<const bt_vendor_callbacks_t*>(arg);
    /* Let the op() return before the worker calls back, as the stock thread
     * does after its mutex/cond setup. */
    usleep(1000);
    if (cbs != NULL && cbs->scocfg_cb != NULL) cbs->scocfg_cb(BT_VND_OP_RESULT_SUCCESS);
    return NULL;
}

int StartScoConfig(void) {
    const bt_vendor_callbacks_t* cbs;
    pthread_t old_tid;
    bool old_valid;
    pthread_t tid;

    pthread_mutex_lock(&g_state_lock);
    cbs = g_cbs;
    old_tid = g_sco_thread;
    old_valid = g_sco_thread_valid;
    g_sco_thread_valid = false;
    pthread_mutex_unlock(&g_state_lock);
    if (old_valid) pthread_join(old_tid, NULL);

    /* The stock SCO thread runs the empty postload script and reports
     * scocfg_cb(SUCCESS) from its worker thread; it sends no command. */
    if (pthread_create(&tid, NULL, ScoThreadEntry, const_cast<bt_vendor_callbacks_t*>(cbs)) != 0)
        return -1;
    pthread_mutex_lock(&g_state_lock);
    g_sco_thread = tid;
    g_sco_thread_valid = true;
    pthread_mutex_unlock(&g_state_lock);
    return 0;
}

int VendorInit(const bt_vendor_callbacks_t* p_cb, unsigned char* local_bdaddr) {
    /* The local address is ignored: the controller address comes from NVRAM. */
    (void)local_bdaddr;
    connbt::LogInfo("mtk_bt_init");
    pthread_mutex_lock(&g_state_lock);
    g_cbs = p_cb;
    g_cleaning = false;
    pthread_mutex_unlock(&g_state_lock);
    return 0;
}

int VendorOp(bt_vendor_opcode_t opcode, void* param) {
    switch (opcode) {
        case BT_VND_OP_POWER_CTRL: {
            int state = param != NULL ? *static_cast<int*>(param) : -1;
            connbt::LogInfo("BT_VND_OP_POWER_CTRL %d", state);
            return 0;
        }
        case BT_VND_OP_FW_CFG:
            connbt::LogInfo("BT_VND_OP_FW_CFG");
            return StartFirmwareConfig();
        case BT_VND_OP_SCO_CFG:
            connbt::LogInfo("BT_VND_OP_SCO_CFG");
            return StartScoConfig();
        case BT_VND_OP_USERIAL_OPEN: {
            int fd;
            connbt::LogInfo("BT_VND_OP_USERIAL_OPEN");
            fd = open(kDevice, kOpenFlags);
            g_fd = fd;
            if (param != NULL) *static_cast<int*>(param) = fd;
            if (fd < 0) connbt::LogError("Can't open serial port (errno %d)", errno);
            /* The stock op stores init_uart()'s result and always returns 1; the
             * HAL checks the fd, not this return value. */
            return 1;
        }
        case BT_VND_OP_USERIAL_CLOSE:
            connbt::LogInfo("BT_VND_OP_USERIAL_CLOSE");
            if (g_fd >= 0) close(g_fd);
            g_fd = -1;
            return 0;
        case BT_VND_OP_GET_LPM_IDLE_TIMEOUT:
            connbt::LogInfo("BT_VND_OP_GET_LPM_IDLE_TIMEOUT");
            if (param != NULL) *static_cast<uint32_t*>(param) = kLpmIdleTimeoutMs;
            return 0;
        case BT_VND_OP_LPM_SET_MODE: {
            unsigned char mode = param != NULL ? *static_cast<unsigned char*>(param) : 0;
            connbt::LogInfo("BT_VND_OP_LPM_SET_MODE %d", mode);
            return 0;
        }
        case BT_VND_OP_LPM_WAKE_SET_STATE:
            connbt::LogInfo("BT_VND_OP_LPM_WAKE_SET_STATE");
            return 0;
        case BT_VND_OP_EPILOG: {
            const bt_vendor_callbacks_t* cbs;
            connbt::LogInfo("BT_VND_OP_EPILOG");
            pthread_mutex_lock(&g_state_lock);
            cbs = g_cbs;
            pthread_mutex_unlock(&g_state_lock);
            if (cbs != NULL && cbs->epilog_cb != NULL) cbs->epilog_cb(BT_VND_OP_RESULT_SUCCESS);
            return 0;
        }
        default:
            connbt::LogInfo("Unknown operation %d", (int)opcode);
            return 0;
    }
}

void VendorCleanup(void) {
    connbt::Sequencer* seq;
    pthread_t sco_tid;
    bool sco_valid;

    connbt::LogInfo("mtk_bt_cleanup");
    pthread_mutex_lock(&g_state_lock);
    g_cleaning = true;
    seq = g_seq;
    sco_tid = g_sco_thread;
    sco_valid = g_sco_thread_valid;
    g_sco_thread_valid = false;
    pthread_mutex_unlock(&g_state_lock);

    if (sco_valid) pthread_join(sco_tid, NULL);
    if (seq != NULL) {
        seq->Abort();
        seq->Join();
    }

    pthread_mutex_lock(&g_state_lock);
    g_seq = NULL;
    g_cbs = NULL;
    pthread_mutex_unlock(&g_state_lock);
    if (seq != NULL) delete seq;
    pthread_mutex_lock(&g_state_lock);
    g_cleaning = false;
    pthread_mutex_unlock(&g_state_lock);
}

}  // namespace

extern "C" const bt_vendor_interface_t BLUETOOTH_VENDOR_LIB_INTERFACE = {
        sizeof(bt_vendor_interface_t),
        VendorInit,
        VendorOp,
        VendorCleanup,
};
