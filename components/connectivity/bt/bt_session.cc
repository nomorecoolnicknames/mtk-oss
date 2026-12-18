// SPDX-License-Identifier: Apache-2.0
/*
 * STP Bluetooth device transport, H4 framing and the reader thread.  See
 * bt_session.h.
 */

#include "bt_session.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>

#include <log/log.h>

#include <connectivity.h>

#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[BT]"
#include <unistd.h>

namespace connbt {

static const char kDevice[] = CONNECTIVITY_STP_BT_DEV;
/* O_RDWR|O_NOCTTY|O_NONBLOCK is the stock init_uart() mode (0x902); O_CLOEXEC
 * is deliberate so the fd cannot leak into a child. */
static const int kOpenFlags = O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC;

/* The stock library opens once; a bounded retry covers a race with driver
 * startup or a service restart (deliberate difference, SPEC.md). */
static const int kOpenRetries = 10;
static const int kOpenRetryMs = 100;

enum {
    kH4Command = 0x01,
    kH4Acl = 0x02,
    kH4Sco = 0x03,
    kH4Event = 0x04,
    kMaxPacket = 1032,
};

Session::Session()
    : sink_(NULL), fd_(-1), reader_started_(false), stop_(false), chip_id_(0), fw_(NULL) {
    wake_pipe_[0] = wake_pipe_[1] = -1;
    memset(&rec_, 0, sizeof(rec_));
}

Session::~Session() {
    Close();
}

bool Session::Open(EventSink* sink) {
    int retry;

    sink_ = sink;
    for (retry = 0; retry <= kOpenRetries; retry++) {
        fd_ = open(kDevice, kOpenFlags);
        if (fd_ >= 0) break;
        if (retry < kOpenRetries) {
            LogInfo("%s not available (errno %d), retry %d", kDevice, errno, retry);
            usleep(kOpenRetryMs * 1000);
        }
    }
    if (fd_ < 0) {
        LogError("Can't open serial port %s (errno %d)", kDevice, errno);
        return false;
    }
    LogInfo("%s opened", kDevice);

    if (pipe(wake_pipe_) != 0) {
        LogError("Can't create the wakeup pipe (errno %d)", errno);
        wake_pipe_[0] = wake_pipe_[1] = -1;
        close(fd_);
        fd_ = -1;
        return false;
    }

    /* The chip id is what the loader stored, read now. */
    if (ReadChipId(&chip_id_) < 0) {
        Close();
        return false;
    }

    /* The record, and the address in it, come from NVRAM. */
    if (ReadNvramRecord(&rec_) < 0) {
        Close();
        return false;
    }

    stop_ = false;
    if (pthread_create(&reader_, NULL, ReaderEntry, this) != 0) {
        LogError("Create reader thread fails");
        Close();
        return false;
    }
    reader_started_ = true;
    return true;
}

bool Session::StartFirmwareConfig() {
    if (fd_ < 0 || sink_ == NULL) return false;
    if (fw_ != NULL) return true;
    fw_ = new Sequencer(
            this,
            [](void* ctx, bool ok) {
                Session* self = static_cast<Session*>(ctx);
                LogInfo("firmware configured: %s", ok ? "success" : "failure");
                if (self->sink_ != NULL) self->sink_->OnFirmwareConfigured(ok);
            },
            this);
    return fw_->Start(rec_, chip_id_);
}

void Session::Wake() {
    if (wake_pipe_[1] >= 0) {
        char c = 1;
        ssize_t n = write(wake_pipe_[1], &c, 1);
        (void)n;
    }
}

void Session::Close() {
    if (fw_ != NULL) {
        fw_->Abort();
        fw_->Join();
        delete fw_;
        fw_ = NULL;
    }
    if (reader_started_) {
        stop_ = true;
        Wake();
        pthread_join(reader_, NULL);
        reader_started_ = false;
    }
    if (wake_pipe_[0] >= 0) {
        close(wake_pipe_[0]);
        close(wake_pipe_[1]);
        wake_pipe_[0] = wake_pipe_[1] = -1;
    }
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

ssize_t Session::WriteFrame(uint8_t type, const uint8_t* data, size_t len) {
    uint8_t frame[kMaxPacket + 1];

    if (fd_ < 0) return -1;
    if (len + 1 > sizeof(frame)) {
        LogError("packet too large for one write (%d bytes)", (int)len);
        return -1;
    }
    /* One write for type byte and payload: the bionic H4 path was patched for
     * exactly this, and a half-written frame cannot be reordered. */
    frame[0] = type;
    memcpy(&frame[1], data, len);
    for (;;) {
        ssize_t n = write(fd_, frame, len + 1);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        LogError("write(%s) failed errno %d", kDevice, errno);
        return -1;
    }
}

size_t Session::Send(uint8_t type, const uint8_t* data, size_t len) {
    ssize_t n = WriteFrame(type, data, len);
    return n < 0 ? 0 : (size_t)n;
}

size_t Session::WriteCommand(const Command& cmd) {
    /* cmd.len counts opcode + plen + payload, which is what follows the H4
     * type byte; the 8-byte HC_BT_HDR header stays inside the HAL. */
    return Send(kH4Command, cmd.data, cmd.len);
}

void* Session::ReaderEntry(void* self) {
    static_cast<Session*>(self)->Reader();
    return NULL;
}

void Session::Dispatch(uint8_t type, const uint8_t* pkt, size_t len) {
    switch (type) {
        case kH4Event:
            /* Events that answer our own commands are swallowed here; everything
             * else belongs to system/bt (vendor_interface.cc:343-378). */
            if (fw_ != NULL && fw_->HandleEvent(pkt, len)) return;
            if (sink_ != NULL) sink_->OnHciEvent(pkt, len);
            break;
        case kH4Acl:
            if (sink_ != NULL) sink_->OnAclData(pkt, len);
            break;
        case kH4Sco:
            if (sink_ != NULL) sink_->OnScoData(pkt, len);
            break;
        default:
            LogError("unknown H4 packet type 0x%02x, dropping", type);
            break;
    }
}

void Session::Reader() {
    uint8_t buf[kMaxPacket];
    size_t have = 0;

    while (!stop_) {
        struct pollfd p[2];
        int rc;

        p[0].fd = fd_;
        p[0].events = POLLIN;
        p[0].revents = 0;
        p[1].fd = wake_pipe_[0];
        p[1].events = POLLIN;
        p[1].revents = 0;

        rc = poll(p, 2, -1);
        if (rc < 0) {
            if (errno == EINTR) continue;
            LogError("poll(%s) failed errno %d", kDevice, errno);
            break;
        }
        if (p[1].revents & POLLIN) break; /* Close() asked us to stop */
        if (p[0].revents & POLLIN) {
            ssize_t n = read(fd_, &buf[have], sizeof(buf) - have);
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN) continue;
                LogError("read(%s) failed errno %d", kDevice, errno);
                break;
            }
            if (n == 0) continue;
            have += (size_t)n;

            /* Split whatever arrived into H4 packets.  A read may end in the
             * middle of a header or of a packet; the rest stays until the next
             * read - this is the case a single read() in a test would miss. */
            size_t off = 0;
            while (have - off >= 1) {
                uint8_t type = buf[off];
                size_t need;
                if (type == kH4Event)
                    need = 2;
                else if (type == kH4Acl)
                    need = 4;
                else if (type == kH4Sco)
                    need = 3;
                else {
                    LogError("unknown H4 type 0x%02x, resynchronising", type);
                    off++;
                    continue;
                }
                if (have - off < 1 + need) break;
                size_t plen;
                if (type == kH4Event)
                    plen = buf[off + 2];
                else if (type == kH4Acl)
                    plen = (size_t)(buf[off + 3] | (buf[off + 4] << 8));
                else
                    plen = buf[off + 3];
                if (have - off < 1 + need + plen) break;
                Dispatch(type, &buf[off + 1], need + plen);
                off += 1 + need + plen;
            }
            if (off > 0) {
                memmove(buf, &buf[off], have - off);
                have -= off;
            }
            if (have == sizeof(buf)) {
                LogError("reader buffer full without a complete packet");
                have = 0;
            }
        }
    }
}

}  // namespace connbt
