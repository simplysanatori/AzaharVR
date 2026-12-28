/* Copyright 2026 AzaharVR contributors
 * Licensed under GPLv2 or any later version
 * Refer to the misc/licenses/gplv2.txt file included.
 *
 * AzaharVR dsmods: xdelta3 (VCDIFF) decoding, over the vendored xdelta3 3.1.0 (xdelta3/). C, so
 * xdelta3.c compiles as it was written. Use core/homebrew/rom_patch.h from C++. */

#ifndef AZVR_ROM_PATCH_XDELTA_H
#define AZVR_ROM_PATCH_XDELTA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Receives the patched file in order, a piece at a time. Returns 0 to go on, else stops. */
typedef int (*azvr_xd3_write_fn)(void* ctx, const uint8_t* data, size_t size);

/* Applies `patch` to `source` (the whole base file in memory), writing the result through
 * `write`. Every window's Adler-32 is checked when the patch carries one. Stops with an error
 * past `max_output` bytes, on a cut-off or malformed patch, or when `write` returns non-zero.
 * Returns 0 on success; otherwise writes why into `error` (`error_size` bytes, NUL-terminated).
 * The caller runs xz_crc32_init() and xz_crc64_init() once before the first call. */
int azvr_xd3_decode(const uint8_t* source, size_t source_size, const uint8_t* patch,
                    size_t patch_size, azvr_xd3_write_fn write, void* ctx, uint64_t max_output,
                    char* error, size_t error_size);

#ifdef __cplusplus
}
#endif

#endif /* AZVR_ROM_PATCH_XDELTA_H */
