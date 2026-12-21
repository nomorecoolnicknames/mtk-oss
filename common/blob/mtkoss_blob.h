// SPDX-License-Identifier: Apache-2.0
//
// Reading data that only exists inside a phone's own stock library, at run time, without
// per-phone offsets: by exported symbol, or through a table of known builds of the library.
// Nothing read here is ever part of this repository.

#ifndef MTKOSS_BLOB_H
#define MTKOSS_BLOB_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// SHA-256 of a buffer.
void mtkoss_sha256(const uint8_t* data, size_t len, uint8_t out[32]);
// Lower-case hex of a SHA-256 digest, 65 bytes with the terminator.
void mtkoss_sha256_hex(const uint8_t md[32], char hex[65]);
// SHA-256 of a whole file as hex. Returns 0, or -1 if the file cannot be read.
int mtkoss_blob_file_sha256(const char* path, char hex[65]);

// Finds an exported symbol of a 32-bit ELF shared library and turns its address into a
// file offset. Returns 0 and sets *offset and *size, or -1 (no such file, not ELF32, no such
// symbol, or the symbol is not backed by file bytes).
int mtkoss_blob_symbol(const char* path, const char* name, long* offset, long* size);

// Reads size bytes at offset. If sha256 is non-empty the bytes must hash to it. Returns a
// malloc'ed buffer, or NULL with a message in why (at least 128 bytes).
uint8_t* mtkoss_blob_read(const char* path, long offset, long size, const char* sha256,
                          char* why, size_t whylen);

// The first path of a blank-separated list that exists, or NULL.
const char* mtkoss_blob_first(const char* paths, char* buf, size_t buflen);

#ifdef __cplusplus
}
#endif

#endif  // MTKOSS_BLOB_H
