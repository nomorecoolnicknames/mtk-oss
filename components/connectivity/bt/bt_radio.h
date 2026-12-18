// SPDX-License-Identifier: Apache-2.0
/*
 * Vendor firmware configuration for the MediaTek Bluetooth controller:
 * chip id, NVRAM record, HCI command script, completion handling and the
 * state machine that walks the script.  SPEC.md sections 19-27 give the
 * contract and the evidence.
 *
 * The chip id is read at run time from the chip-id property, the BD address
 * comes from the NVRAM record and is passed to the controller in HCI order,
 * the command script is the stock order, and nothing here writes NVRAM.
 * A missing or placeholder BD address stops the sequence and reports it.
 */

#pragma once

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace connbt {

/* ------------------------------------------------------------------ record */

/* ap_nvram_btradio_struct, 64 bytes (SPEC.md section 20): field order follows
 * the payload offsets Radio=12, Sleep=18, TxPWOffset=27. */
struct Record {
    uint8_t addr[6];
    uint8_t voice[2];
    uint8_t codec[4];
    uint8_t radio[6];
    uint8_t sleep[7];
    uint8_t btftr[2];
    uint8_t txpw[3];
    uint8_t coex[6];
    uint8_t radio_ext[2];
    uint8_t txpw_ext[4];
    uint8_t r1[2];
    uint8_t r2[4];
    uint8_t r3[8];
    uint8_t r4[8];
};
static_assert(sizeof(Record) == 64, "NVRAM record is 64 bytes");

enum AddrState {
    kAddrStored = 0,  /* a real address is in NVRAM: use it as it is */
    kAddrZero,        /* 00:00:00:00:00:00 */
    kAddrPlaceholder, /* the chip-id placeholder of the stock default table */
};

AddrState ClassifyAddress(const uint8_t addr[6]);

/* NVRAM order is display order (most significant octet first), the HCI
 * parameter is little-endian; the payload byte at index i is addr[5-i].  This
 * is the only place the order is reversed. */
void AddressToHciParam(const uint8_t addr[6], uint8_t out[6]);
void AddressFromHciParam(const uint8_t param[6], uint8_t addr[6]);

/* ------------------------------------------------------------------- input */

/* Chip id property, ten tries 500 ms apart, strtoul base 16.  There is no
 * fallback: a missing or invalid property fails.  Returns 0 and sets
 * *chip_id, or -1. */
int ReadChipId(uint32_t* chip_id);

/* The NVRAM Bluetooth address record, through libnvram (NVM_GetFileDesc on
 * the address LID, one record of 64 bytes).  Returns 0/-1. */
int ReadNvramRecord(Record* rec);

/* ----------------------------------------------------------------- command */

/* Mirrors HC_BT_HDR (8-byte header, data at +8) so that frames can be handed
 * to the H4 layer unchanged and compared byte for byte. */
enum {
    kMsgStackToHcHciCmd = 0x2000,
    kCmdBufferSize = 0x103, /* allocation size per command (SPEC.md section 21) */
    kEventCommandComplete = 0x0E,
    kCmdStatusSuccess = 0,
    kCmdStatusFail = 1,
    kCmdStatusPending = 2,
    kCmdStatusTerminate = 3,
};

struct Command {
    uint16_t event;
    uint16_t len;
    uint16_t offset;
    uint16_t layer_specific;
    uint8_t data[kCmdBufferSize];
};

typedef bool (*BuildFn)(Command* cmd, const Record& rec);

struct Step {
    uint16_t opcode;
    BuildFn build;
};

/* The stock script in the stock order (SPEC.md section 22): Reset is after the
 * parameter commands and there is no 0xFC72, 0xFC22 or 0x1804.  Index 0 is
 * Read_BD_ADDR; it is never sent (see Sequencer::Run). */
extern const Step kScript[];
extern const int kScriptLen;

/* An upper bound on what one command frame can be, for the caller's buffer. */
static const size_t kMaxFrame = sizeof(Command) + 1;

/* --------------------------------------------------------------- transport */

/* Where the command frames go.  The HAL implements this over the STP device
 * (bt_session.cc); the tests implement it over the fake device. */
class Transport {
  public:
    virtual ~Transport() {}
    /* Writes one H4 frame (type byte + command) and returns what write()
     * returned, i.e. the frame length on success. */
    virtual size_t WriteCommand(const Command& cmd) = 0;
};

/* --------------------------------------------------------------- sequencer */

/* Walk the script one command at a time, wait for its completion and report
 * the result exactly once.
 *
 * Deliberate differences (SPEC.md "Deliberate differences"):
 *  - the wait is bounded (kCmdTimeoutMs) instead of an unbounded condition
 *    wait, so a silent controller cannot hang bring-up;
 *  - a missing or placeholder BD address stops the sequence instead of
 *    programming the built-in placeholder. */
static const int kCmdTimeoutMs = 1000;

class Sequencer {
  public:
    typedef void (*DoneFn)(void* ctx, bool ok);

    Sequencer(Transport* transport, DoneFn done, void* ctx);
    ~Sequencer();

    /* Spawns the worker.  Fails only if the thread cannot be created, in which
     * case the completion callback runs (once) on this thread. */
    bool Start(const Record& rec, uint32_t chip_id);

    /* Wakes the worker and waits for it: what BT_Cleanup does with
     * SIGRTMIN + pthread_join, without the signal. */
    void Abort();
    void Join();

    /* Called from the reader thread for every incoming HCI event body.
     * Returns true when the event belonged to a command of ours and has been
     * consumed. */
    bool HandleEvent(const uint8_t* evt, size_t len);

  private:
    static void* ThreadEntry(void* self);
    void Run();
    bool WaitForCompletion(int index, uint16_t opcode);
    void Finish(bool ok);

    Transport* transport_;
    DoneFn done_;
    void* ctx_;
    Record rec_;
    uint32_t chip_id_;

    pthread_t thread_;
    bool thread_started_;
    pthread_mutex_t lock_;
    pthread_cond_t cond_;
    int status_; /* kCmdStatus* */
    uint16_t pending_opcode_;
    bool finished_;
};

/* --------------------------------------------------------------------- log */

/* One place for the tag, so the host tests and the HAL log the same way. */
void LogInfo(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void LogError(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace connbt
