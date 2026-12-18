// SPDX-License-Identifier: Apache-2.0
/*
 * Byte-exactness of the frames the vendor configuration puts on the wire.
 * This is not the differential test; it pins the script, frames, address
 * order and record offsets against the contract in SPEC.md sections 20-24.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <connectivity_bt_tables.h>

#include "../bt_radio.h"

using namespace connbt;

static int g_fail;

static void expect(const char* what, const uint8_t* got, size_t got_len, const char* hex) {
    uint8_t want[64];
    size_t want_len = 0;
    const char* p = hex;

    while (*p && want_len < sizeof(want)) {
        unsigned v;
        if (sscanf(p, "%2x", &v) != 1) break;
        want[want_len++] = (uint8_t)v;
        p += 2;
    }
    if (got_len != want_len || memcmp(got, want, want_len) != 0) {
        printf("FAIL %s: got ", what);
        for (size_t i = 0; i < got_len; i++) printf("%02x", got[i]);
        printf(", want %s\n", hex);
        g_fail = 1;
        return;
    }
    printf("PASS %s = %s\n", what, hex);
}

/* Build the frame the sequencer would hand to the transport: H4 type byte plus
 * cmd.len bytes of command. */
static size_t frame_of(const Command& cmd, uint8_t* out) {
    out[0] = 0x01;
    memcpy(&out[1], cmd.data, cmd.len);
    return (size_t)cmd.len + 1;
}

int main(void) {
    Record rec;
    Command cmd;
    uint8_t frame[64];
    size_t len;
    int i;

    memset(&rec, 0, sizeof(rec));
    /* Synthetic record used by the Bluetooth test scenarios. */
    const uint8_t addr[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    const uint8_t radio[6] = {0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6};
    const uint8_t sleep[7] = {0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7};
    const uint8_t txpw[3] = {0xf1, 0xf2, 0xf3};
    memcpy(rec.addr, addr, 6);
    rec.voice[0] = 0xa1;
    rec.codec[0] = 0xb1;
    rec.codec[1] = 0xb2;
    memcpy(rec.radio, radio, 6);
    memcpy(rec.sleep, sleep, 7);
    rec.btftr[0] = 0xe1;
    memcpy(rec.txpw, txpw, 3);

    /* The script, in the stock order. */
    if (kScriptLen != 7) {
        printf("FAIL script length %d, want 7\n", kScriptLen);
        g_fail = 1;
    }
    static const uint16_t want_opcodes[7] = {0x1009, 0xFC1A, 0xFC79, 0xFC93,
                                             0xFC7A, 0x0C03, 0xFCBE};
    for (i = 0; i < kScriptLen && i < 7; i++) {
        if (kScript[i].opcode != want_opcodes[i]) {
            printf("FAIL script[%d] opcode 0x%04x, want 0x%04x\n", i, kScript[i].opcode,
                   want_opcodes[i]);
            g_fail = 1;
        }
    }
    if (!g_fail) printf("PASS script order 1009 fc1a fc79 fc93 fc7a 0c03 fcbe\n");

    /* One frame per step, byte for byte. */
    memset(&cmd, 0, sizeof(cmd));
    kScript[0].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Read_BD_ADDR", frame, len, "01091000");

    memset(&cmd, 0, sizeof(cmd));
    kScript[1].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Set_Local_BD_Addr", frame, len, "011afc06665544332211");

    memset(&cmd, 0, sizeof(cmd));
    kScript[2].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Set_Radio", frame, len, "0179fc06c1c2c3c4c5c6");

    memset(&cmd, 0, sizeof(cmd));
    kScript[3].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Set_TX_Power_Offset", frame, len, "0193fc03f1f2f3");

    memset(&cmd, 0, sizeof(cmd));
    kScript[4].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Set_Sleep_Timeout", frame, len, "017afc07d1d2d3d4d5d6d7");

    memset(&cmd, 0, sizeof(cmd));
    kScript[5].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Reset", frame, len, "01030c00");

    /* 0xFCBE carries the syslog property: "1" -> 5, anything else -> 0.  The
     * property is whatever the environment answers, so only the propertyless
     * case is pinned here; the enabled byte is covered by the differential
     * case bt_syslog_on, where both implementations read "1". */
    memset(&cmd, 0, sizeof(cmd));
    kScript[6].build(&cmd, rec);
    len = frame_of(cmd, frame);
    expect("Set_FW_SysLog(not enabled)", frame, len, "01befc0100");

    /* Address order: NVRAM is display order, the HCI parameter is reversed,
     * and the round trip has to be the identity (SPEC.md section 24: the address is passed on
     * unchanged, so a mistake here changes the device's identity). */
    uint8_t param[6], back[6];
    AddressToHciParam(rec.addr, param);
    AddressFromHciParam(param, back);
    if (memcmp(param, "\x66\x55\x44\x33\x22\x11", 6) != 0 || memcmp(back, rec.addr, 6) != 0) {
        printf("FAIL address round trip\n");
        g_fail = 1;
    } else {
        printf("PASS address round trip (HCI parameter is the reverse)\n");
    }

    /* Which addresses count as "stored". */
    uint8_t zero[6] = {0, 0, 0, 0, 0, 0};
    if (ClassifyAddress(zero) != kAddrZero ||
        ClassifyAddress(connectivity_bt_placeholder_addrs[0]) != kAddrPlaceholder ||
        ClassifyAddress(addr) != kAddrStored) {
        printf("FAIL address classification\n");
        g_fail = 1;
    } else {
        printf("PASS address classification (zero / placeholder / stored)\n");
    }

    /* Record layout, the offsets the builders rely on. */
    if (offsetof(Record, radio) != 12 || offsetof(Record, sleep) != 18 ||
        offsetof(Record, txpw) != 27 || sizeof(Record) != 64) {
        printf("FAIL record layout\n");
        g_fail = 1;
    } else {
        printf("PASS record layout (radio 12, sleep 18, txpw 27, 64 bytes)\n");
    }

    return g_fail;
}
