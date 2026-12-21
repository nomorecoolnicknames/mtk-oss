// SPDX-License-Identifier: Apache-2.0
//
// Builds of MediaTek's libmnl.so the open mnld knows, for the MT6735 family on kernel 3.18.
// The daemon needs three regions of the phone's own libmnl.so at run time (the chip engine
// image and two small tables, components/gnss/SPEC.md); libmnl has no symbols for them, so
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

struct gnss_libmnl_release {
    const char* file_sha256;
    long download_offset;
    long download_size;
    const char* download_sha256;
    long config_table_offset;
    const char* config_table_sha256;
    long sv_order_offset;
    const char* sv_order_sha256;
};

static const struct gnss_libmnl_release gnss_libmnl_releases[] = {
    // MT6735 family, Android 6.0 (seen on the Ctyon CT07, F1_S1_180716): the config table
    // starts .rodata, the image follows it.
    {"71b3b84fd17045b1aa3122ce38e38873100e676133ee51d57890bb8d97b126bc",
     0xbb4b4, 61440, "328079f960a0579111d36286403987e5b60535e2e43fdb4208b0a1c9843fbe37",
     0xbb180, "c76b4b10741ffdead8953609ea63222072df4ee82d077e2bb0f74bbfab57e5cd",
     0x1b7634, "fdf79c5ec3f7258a90cdf4dfb48a0346ca4c6faad8c3cf8ec37f2d7fe05bda79"},
};

#endif
