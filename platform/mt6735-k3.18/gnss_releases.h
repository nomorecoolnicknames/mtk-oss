// SPDX-License-Identifier: Apache-2.0
//
// Builds of MediaTek's libmnl.so the open mnld knows, for the MT6735 family.
// The daemon needs three regions of the phone's own libmnl.so at run time (the engine image of
// the phone's chip and two small tables, components/gnss/SPEC.md); libmnl has no symbols for them, so
// their place is recorded per build of the library, keyed by the SHA-256 of the whole file.
// This is a list of MediaTek releases, not of phones: every phone that ships the same libmnl
// build is covered by one row. Only numbers and hashes are here, never bytes of the library.
// A phone with a build that is not listed logs the file's hash; gnss.conf can then give the
// chip.download_* / chip.config_table_* / chip.sv_order_* keys, and a new row can be added.

#ifndef MTKOSS_PLATFORM_GNSS_RELEASES_H
#define MTKOSS_PLATFORM_GNSS_RELEASES_H

// Where libmnl.so may live, first match wins.
#define GNSS_DEFAULT_LIBMNL_FILES \
    "/vendor/lib/libmnl.so /system/vendor/lib/libmnl.so /system/lib/libmnl.so"

// How libmnl treats each chip of the family (components/gnss/SPEC.md 7.4).  The id is the one
// the kernel's WMT driver reports and the WMT loader publishes as GNSS_CHIPID_PROPERTY.
#define GNSS_CHIPID_PROPERTY "persist.mtk.wcn.combo.chipid"
#define GNSS_CHIPID_TRIES 21          // as the stock daemon waits for it (SPEC.md 2.1)
#define GNSS_CHIPID_INTERVAL_MS 200

struct gnss_chip {
    int id;
    int gnss_mode;    // 08/106 bytes 58..59
    int clock_flags;  // always set in the clock block's flags word, next to the LNA bit
    int glonass;      // GLONASS slots 1..14 follow the GPS list in frame 0x03
};

static const struct gnss_chip gnss_chips[] = {
    {0x0321, 3, 0, 1},  // MT6735, MT6737T
    {0x0335, 5, 4, 0},  // MT6735M, MT6737M
    {0x0337, 3, 0, 1},  // MT6753
};

// The engine image of one chip.  The eight bytes in front of it are its header.
struct gnss_libmnl_image {
    int chip_id;
    long offset;
    long size;
    const char* sha256;
};

#define GNSS_LIBMNL_IMAGES 4

struct gnss_libmnl_release {
    const char* file_sha256;
    struct gnss_libmnl_image images[GNSS_LIBMNL_IMAGES];
    long config_table_offset;
    const char* config_table_sha256;
    long sv_order_offset;
    const char* sv_order_sha256;
    int interval_ms;  // argument of 05/5 subcommand 15 in the engine start; 0: not sent
};

#define GNSS_IMAGE_328079F9 "328079f960a0579111d36286403987e5b60535e2e43fdb4208b0a1c9843fbe37"
#define GNSS_TABLE_CD9E17F3 "cd9e17f335b314c60424899e0c72e925f1a20e81b74dd5822e56835a4aed8e94"
#define GNSS_ORDER_FDF79C5E "fdf79c5ec3f7258a90cdf4dfb48a0346ca4c6faad8c3cf8ec37f2d7fe05bda79"

static const struct gnss_libmnl_release gnss_libmnl_releases[] = {
    // MT6735 family, Android 6.0. The same file on the Ctyon CT07 and, as shipped, the Meizu M5c.
    {"71b3b84fd17045b1aa3122ce38e38873100e676133ee51d57890bb8d97b126bc",
     {{0x0321, 0xbb4b4, 61440, GNSS_IMAGE_328079F9},
      {0x0335, 0x1393ca, 45056,
       "805719df29b0ce72f8f836f120fe08d6097ce4bc5b37f456a3950b01c1efcf00"},
      {0x0337, 0xbb4b4, 61440, GNSS_IMAGE_328079F9}},
     0xbb180, GNSS_TABLE_CD9E17F3, 0x1b7634, GNSS_ORDER_FDF79C5E, 0},
    // MT6735 family, Android 7 (the Meizu M5c's LineageOS vendor files).
    {"a9d0a9ec77d5255d912c61019b7ee03fc5fb83d2b33abe183a3a612bca8da6d2",
     {{0x0321, 0xe7cd6, 61440, GNSS_IMAGE_328079F9},
      {0x0335, 0x1e7510, 45056,
       "7f0592bf562094fe05ec130ac0505ef1493ccac467b6edefd5995d2ea0b82b43"},
      {0x0337, 0xe7cd6, 61440, GNSS_IMAGE_328079F9}},
     0xcff40, GNSS_TABLE_CD9E17F3, 0x20e3e4, GNSS_ORDER_FDF79C5E, 1000},
};

#endif
