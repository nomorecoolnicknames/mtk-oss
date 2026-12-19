// SPDX-License-Identifier: Apache-2.0
#ifndef CHIP_STREAM_H
#define CHIP_STREAM_H

#include <stddef.h>
#include <stdint.h>

#define CHIP_SYNC0 0xAAu
#define CHIP_SYNC1 0xF0u
#define CHIP_TRAILER0 0xAAu
#define CHIP_TRAILER1 0x0Fu
#define CHIP_ESC 0xDEu
#define CHIP_ESC_AA 0xDFu
#define CHIP_ESC_DE 0xE0u

#define CHIP_CMD_MIN 0x14u
#define CHIP_CMD_MAX 0x4Du
#define CHIP_TYPE_HIGH 0xFEu
#define CHIP_MAX_PAYLOAD 0x3F6u
/* Stock TX accepts payload lengths below 0x800 (func_9424); wire length
 * field has 12 bits.  The receive validator still caps at 1014 bytes. */
#define CHIP_TX_MAX_PAYLOAD 0x7FFu
#define CHIP_DEFRAMER_RING 512u

typedef struct {
    uint8_t cmd;
    const uint8_t *payload;
    uint16_t payload_len;
} chip_frame_view_t;

/* Worst-case encoded size for a payload: every body byte may be escaped. */
size_t chip_encoded_bound(size_t payload_len);

/* Encode one complete wire frame.  Returns encoded length, or -1 on error. */
int chip_encode_frame(uint8_t cmd, const uint8_t *payload, size_t payload_len,
                      uint8_t *out, size_t out_cap);

/* Validate and parse one already de-framed frame (with AA F0 / AA 0F).
 * Returns 0 on success, -1 on malformed input. */
int chip_frame_validate(const uint8_t *frame, size_t frame_len,
                        chip_frame_view_t *view);

/* Byte-at-a-time deframer matching the stock libmnl state machine. */
typedef struct {
    uint8_t ring[CHIP_DEFRAMER_RING];
    uint16_t write_ptr;
    uint16_t frame_start;
    uint16_t count;
    int16_t flag;
    uint16_t ready;
    uint32_t state;
} chip_decoder_t;

void chip_decoder_init(chip_decoder_t *d);

/* Feed one byte.  Returns 0 when a complete frame was extracted into
 * frame_out and *frame_len, and 2 when more bytes are needed or the candidate was
 * rejected (the same two return values as stock func_23048). */
int chip_decoder_feed(chip_decoder_t *d, uint8_t byte, uint8_t *frame_out,
                      size_t frame_cap, size_t *frame_len);

/* ------------------------------------------------------------------------- */
/* Frame splitter, both directions.                                          */
/*                                                                           */
/* chip_decoder_t above is the chip -> AP deframer of the stock library: a   */
/* 512-byte ring that only ever sees frames below that size.  The AP -> chip */
/* direction carries much larger frames (the engine download is 45 frames of */
/* up to 1402 payload bytes; the stock builder accepts payloads up to 0x7fe, */
/* func_9424 checks `length < 0x800`).  A splitter with caller storage parses */
/* either direction, splits over read/write boundaries and resynchronises on */
/* the next AA F0 when a length field or checksum does not fit the layout.   */
/* ------------------------------------------------------------------------- */

/* Smallest payload buffer that holds any frame the stock builder can emit:
 * the largest payload (0x7fe) plus the length and type fields and the
 * checksum. */
#define CHIP_SPLITTER_PAYLOAD_MAX (CHIP_TX_MAX_PAYLOAD + 6u)

typedef struct {
    uint8_t *raw;   /* caller storage: wire bytes of the frame being assembled */
    uint8_t *payload; /* caller storage: de-stuffed payload of the last frame */
    size_t raw_cap;
    size_t payload_cap;
    size_t raw_len;
    uint32_t dropped; /* bytes thrown away while looking for the next sync */
} chip_splitter_t;

void chip_splitter_init(chip_splitter_t *s, uint8_t *raw, size_t raw_cap,
                        uint8_t *payload, size_t payload_cap);

/* Append n wire bytes.  Returns 0 when they fit, -1 when the candidate frame
 * exceeds the caller's storage (it is then discarded, see dropped). */
int chip_splitter_push(chip_splitter_t *s, const uint8_t *in, size_t n);

/* Take one complete frame from the front of the buffer.
 * Returns 1 and fills view (payload points into s->payload) and *wire_len,
 * 0 when more bytes are needed, -1 when the frame was malformed and dropped
 * (call again). */
int chip_splitter_pop(chip_splitter_t *s, chip_frame_view_t *view,
                      size_t *wire_len);

/* Stock func_958e payload obfuscation; self-inverse only after inverse
 * rotation.  These helpers are used by the differential tests. */
void chip_obfuscate(uint8_t *buf, size_t len);
void chip_deobfuscate(uint8_t *buf, size_t len);

/* ------------------------------------------------------------------------- */
/* Incoming (chip -> AP) command payloads, command ids 0x14..0x4d.           */
/*                                                                           */
/* Each decoder validates the layout recovered from libmnl's command parser  */
/* func_95c4 (0x95c4) and exposes fixed fields.  Unhandled ids are accepted  */
/* with known == 0; a handled id with the wrong payload length returns -1.  */
/* The word arrays follow the byte-to-32-bit packing done by the stock state */
/* parser func_7b40 (0x7b40); the bytes are kept in chip_message_t.raw       */
/* as well.                                                                   */
/* ------------------------------------------------------------------------- */

#define CHIP_MSG_MAX_BYTES 0x19Eu /* largest fixed payload (cmd 0x2f/sub 0x0d) */

typedef struct {
    uint8_t valid;
    uint8_t known;         /* 1 if libmnl func_95c4 handles this id */
    uint8_t cmd;
    uint16_t len;          /* caller's payload length */
    uint16_t expected_len; /* 0 for variable-length or unknown ids */
    const uint8_t *payload;
    uint8_t raw[CHIP_MSG_MAX_BYTES];

    union {
        struct {
            uint8_t flags[4];
        } c14;
        struct {
            uint8_t sub;
            uint8_t arg;
        } c1d;
        struct {
            uint8_t raw[8];
        } c28;
        struct {
            uint8_t channel;
            uint8_t remap;
            uint8_t raw[55];
        } c29;
        struct {
            uint8_t raw[11];
        } c2a;
        struct {
            uint8_t header[6];
            uint32_t word[10];
        } c2b;
        struct {
            uint8_t raw[44];
        } c2c;
        struct {
            uint8_t raw[40];
        } c2e;
        struct {
            uint8_t sub;
            uint16_t expected_len;
            const uint8_t *data;
        } c2f;
        struct {
            uint8_t raw[61];
        } c30;
        struct {
            uint16_t field0;
            uint16_t field1;
            uint8_t tail[6];
        } c31;
        struct {
            uint16_t value;
        } c32;
        struct {
            uint16_t value;
            uint8_t tail[8];
        } c33;
        struct {
            uint8_t raw[70];
        } c37;
        struct {
            uint8_t raw[5];
        } c3a;
        struct {
            uint8_t raw[14];
        } c3b;
        struct {
            uint8_t raw[13];
        } c40;
        struct {
            uint8_t header[4];
            uint32_t word[7];
        } c41;
        struct {
            uint8_t raw[24];
        } c42;
        struct {
            uint8_t raw[10];
        } c4a;
        struct {
            uint8_t header[7];
            uint32_t word[10];
        } c4b;
        struct {
            uint8_t raw[10];
        } c4c;
        struct {
            uint8_t header[7];
            uint32_t word[10];
        } c4d;
    } u;
} chip_message_t;

/* Decode an incoming command payload recovered from func_95c4.
 * Returns 0 on success (including unhandled commands with known == 0),
 * -1 if a handled command has an unexpected length/layout. */
int chip_decode_message(uint8_t cmd, const uint8_t *payload, size_t len,
                        chip_message_t *out);

/* ------------------------------------------------------------------------- */
/* Measurement fields (SPEC.md 5.5).                                          */
/*                                                                           */
/* After the engine download every chip payload is obfuscated on the wire;   */
/* callers decode the clear payload (chip_obfuscate() turns wire bytes into  */
/* clear bytes, as libmnl func_958e does).  32-bit fields travel as two      */
/* little-endian halves, high half first.                                    */
/* ------------------------------------------------------------------------- */

#define CHIP_SYS_GPS 1u
#define CHIP_SYS_SBAS 2u
#define CHIP_SYS_GALILEO 4u
#define CHIP_SYS_QZSS 8u
#define CHIP_SYS_GLONASS 16u
#define CHIP_SYS_BEIDOU 32u

/* Command 0x29: one tracking channel, as func_7b40 unpacks it into the
 * engine's two channel records (offsets there in brackets). */
typedef struct {
    uint8_t slot;          /* byte 0: channel slot (ids 32..36 remapped) */
    uint8_t svid;          /* byte 1: PRN, 1-based          [R1+1] */
    uint8_t system;        /* byte 2: CHIP_SYS_*            [R1+0] */
    uint8_t cn0;           /* byte 3: C/N0, dB-Hz           [R1+4] */
    uint8_t b4;            /* byte 4                        [R1+6] */
    uint8_t b5;            /* byte 5                        [R1+2] */
    uint8_t quality;       /* byte 6                        [R1+7] */
    uint16_t flags;        /* bytes 7..8                    [R1+10] */
    uint16_t b9;           /* bytes 9..10                   [R1+12] */
    uint16_t lock_ms;      /* bytes 12..13                  [R1+16] */
    uint16_t b14;          /* bytes 14..15                  [R1+18] */
    uint16_t b16;          /* bytes 16..17                  [R1+20] */
    uint8_t state;         /* byte 18: 5 = code locked      [R1+22] */
    uint16_t b19;          /* bytes 19..20                  [R2+0x0c] */
    uint32_t epochs;       /* bytes 21..24: 1.5 s epochs    [R2+0x10] */
    uint32_t chips;        /* bytes 25..28: chips           [R2+0x14] */
    uint16_t chip_frac;    /* bytes 29..30: 2^-16 chip      [R2+0x02] */
    int32_t range_rate;    /* bytes 31..34: 2^-16 m/s, + closing [R2+0x1c] */
    int32_t adr_cycles;    /* bytes 35..38: carrier cycles  [R2+0x24] */
    uint16_t adr_frac;     /* bytes 39..40: 2^-16 cycle     [R2+0x04] */
    uint16_t b41;          /* bytes 41..42                  [R2+0x06] */
    uint8_t b43;           /* byte 43                       [R2+0x01] */
    uint8_t b45;           /* byte 45                       [R1+8] */
    int16_t b47;           /* bytes 47..48                  [R1+32] */
    uint16_t b49;          /* bytes 49..50                  [R1+28] */
    uint16_t b51;          /* bytes 51..52                  [R1+30], [R2+0x20] */
    uint16_t b53;          /* bytes 53..54                  [R2+0x18] */
    uint16_t b55;          /* bytes 55..56                  [R1+24] */
} chip_meas_t;

uint32_t chip_rd_split32(const uint8_t *p);
void chip_wr_split32(uint8_t *p, uint32_t v);

/* Unpack a 57-byte 0x29 payload.  Returns 0, or -1 on a short payload. */
int chip_meas_decode(const uint8_t *payload, size_t len, chip_meas_t *m);

/* Inverse of chip_meas_decode, for synthetic tests. */
void chip_meas_encode(const chip_meas_t *m, uint8_t payload[57]);

/* Synchronisation level libmnl derives from the flags (0x345f4): 10..17 for
 * the flag pairs 0x00a .. 0x888, 1 or 2 otherwise, 0 for an empty channel.
 * 0x354b0 forms a pseudorange only above 9. */
int chip_meas_sync_level(const chip_meas_t *m);

/* The gates libmnl applies before it forms a pseudorange (0x354b0): GPS or
 * QZSS, state 5, a lock time, a synchronisation level above 9 and a quality
 * byte above 63, or above 48 with a C/N0 above 23. */
int chip_meas_usable(const chip_meas_t *m);

/* Signal transmit time, seconds of the GPS week (libmnl 0x34170):
 * epochs * 1.5 + (chips + chip_frac / 2^16) / 1.023e6, wrapped to a week. */
double chip_meas_tx_time(const chip_meas_t *m);

/* Pseudorange rate in m/s (libmnl reports -range_rate / 2^16). */
double chip_meas_prr(const chip_meas_t *m);

/* Code phase in chips within the 1 ms code (what mtk_gps_get_measurement
 * reports): chips % 1023 + chip_frac / 2^16. */
double chip_meas_code_phase(const chip_meas_t *m);

/* Command 0x28 and 0x2c: the receiver millisecond tick of the epoch
 * (0x28 bytes 1..4, 0x2c bytes 0..3).  Returns 0 on a short payload. */
uint32_t chip_epoch_tick_ms(uint8_t cmd, const uint8_t *payload, size_t len);

/* Command 0x2b navigation block: SV id from bytes 2..3, the subframe or page
 * id from byte 4. */
typedef struct {
    uint16_t svid;
    uint8_t page;
    uint16_t head;  /* bytes 0..1 */
} chip_nav_head_t;
int chip_nav_head(const uint8_t *payload, size_t len, chip_nav_head_t *h);

/* Named subcommand lengths of incoming command 0x2f (func_95c4 0x9b14).
 * Returns the expected payload length or -1 for an unsupported subcommand. */
int chip_cmd2f_len(uint8_t sub);

#endif
