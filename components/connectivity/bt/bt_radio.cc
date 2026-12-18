// SPDX-License-Identifier: Apache-2.0
/*
 * Vendor firmware configuration for the MediaTek Bluetooth controller.
 * See bt_radio.h; SPEC.md sections 19-27 give the evidence for each value.
 */

#include "bt_radio.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>

#include <connectivity.h>
#include <connectivity_bt_tables.h>

#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[BT]"

/* libnvram interface: NVM_GetFileDesc returns F_ID by value (hidden return
 * pointer on ARM) and the caller then reads iFileDesc directly
 * (vendor libnvram.h:100-104, :355, :375). */
extern "C" {
struct F_ID {
    int iFileDesc;
    int ifile_lid;
    bool bIsRead;
};
F_ID NVM_GetFileDesc(int file_lid, int* pRecSize, int* pRecNum, bool IsRead);
bool NVM_CloseFileDesc(F_ID iFileID);
}
static const int kIsRead = 1; /* ISREAD */

namespace connbt {

/* --------------------------------------------------------------------- log */

void LogInfo(const char* fmt, ...) {
    va_list ap;
    char buf[512];
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ALOGI("%s", buf);
}

void LogError(const char* fmt, ...) {
    va_list ap;
    char buf[512];
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ALOGE("%s", buf);
}

/* ------------------------------------------------------------------ record */

void AddressToHciParam(const uint8_t addr[6], uint8_t out[6]) {
    int i;
    for (i = 0; i < 6; i++) out[i] = addr[5 - i];
}

void AddressFromHciParam(const uint8_t param[6], uint8_t addr[6]) {
    int i;
    for (i = 0; i < 6; i++) addr[i] = param[5 - i];
}

/* The stock default table's addr[] is not an address: bytes 3-4 encode the
 * chip id and byte 5 is 01 (SPEC.md section 20).  Programming it would give
 * every unpersonalized device the same BD address, so it counts as "nothing
 * stored here".  The table is extracted from the stock library at build time. */
AddrState ClassifyAddress(const uint8_t addr[6]) {
    static const uint8_t zero[6] = {0, 0, 0, 0, 0, 0};
    int i;

    if (memcmp(addr, zero, 6) == 0) return kAddrZero;
    for (i = 0; i < CONNECTIVITY_BT_PLACEHOLDER_COUNT; i++) {
        if (memcmp(addr, connectivity_bt_placeholder_addrs[i], 6) == 0) return kAddrPlaceholder;
    }
    return kAddrStored;
}

int ReadChipId(uint32_t* chip_id) {
    char value[PROPERTY_VALUE_MAX];
    int retry;

    /* Ten tries, 500 ms apart, then give up (SPEC.md section 20). */
    for (retry = 0; retry < 10; retry++) {
        value[0] = 0;
        if (property_get(CONNECTIVITY_PROP_CHIP_ID, value, NULL) > 0 && value[0] != 0) {
            char* end = NULL;
            unsigned long id = strtoul(value, &end, 16);
            if (end == value || id == 0 || id > 0xffff) {
                LogError("Invalid combo chip id! (%s)", value);
                return -1;
            }
            *chip_id = (uint32_t)id;
            LogInfo("combo chip id 0x%04x (%s)", *chip_id, CONNECTIVITY_PROP_CHIP_ID);
            return 0;
        }
        usleep(500000);
    }
    LogError("Get combo chip id fails");
    return -1;
}

int ReadNvramRecord(Record* rec) {
    F_ID fid;
    int rec_size = 0;
    int rec_num = 0;
    int retry;
    char value[PROPERTY_VALUE_MAX];
    ssize_t n;

    /* Wait for the NVRAM daemon, ten tries 500 ms apart (SPEC.md section 20). */
    for (retry = 0; retry < 10; retry++) {
        value[0] = 0;
        if (property_get(CONNECTIVITY_PROP_NVRAM_READY, value, NULL) > 0 &&
            strcmp(value, "Ready") == 0)
            break;
        usleep(500000);
    }
    LogInfo("Get NVRAM ready retry %d", retry);
    if (retry >= 10) {
        LogError("Get NVRAM restore ready fails!");
        return -1;
    }

    fid = NVM_GetFileDesc(CONNECTIVITY_BT_ADDR_LID, &rec_size, &rec_num, kIsRead);
    if (fid.iFileDesc < 0) {
        LogError("Open BT NVRAM fails errno %d", errno);
        return -1;
    }
    if (rec_num != 1) {
        LogError("Unexpected record num %d", rec_num);
        NVM_CloseFileDesc(fid);
        return -1;
    }
    if (rec_size != (int)sizeof(Record)) {
        LogError("Unexpected record size %d ap_nvram_btradio_struct %d", rec_size,
                 (int)sizeof(Record));
        NVM_CloseFileDesc(fid);
        return -1;
    }
    n = read(fid.iFileDesc, rec, sizeof(Record));
    if (n != (ssize_t)sizeof(Record)) {
        LogError("Read BT NVRAM fails errno %d", errno);
        NVM_CloseFileDesc(fid);
        return -1;
    }
    NVM_CloseFileDesc(fid);
    return 0;
}

/* --------------------------------------------------------------- builders */
/* Every builder writes the same 8-byte header into the buffer it gets from
 * callbacks->alloc(0x103): event 0x2000, len = plen + 3, offset and
 * layer_specific zero, then the HCI command (SPEC.md section 21). */

static void InitCommand(Command* cmd, uint16_t opcode, uint8_t plen) {
    cmd->event = kMsgStackToHcHciCmd;
    cmd->len = (uint16_t)(plen + 3);
    cmd->offset = 0;
    cmd->layer_specific = 0;
    cmd->data[0] = (uint8_t)(opcode & 0xff);
    cmd->data[1] = (uint8_t)(opcode >> 8);
    cmd->data[2] = plen;
}

/* 0x1009.  Never sent by Sequencer::Run, kept so the table matches the stock
 * script entry for entry (SPEC.md section 22). */
static bool BuildReadLocalBdAddr(Command* cmd, const Record& rec) {
    (void)rec;
    InitCommand(cmd, 0x1009, 0);
    return true;
}

/* 0xFC1A: the six address bytes, reversed (SPEC.md section 24). */
static bool BuildSetLocalBdAddr(Command* cmd, const Record& rec) {
    InitCommand(cmd, 0xFC1A, 6);
    AddressToHciParam(rec.addr, &cmd->data[3]);
    LogInfo("Write BD address: %02x-%02x-%02x-%02x-%02x-%02x", rec.addr[0], rec.addr[1],
            rec.addr[2], rec.addr[3], rec.addr[4], rec.addr[5]);
    return true;
}

/* 0xFC79: record bytes 12..17. */
static bool BuildSetRadio(Command* cmd, const Record& rec) {
    InitCommand(cmd, 0xFC79, 6);
    memcpy(&cmd->data[3], rec.radio, 6);
    return true;
}

/* 0xFC93: record bytes 27..29. */
static bool BuildSetTxPowerOffset(Command* cmd, const Record& rec) {
    InitCommand(cmd, 0xFC93, 3);
    memcpy(&cmd->data[3], rec.txpw, 3);
    return true;
}

/* 0xFC7A: record bytes 18..24. */
static bool BuildSetSleepTimeout(Command* cmd, const Record& rec) {
    InitCommand(cmd, 0xFC7A, 7);
    memcpy(&cmd->data[3], rec.sleep, 7);
    return true;
}

/* 0x0C03. */
static bool BuildReset(Command* cmd, const Record& rec) {
    (void)rec;
    InitCommand(cmd, 0x0C03, 0);
    return true;
}

/* 0xFCBE: 5 when the syslog property is "1", else 0. */
static bool BuildSetFwSysLog(Command* cmd, const Record& rec) {
    char value[PROPERTY_VALUE_MAX];
    (void)rec;
    InitCommand(cmd, 0xFCBE, 1);
    value[0] = 0;
    if (property_get(CONNECTIVITY_PROP_BT_SYSLOG, value, NULL) > 0 && strcmp(value, "1") == 0) {
        cmd->data[3] = 5;
        LogInfo("GORMcmd_HCC_Set_FW_SysLog enable");
    } else {
        cmd->data[3] = 0;
        LogInfo("GORMcmd_HCC_Set_FW_SysLog disable");
    }
    return true;
}

/* The stock preload script in order (SPEC.md section 22): Reset is after the
 * parameter commands; 0xFC72 Set_PCM, 0xFC22 Coex and 0x1804 SSP debug are
 * not in the stock script for this chip. */
const Step kScript[] = {
        {0x1009, BuildReadLocalBdAddr},  {0xFC1A, BuildSetLocalBdAddr},  {0xFC79, BuildSetRadio},
        {0xFC93, BuildSetTxPowerOffset}, {0xFC7A, BuildSetSleepTimeout}, {0x0C03, BuildReset},
        {0xFCBE, BuildSetFwSysLog},
};
const int kScriptLen = (int)(sizeof(kScript) / sizeof(kScript[0]));

/* -------------------------------------------------------------- sequencer */

Sequencer::Sequencer(Transport* transport, DoneFn done, void* ctx)
    : transport_(transport),
      done_(done),
      ctx_(ctx),
      chip_id_(0),
      thread_started_(false),
      status_(kCmdStatusSuccess),
      pending_opcode_(0xffff),
      finished_(false) {
    memset(&rec_, 0, sizeof(rec_));
    pthread_mutex_init(&lock_, NULL);
    pthread_cond_init(&cond_, NULL);
}

Sequencer::~Sequencer() {
    Join();
    pthread_cond_destroy(&cond_);
    pthread_mutex_destroy(&lock_);
}

bool Sequencer::Start(const Record& rec, uint32_t chip_id) {
    rec_ = rec;
    chip_id_ = chip_id;
    finished_ = false;
    if (pthread_create(&thread_, NULL, ThreadEntry, this) != 0) {
        LogError("Create FW init thread fails");
        /* The HAL waits for the completion callback, so it must come even when
         * the thread cannot start. */
        Finish(false);
        return false;
    }
    thread_started_ = true;
    return true;
}

void* Sequencer::ThreadEntry(void* self) {
    static_cast<Sequencer*>(self)->Run();
    return NULL;
}

void Sequencer::Finish(bool ok) {
    pthread_mutex_lock(&lock_);
    bool already = finished_;
    finished_ = true;
    pthread_mutex_unlock(&lock_);
    if (!already && done_ != NULL) done_(ctx_, ok);
}

bool Sequencer::WaitForCompletion(int index, uint16_t opcode) {
    struct timespec deadline;
    int rc = 0;

    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += kCmdTimeoutMs / 1000;
    deadline.tv_nsec += (long)(kCmdTimeoutMs % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }

    pthread_mutex_lock(&lock_);
    while (status_ == kCmdStatusPending && rc == 0)
        rc = pthread_cond_timedwait(&cond_, &lock_, &deadline);
    bool failing = (status_ == kCmdStatusPending) || (status_ == kCmdStatusFail);
    bool terminated = (status_ == kCmdStatusTerminate);
    if (status_ == kCmdStatusPending) {
        LogError("FW step %d opcode 0x%04x: no event in %d ms", index, opcode, kCmdTimeoutMs);
        status_ = kCmdStatusFail;
        /* A late event for this opcode is not ours any more: let it reach the
         * stack instead of swallowing it. */
        pending_opcode_ = 0xffff;
    }
    pthread_mutex_unlock(&lock_);
    if (terminated) return false;
    return !failing;
}

void Sequencer::Run() {
    int i;
    char tag[64];

    snprintf(tag, sizeof(tag), "fw-cfg chip=0x%04x", chip_id_);

    /* Never invent an address: stop before anything is sent. */
    AddrState addr = ClassifyAddress(rec_.addr);
    if (addr != kAddrStored) {
        LogError(
                "%s: no usable BD address in NVRAM (%s), not sending the "
                "vendor script and not writing NVRAM",
                tag, addr == kAddrZero ? "all zero" : "chip-id placeholder");
        Finish(false);
        return;
    }
    LogInfo("%s: BD address %02x:%02x:%02x:%02x:%02x:%02x from NVRAM", tag, rec_.addr[0],
            rec_.addr[1], rec_.addr[2], rec_.addr[3], rec_.addr[4], rec_.addr[5]);

    /* Index 0 is Read_BD_ADDR, which exists only for the "address is zero, ask
     * the controller and store what it says" path.  That path writes NVRAM,
     * which this implementation never does, so the script starts at 1 and the
     * controller is never asked (SPEC.md section 24). */
    bool ok = true;
    for (i = 1; i < kScriptLen && ok; i++) {
        Command cmd;

        pthread_mutex_lock(&lock_);
        if (status_ == kCmdStatusTerminate) {
            pthread_mutex_unlock(&lock_);
            break;
        }
        status_ = kCmdStatusPending;
        pending_opcode_ = kScript[i].opcode;
        pthread_mutex_unlock(&lock_);

        memset(&cmd, 0, sizeof(cmd));
        if (!kScript[i].build(&cmd, rec_)) {
            LogError("Send command %d fails", i);
            ok = false;
            break;
        }
        size_t sent = transport_->WriteCommand(cmd);
        if (sent != (size_t)cmd.len + 1) {
            LogError("Send command %d fails (wrote %d of %d)", i, (int)sent, cmd.len + 1);
            ok = false;
            break;
        }
        if (!WaitForCompletion(i, kScript[i].opcode)) {
            pthread_mutex_lock(&lock_);
            bool terminated = (status_ == kCmdStatusTerminate);
            pthread_mutex_unlock(&lock_);
            LogError("The event of command %d error", i);
            ok = false;
            (void)terminated;
            break; /* abort on the first failed step (SPEC.md section 23) */
        }
        LogInfo("The event of command %d success", i);
    }

    if (ok)
        LogInfo("%s: done", tag);
    else
        LogError("%s: failed", tag);
    Finish(ok);
}

bool Sequencer::HandleEvent(const uint8_t* evt, size_t len) {
    uint16_t opcode;
    uint8_t status;
    bool ok;

    if (len < 6 || evt[0] != kEventCommandComplete) return false;
    opcode = (uint16_t)(evt[3] | (evt[4] << 8));
    status = evt[5];

    pthread_mutex_lock(&lock_);
    bool mine = (opcode == pending_opcode_);
    if (mine) {
        ok = (status == 0);
        if (opcode == 0x1009 && len >= 12) {
            uint8_t addr[6];
            AddressFromHciParam(&evt[6], addr);
            memcpy(rec_.addr, addr, 6);
            LogInfo("Retrieve eFUSE address: %02x-%02x-%02x-%02x-%02x-%02x", addr[0], addr[1],
                    addr[2], addr[3], addr[4], addr[5]);
        }
        status_ = ok ? kCmdStatusSuccess : kCmdStatusFail;
        pending_opcode_ = 0xffff;
        pthread_cond_signal(&cond_);
    }
    pthread_mutex_unlock(&lock_);
    return mine;
}

void Sequencer::Abort() {
    pthread_mutex_lock(&lock_);
    status_ = kCmdStatusTerminate;
    pending_opcode_ = 0xffff;
    pthread_cond_signal(&cond_);
    pthread_mutex_unlock(&lock_);
}

void Sequencer::Join() {
    if (thread_started_) {
        pthread_join(thread_, NULL);
        thread_started_ = false;
    }
}

}  // namespace connbt
