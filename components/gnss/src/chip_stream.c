// SPDX-License-Identifier: Apache-2.0
#include "chip_stream.h"

#include <string.h>

size_t chip_encoded_bound(size_t payload_len)
{
    if (payload_len > CHIP_TX_MAX_PAYLOAD)
        return 0;
    /* sync(2) + stuffed(len2+type2+payload+checksum2) + trailer(2). */
    return 4 + 2 * (payload_len + 6);
}

static int put_stuffed(uint8_t *out, size_t cap, size_t *pos, uint8_t b)
{
    if (b == CHIP_SYNC0) {
        if (*pos + 2 > cap)
            return -1;
        out[(*pos)++] = CHIP_ESC;
        out[(*pos)++] = CHIP_ESC_AA;
    } else if (b == CHIP_ESC) {
        if (*pos + 2 > cap)
            return -1;
        out[(*pos)++] = CHIP_ESC;
        out[(*pos)++] = CHIP_ESC_DE;
    } else {
        if (*pos + 1 > cap)
            return -1;
        out[(*pos)++] = b;
    }
    return 0;
}

int chip_encode_frame(uint8_t cmd, const uint8_t *payload, size_t payload_len,
                      uint8_t *out, size_t out_cap)
{
    if (!out || (!payload && payload_len) || payload_len > CHIP_TX_MAX_PAYLOAD)
        return -1;

    size_t len_field = payload_len + 4;
    size_t pos = 0;

    if (out_cap < 4)
        return -1;
    out[pos++] = CHIP_SYNC0;
    out[pos++] = CHIP_SYNC1;

    uint16_t sum = 0;
    uint8_t hdr[4] = {
        (uint8_t)(len_field & 0xFFu),
        (uint8_t)((len_field >> 8) & 0x0Fu),
        cmd,
        CHIP_TYPE_HIGH,
    };
    for (size_t i = 0; i < sizeof(hdr); i++) {
        sum = (uint16_t)(sum + hdr[i]);
        if (put_stuffed(out, out_cap, &pos, hdr[i]) != 0)
            return -1;
    }
    for (size_t i = 0; i < payload_len; i++) {
        sum = (uint16_t)(sum + payload[i]);
        if (put_stuffed(out, out_cap, &pos, payload[i]) != 0)
            return -1;
    }
    if (put_stuffed(out, out_cap, &pos, (uint8_t)(sum & 0xFFu)) != 0)
        return -1;
    if (put_stuffed(out, out_cap, &pos, (uint8_t)((sum >> 8) & 0xFFu)) != 0)
        return -1;
    if (pos + 2 > out_cap)
        return -1;
    out[pos++] = CHIP_TRAILER0;
    out[pos++] = CHIP_TRAILER1;
    return (int)pos;
}

int chip_frame_validate(const uint8_t *frame, size_t frame_len,
                        chip_frame_view_t *view)
{
    if (!frame || !view || frame_len < 6)
        return -1;
    if (frame[0] != CHIP_SYNC0 || frame[1] != CHIP_SYNC1)
        return -1;
    if (frame[frame_len - 2] != CHIP_TRAILER0 ||
        frame[frame_len - 1] != CHIP_TRAILER1)
        return -1;

    size_t len_field = (size_t)frame[2] | (((size_t)frame[3] & 0x0Fu) << 8);
    if (len_field + 6 != frame_len)
        return -1;
    if (len_field < 4)
        return -1;
    size_t payload_len = len_field - 4;
    if (payload_len > CHIP_MAX_PAYLOAD)
        return -1;

    uint16_t type = (uint16_t)frame[4] | ((uint16_t)frame[5] << 8);
    uint16_t norm = (uint16_t)(type + 0x200u);
    if (norm > 0xFFu)
        return -1;
    if ((type & 0xFF00u) != (CHIP_TYPE_HIGH << 8))
        return -1;

    const uint8_t *payload = frame + 6;
    uint16_t sum = 0;
    for (size_t i = 2; i < 6 + payload_len; i++)
        sum = (uint16_t)(sum + frame[i]);
    size_t csum_off = 6 + payload_len;
    uint16_t csum = (uint16_t)frame[csum_off] |
                    ((uint16_t)frame[csum_off + 1] << 8);
    if (sum != csum)
        return -1;

    view->cmd = (uint8_t)norm;
    view->payload = payload_len ? payload : NULL;
    view->payload_len = (uint16_t)payload_len;
    return 0;
}

void chip_decoder_init(chip_decoder_t *d)
{
    if (!d)
        return;
    memset(d, 0, sizeof(*d));
    d->flag = -1;
    d->state = 3;
}

static void decoder_reset(chip_decoder_t *d)
{
    d->write_ptr = 0;
    d->frame_start = 0;
    d->count = 0;
    d->flag = -1;
    d->ready = 0;
    d->state = 3;
}

static void ring_put(chip_decoder_t *d, uint8_t b)
{
    d->ring[d->write_ptr & (CHIP_DEFRAMER_RING - 1)] = b;
    d->write_ptr = (uint16_t)((d->write_ptr + 1) & (CHIP_DEFRAMER_RING - 1));
}

int chip_decoder_feed(chip_decoder_t *d, uint8_t byte, uint8_t *frame_out,
                      size_t frame_cap, size_t *frame_len)
{
    if (!d)
        return 2;
    if ((int16_t)d->count >= (int16_t)CHIP_DEFRAMER_RING)
        decoder_reset(d);

    switch (d->state) {
    case 0:
        if (byte == CHIP_SYNC0) {
            d->state = 1;
        } else if (byte == CHIP_ESC) {
            d->state = 2;
        } else {
            ring_put(d, byte);
            d->count++;
        }
        break;
    case 1:
        if (byte == CHIP_SYNC1) {
            d->state = 0;
            d->flag = 1;
            d->frame_start = d->write_ptr;
            ring_put(d, CHIP_SYNC0);
            ring_put(d, CHIP_SYNC1);
            d->count = 2;
        } else if (byte == CHIP_TRAILER1) {
            d->state = 3;
            if (d->count > 7) {
                ring_put(d, CHIP_TRAILER0);
                ring_put(d, byte);
                d->count = (uint16_t)(d->count + 2);
                d->ready = 1;
            }
        } else if (byte == CHIP_SYNC0) {
            d->flag = 1;
            d->frame_start = d->write_ptr;
            d->count = 0;
        } else {
            d->state = 3;
        }
        break;
    case 2:
        if (byte == CHIP_ESC_AA || byte == CHIP_ESC_DE) {
            d->state = 0;
            ring_put(d, byte == CHIP_ESC_AA ? CHIP_SYNC0 : CHIP_ESC);
            d->count++;
        } else if (byte == CHIP_SYNC0) {
            d->state = 1;
            d->flag = 1;
            d->frame_start = d->write_ptr;
            d->count = 0;
        } else {
            d->state = 3;
        }
        break;
    case 3:
        if (byte == CHIP_SYNC0) {
            d->state = 1;
            d->count = 0;
        }
        break;
    default:
        d->state = 3;
        break;
    }

    /* Replicate func_23048: extraction is attempted after every byte. */
    if (!d->ready)
        return 2;
    d->ready = 0;
    int16_t n = (int16_t)d->count;
    uint16_t start = d->frame_start;
    int16_t flag = d->flag;
    d->count = 0;

    if (flag != 1 || n < 0 || n > 0x400)
        return 2;
    if (!frame_out || !frame_len || (size_t)n > frame_cap)
        return 2;
    for (int i = 0; i < n; i++)
        frame_out[i] = d->ring[(start + i) & (CHIP_DEFRAMER_RING - 1)];

    if (n < 6)
        return 2;
    size_t len_field = (size_t)frame_out[2] |
                       (((size_t)frame_out[3] & 0x0Fu) << 8);
    if (len_field < 4 || len_field + 6 != (size_t)n)
        return 2;
    if (len_field - 4 > CHIP_MAX_PAYLOAD)
        return 2;
    *frame_len = (size_t)n;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Frame splitter (both directions, caller storage)                          */
/* ------------------------------------------------------------------------- */

void chip_splitter_init(chip_splitter_t *s, uint8_t *raw, size_t raw_cap,
                        uint8_t *payload, size_t payload_cap)
{
    if (!s)
        return;
    memset(s, 0, sizeof(*s));
    s->raw = raw;
    s->payload = payload;
    s->raw_cap = raw ? raw_cap : 0;
    s->payload_cap = payload ? payload_cap : 0;
}

int chip_splitter_push(chip_splitter_t *s, const uint8_t *in, size_t n)
{
    if (!s || (!s->raw && n))
        return -1;
    if (s->raw_len + n > s->raw_cap) {
        s->dropped += (uint32_t)s->raw_len;
        s->raw_len = 0;
        return -1;
    }
    if (n)
        memcpy(s->raw + s->raw_len, in, n);
    s->raw_len += n;
    return 0;
}

/* Walk the candidate starting at raw[i] (AA F0) and de-stuff until `want`
 * bytes are collected, all of them or until the buffer ends.  Returns the
 * number of de-stuffed bytes produced (up to cap) and the index just past the
 * last wire byte consumed. */
static size_t destuff_upto(const uint8_t *raw, size_t raw_len, size_t i,
                           uint8_t *out, size_t want, size_t *next)
{
    size_t got = 0;
    size_t j = i;
    while (j < raw_len && got < want) {
        uint8_t b = raw[j];
        if (b == CHIP_ESC) {
            if (j + 1 >= raw_len)
                break;
            if (raw[j + 1] == CHIP_ESC_AA)
                b = CHIP_SYNC0;
            else if (raw[j + 1] == CHIP_ESC_DE)
                b = CHIP_ESC;
            else
                break;
            j += 2;
        } else {
            j++;
        }
        out[got++] = b;
    }
    *next = j;
    return got;
}

/* Remove n bytes from the front of the buffer.  `junk` counts them as
 * discarded bytes (a resynchronisation), not as part of a frame. */
static void splitter_drop(chip_splitter_t *s, size_t n, int junk)
{
    if (n > s->raw_len)
        n = s->raw_len;
    if (n) {
        memmove(s->raw, s->raw + n, s->raw_len - n);
        s->raw_len -= n;
        if (junk)
            s->dropped += (uint32_t)n;
    }
}

int chip_splitter_pop(chip_splitter_t *s, chip_frame_view_t *view,
                      size_t *wire_len)
{
    if (!s || !view || !wire_len || !s->raw || !s->payload)
        return 0;

    for (;;) {
        /* Drop everything before the next sync. */
        size_t i = 0;
        while (i + 1 < s->raw_len &&
               !(s->raw[i] == CHIP_SYNC0 && s->raw[i + 1] == CHIP_SYNC1))
            i++;
        if (i)
            splitter_drop(s, i, 1);
        if (s->raw_len < 2)
            return 0;

        /* The length field and the type are the first four de-stuffed bytes;
         * they say how long the rest of the frame is. */
        uint8_t head[4];
        size_t next = 0;
        if (destuff_upto(s->raw, s->raw_len, 2, head, sizeof(head), &next) <
            sizeof(head))
            return 0;
        size_t len_field = (size_t)head[0] | (((size_t)head[1] & 0x0Fu) << 8);
        if (len_field < 4 || len_field - 4 > CHIP_TX_MAX_PAYLOAD) {
            splitter_drop(s, 1, 1);
            continue;
        }
        if (len_field + 2 > s->payload_cap)
            return -1;

        size_t wire_end = 0;
        size_t got = destuff_upto(s->raw, s->raw_len, 2, s->payload,
                                  len_field + 2, &wire_end);
        if (got < len_field + 2)
            return 0;
        if (wire_end + 1 >= s->raw_len)
            return 0; /* trailer not seen yet */
        if (s->raw[wire_end] != CHIP_TRAILER0 ||
            s->raw[wire_end + 1] != CHIP_TRAILER1) {
            splitter_drop(s, 1, 1);
            continue;
        }

        uint16_t sum = 0;
        for (size_t k = 0; k < len_field; k++)
            sum = (uint16_t)(sum + s->payload[k]);
        uint16_t csum = (uint16_t)s->payload[len_field] |
                        (uint16_t)((uint16_t)s->payload[len_field + 1] << 8);
        if (csum != sum) {
            splitter_drop(s, 1, 1);
            continue;
        }

        view->cmd = s->payload[2];
        view->payload_len = (uint16_t)(len_field - 4);
        view->payload = view->payload_len ? s->payload + 4 : NULL;
        *wire_len = wire_end + 2;
        splitter_drop(s, wire_end + 2, 0);
        return 1;
    }
}

void chip_obfuscate(uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        buf[i] = (uint8_t)(((b >> 3) | (b << 5)) ^ 0x59u);
    }
}

void chip_deobfuscate(uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = (uint8_t)(buf[i] ^ 0x59u);
        buf[i] = (uint8_t)((b << 3) | (b >> 5));
    }
}

/* ------------------------------------------------------------------------- */
/* Incoming command payloads (command ids 0x14..0x4d)                        */
/* ------------------------------------------------------------------------- */

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* libmnl func_7b40 packs four bytes from a 0x2b word as
 * (p[7]<<24)|(p[6]<<16)|p[8]|(p[9]<<8). */
static uint32_t pack_cmd2b_word(const uint8_t *p)
{
    return ((uint32_t)p[7] << 24) | ((uint32_t)p[6] << 16) |
           (uint32_t)p[8] | ((uint32_t)p[9] << 8);
}

/* func_7b40 0x8390 for the 0x41 blocks. */
static uint32_t pack_cmd41_word(const uint8_t *p)
{
    return ((uint32_t)p[6] << 24) | ((uint32_t)p[7] << 16) |
           (uint32_t)p[5] | ((uint32_t)p[4] << 8);
}

/* func_7b40 0x8546 for 0x4b/0x4d blocks. */
static uint32_t pack_cmd4x_word(const uint8_t *p)
{
    return ((uint32_t)p[8] << 24) | ((uint32_t)p[7] << 16) |
           (uint32_t)p[9] | ((uint32_t)p[10] << 8);
}

int chip_cmd2f_len(uint8_t sub)
{
    switch (sub) {
    case 0x04: return 4;
    case 0x05: return 2;
    case 0x06: return 6;
    case 0x07: return 4;
    case 0x08: return 4;
    case 0x09: return 12;
    case 0x0A: return 6;
    case 0x0B: return 6;
    case 0x0C: return 14;
    case 0x0D: return 414;
    case 0x0E: return 1;
    case 0x0F: return 4;
    case 0x10: return 10;
    case 0x11: return 4;
    case 0x12: return -1; /* stock code logs an error and copies nothing */
    case 0x13: return 10;
    default: return -1;
    }
}

static int copy_raw(uint8_t *dst, const uint8_t *src, size_t n)
{
    if (n)
        memcpy(dst, src, n);
    return 0;
}

int chip_decode_message(uint8_t cmd, const uint8_t *payload, size_t len,
                        chip_message_t *out)
{
    if (!out || (!payload && len))
        return -1;
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    out->cmd = cmd;
    out->payload = payload;
    out->len = (uint16_t)len;
    if (len > sizeof(out->raw))
        return -1;
    if (len)
        memcpy(out->raw, payload, len);

    int expected = -1;
    switch (cmd) {
    case 0x14: expected = 4; break;
    case 0x1D: expected = 2; break;
    case 0x28: expected = 8; break;
    case 0x29: expected = 57; break;
    case 0x2A: expected = 11; break;
    case 0x2B: expected = 46; break;
    case 0x2C: expected = 44; break;
    case 0x2E: expected = 40; break;
    case 0x2F:
        out->known = 1;
        if (len < 1) {
            out->valid = 0;
            return -1;
        }
        out->u.c2f.sub = payload[0];
        expected = chip_cmd2f_len(payload[0]);
        if (expected < 0) {
            out->expected_len = 0;
            out->valid = 0;
            return -1;
        }
        out->expected_len = (uint16_t)expected;
        out->u.c2f.expected_len = (uint16_t)expected;
        out->u.c2f.data = payload + 1;
        if (len != (size_t)expected) {
            out->valid = 0;
            return -1;
        }
        return 0;
    case 0x30:
        /* libmnl reserves 61 bytes at S+0xf8a (0x9c50: `movs r7, #61`) and
         * copies the payload only while it fits that destination (0x9cae
         * compares the received length with r7).  The length is therefore a
         * capacity, not a fixed payload size; the recorded chip sends 57. */
        out->known = 1;
        out->expected_len = 0;
        if (len > 61) {
            out->valid = 0;
            return -1;
        }
        copy_raw(out->u.c30.raw, payload, len);
        return 0;
    case 0x31: expected = 10; break;
    case 0x32: expected = 2; break;
    case 0x33: expected = 10; break;
    case 0x37: expected = 70; break;
    case 0x3A: expected = 5; break;
    case 0x3B: expected = 14; break;
    case 0x40: expected = 13; break;
    case 0x41: expected = 32; break;
    case 0x42: expected = 24; break;
    case 0x4A: expected = 10; break;
    case 0x4B: expected = 47; break;
    case 0x4C: expected = 10; break;
    case 0x4D: expected = 47; break;
    default:
        out->known = 0;
        out->expected_len = 0;
        return 0;
    }

    out->known = 1;
    out->expected_len = (uint16_t)expected;
    if (len != (size_t)expected) {
        out->valid = 0;
        return -1;
    }

    switch (cmd) {
    case 0x14: copy_raw(out->u.c14.flags, payload, 4); break;
    case 0x1D:
        out->u.c1d.sub = payload[0];
        out->u.c1d.arg = payload[1];
        break;
    case 0x28: copy_raw(out->u.c28.raw, payload, 8); break;
    case 0x29:
        out->u.c29.channel = payload[0];
        out->u.c29.remap = payload[1];
        copy_raw(out->u.c29.raw, payload + 2, 55);
        break;
    case 0x2A: copy_raw(out->u.c2a.raw, payload, 11); break;
    case 0x2B:
        copy_raw(out->u.c2b.header, payload, 6);
        for (int i = 0; i < 10; i++)
            out->u.c2b.word[i] = pack_cmd2b_word(payload + 4 * i);
        break;
    case 0x2C: copy_raw(out->u.c2c.raw, payload, 44); break;
    case 0x2E: copy_raw(out->u.c2e.raw, payload, 40); break;
    case 0x30: break; /* copied in the variable-length branch above */
    case 0x31:
        out->u.c31.field0 = rd_le16(payload);
        out->u.c31.field1 = rd_le16(payload + 2);
        copy_raw(out->u.c31.tail, payload + 4, 6);
        break;
    case 0x32: out->u.c32.value = rd_le16(payload); break;
    case 0x33:
        out->u.c33.value = rd_le16(payload);
        copy_raw(out->u.c33.tail, payload + 2, 8);
        break;
    case 0x37: copy_raw(out->u.c37.raw, payload, 70); break;
    case 0x3A: copy_raw(out->u.c3a.raw, payload, 5); break;
    case 0x3B: copy_raw(out->u.c3b.raw, payload, 14); break;
    case 0x40: copy_raw(out->u.c40.raw, payload, 13); break;
    case 0x41:
        copy_raw(out->u.c41.header, payload, 4);
        for (int i = 0; i < 7; i++)
            out->u.c41.word[i] = pack_cmd41_word(payload + 4 * i);
        break;
    case 0x42: copy_raw(out->u.c42.raw, payload, 24); break;
    case 0x4A: copy_raw(out->u.c4a.raw, payload, 10); break;
    case 0x4B:
        copy_raw(out->u.c4b.header, payload, 7);
        for (int i = 0; i < 10; i++)
            out->u.c4b.word[i] = pack_cmd4x_word(payload + 4 * i);
        break;
    case 0x4C: copy_raw(out->u.c4c.raw, payload, 10); break;
    case 0x4D:
        copy_raw(out->u.c4d.header, payload, 7);
        for (int i = 0; i < 10; i++)
            out->u.c4d.word[i] = pack_cmd4x_word(payload + 4 * i);
        break;
    default: break;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Measurement fields (func_7b40 0x7b40, transmit time 0x34170)               */
/* ------------------------------------------------------------------------- */

uint32_t chip_rd_split32(const uint8_t *p)
{
    return ((uint32_t)p[1] << 24) | ((uint32_t)p[0] << 16) |
           ((uint32_t)p[3] << 8) | (uint32_t)p[2];
}

void chip_wr_split32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 16);
    p[1] = (uint8_t)(v >> 24);
    p[2] = (uint8_t)v;
    p[3] = (uint8_t)(v >> 8);
}

static void wr_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

int chip_meas_decode(const uint8_t *p, size_t len, chip_meas_t *m)
{
    if (!p || !m || len < 57)
        return -1;
    memset(m, 0, sizeof(*m));
    m->slot = p[0];
    m->svid = p[1];
    m->system = p[2];
    m->cn0 = p[3];
    m->b4 = p[4];
    m->b5 = p[5];
    m->quality = p[6];
    m->flags = rd_le16(p + 7);
    m->b9 = rd_le16(p + 9);
    m->lock_ms = rd_le16(p + 12);
    m->b14 = rd_le16(p + 14);
    m->b16 = rd_le16(p + 16);
    m->state = p[18];
    m->b19 = rd_le16(p + 19);
    m->epochs = chip_rd_split32(p + 21);
    m->chips = chip_rd_split32(p + 25);
    m->chip_frac = rd_le16(p + 29);
    m->range_rate = (int32_t)chip_rd_split32(p + 31);
    m->adr_cycles = (int32_t)chip_rd_split32(p + 35);
    m->adr_frac = rd_le16(p + 39);
    m->b41 = rd_le16(p + 41);
    m->b43 = p[43];
    m->b45 = p[45];
    m->b47 = (int16_t)rd_le16(p + 47);
    m->b49 = rd_le16(p + 49);
    m->b51 = rd_le16(p + 51);
    m->b53 = rd_le16(p + 53);
    m->b55 = rd_le16(p + 55);
    return 0;
}

void chip_meas_encode(const chip_meas_t *m, uint8_t p[57])
{
    memset(p, 0, 57);
    p[0] = m->slot;
    p[1] = m->svid;
    p[2] = m->system;
    p[3] = m->cn0;
    p[4] = m->b4;
    p[5] = m->b5;
    p[6] = m->quality;
    wr_le16(p + 7, m->flags);
    wr_le16(p + 9, m->b9);
    wr_le16(p + 12, m->lock_ms);
    wr_le16(p + 14, m->b14);
    wr_le16(p + 16, m->b16);
    p[18] = m->state;
    wr_le16(p + 19, m->b19);
    chip_wr_split32(p + 21, m->epochs);
    chip_wr_split32(p + 25, m->chips);
    wr_le16(p + 29, m->chip_frac);
    chip_wr_split32(p + 31, (uint32_t)m->range_rate);
    chip_wr_split32(p + 35, (uint32_t)m->adr_cycles);
    wr_le16(p + 39, m->adr_frac);
    wr_le16(p + 41, m->b41);
    p[43] = m->b43;
    p[45] = m->b45;
    wr_le16(p + 47, (uint16_t)m->b47);
    wr_le16(p + 49, m->b49);
    wr_le16(p + 51, m->b51);
    wr_le16(p + 53, m->b53);
    wr_le16(p + 55, m->b55);
}

int chip_meas_sync_level(const chip_meas_t *m)
{
    static const struct {
        uint16_t mask;
        int level;
    } lv[] = {{0x888, 17}, {0x088, 16}, {0x848, 15}, {0x048, 14},
              {0x028, 13}, {0x018, 12}, {0x00c, 11}, {0x00a, 10}};
    if (!m || m->svid == 0 || m->state == 0)
        return 0;
    for (size_t i = 0; i < sizeof(lv) / sizeof(lv[0]); i++)
        if ((m->flags & lv[i].mask) == lv[i].mask)
            return lv[i].level;
    return (uint16_t)(m->state - 4) > 1 ? 1 : 2;
}

int chip_meas_usable(const chip_meas_t *m)
{
    if (!m || m->svid == 0)
        return 0;
    if (!(m->system & (CHIP_SYS_GPS | CHIP_SYS_QZSS)))
        return 0;
    if (m->state != 5 || m->lock_ms == 0)
        return 0;
    if (chip_meas_sync_level(m) < 10)
        return 0;
    return m->quality > 63 || (m->quality > 48 && m->cn0 > 23);
}

double chip_meas_tx_time(const chip_meas_t *m)
{
    /* same operations and order as 0x34170 (signed epochs and chips) */
    double t = (double)(int32_t)m->chips + (double)m->chip_frac * (1.0 / 65536.0);
    t = t / 1023000.0 + (double)(int32_t)m->epochs * 1.5;
    while (t >= 604800.0)
        t -= 604800.0;
    while (t < 0.0)
        t += 604800.0;
    return t;
}

double chip_meas_prr(const chip_meas_t *m)
{
    return -(double)m->range_rate / 65536.0;
}

double chip_meas_code_phase(const chip_meas_t *m)
{
    return (double)(m->chips % 1023u) + (double)m->chip_frac / 65536.0;
}

uint32_t chip_epoch_tick_ms(uint8_t cmd, const uint8_t *p, size_t len)
{
    if (cmd == 0x28 && len >= 5)
        return chip_rd_split32(p + 1);
    if (cmd == 0x2C && len >= 4)
        return chip_rd_split32(p);
    return 0;
}

int chip_nav_head(const uint8_t *p, size_t len, chip_nav_head_t *h)
{
    if (!p || !h || len < 46)
        return -1;
    h->head = rd_le16(p);
    h->svid = rd_le16(p + 2);
    h->page = p[4];
    return 0;
}
