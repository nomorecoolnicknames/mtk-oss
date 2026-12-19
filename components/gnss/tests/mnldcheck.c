// SPDX-License-Identifier: Apache-2.0
//
// Reads what the mnld test captured and prints its structure, one line per
// item, so run.sh can compare it with a committed expectation:
//
//   mnldcheck tx <capture>     one line per frame: "tx cmd=XX plen=N"
//   mnldcheck nmea <capture>   one line per sentence: "nmea $GNGGA"
//
// Payload bytes are never printed: the comparison is over command ids, sizes
// and order.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chip_stream.h"

static int dump_tx(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return 1;
    }
    static uint8_t raw[8192];
    static uint8_t payload[CHIP_SPLITTER_PAYLOAD_MAX];
    chip_splitter_t sp;
    chip_splitter_init(&sp, raw, sizeof(raw), payload, sizeof(payload));
    uint8_t buf[512];
    size_t n;
    chip_frame_view_t v;
    size_t wire = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (chip_splitter_push(&sp, buf, n) != 0) {
            printf("overflow\n");
            fclose(f);
            return 1;
        }
        while (chip_splitter_pop(&sp, &v, &wire) == 1)
            printf("tx cmd=%02x plen=%u\n", v.cmd, v.payload_len);
    }
    if (sp.raw_len)
        printf("trailing=%zu\n", sp.raw_len);
    fclose(f);
    return 0;
}

static int dump_nmea(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return 1;
    }
    char line[256];
    size_t used = 0;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\r')
            continue;
        if (c == '\n') {
            line[used] = '\0';
            if (used > 3 && line[0] == '$') {
                size_t k = 1;
                while (line[k] && line[k] != ',' && line[k] != '*')
                    k++;
                line[k] = '\0';
                printf("nmea %s\n", line);
            }
            used = 0;
            continue;
        }
        if (used + 1 < sizeof(line))
            line[used++] = (char)c;
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: mnldcheck tx|nmea <capture>\n");
        return 2;
    }
    if (strcmp(argv[1], "tx") == 0)
        return dump_tx(argv[2]);
    if (strcmp(argv[1], "nmea") == 0)
        return dump_nmea(argv[2]);
    fprintf(stderr, "unknown mode %s\n", argv[1]);
    return 2;
}
