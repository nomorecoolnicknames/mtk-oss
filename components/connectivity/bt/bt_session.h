// SPDX-License-Identifier: Apache-2.0
/*
 * STP Bluetooth device transport, H4 framing and the reader thread: one fd,
 * a reader thread and vendor event demultiplexing.  Used by the standalone
 * core harness; the installed libbt-vendor lets the generic AOSP HAL own the
 * H4 framing (SPEC.md sections 19-27).
 */

#pragma once

#include "bt_radio.h"

namespace connbt {

/* What the HAL does with packets that are not ours.  Mirrors the
 * IBluetoothHciCallbacks of android.hardware.bluetooth@1.0. */
class EventSink {
  public:
    virtual ~EventSink() {}
    /* HCI event body: code, plen, parameters (no H4 type byte). */
    virtual void OnHciEvent(const uint8_t* pkt, size_t len) = 0;
    virtual void OnAclData(const uint8_t* pkt, size_t len) = 0;
    virtual void OnScoData(const uint8_t* pkt, size_t len) = 0;
    /* Called exactly once per StartFirmwareConfig(), on any path. */
    virtual void OnFirmwareConfigured(bool ok) = 0;
};

class Session : public Transport {
  public:
    Session();
    ~Session() override;

    /* Opens the device, reads the chip id and the NVRAM record and starts the
     * reader.  Returns false (having logged why) when BT cannot be brought up;
     * the caller then reports nothing to system/bt, which is what the open HAL
     * does as well (initialize never completes). */
    bool Open(EventSink* sink);

    /* Spawns the firmware sequencer.  OnFirmwareConfigured() follows. */
    bool StartFirmwareConfig();

    void Close();

    /* HCI packet from system/bt: type is the H4 packet indicator. */
    size_t Send(uint8_t type, const uint8_t* data, size_t len);

    size_t WriteCommand(const Command& cmd) override;

  private:
    static void* ReaderEntry(void* self);
    void Reader();
    void Dispatch(uint8_t type, const uint8_t* pkt, size_t len);
    ssize_t WriteFrame(uint8_t type, const uint8_t* data, size_t len);
    void Wake();

    EventSink* sink_;
    int fd_;
    int wake_pipe_[2];
    pthread_t reader_;
    bool reader_started_;
    volatile bool stop_;
    uint32_t chip_id_;
    Record rec_;
    Sequencer* fw_;
};

}  // namespace connbt
