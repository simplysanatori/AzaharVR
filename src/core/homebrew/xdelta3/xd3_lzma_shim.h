/* Copyright 2026 AzaharVR contributors
 * Licensed under GPLv2 or any later version
 * Refer to the misc/licenses/gplv2.txt file included.
 *
 * AzaharVR hackdex: the part of liblzma's API that xdelta3-lzma.h uses to DECODE, over XZ Embedded
 * (../xz). xdelta3's LZMA secondary compression writes a whole .xz stream (LZMA2, no check) per
 * section, which XZ Embedded reads. Encoding is not offered: the two encoder calls fail.
 *
 * Kept to liblzma's behaviour where xdelta3 depends on it: a call stops when the output is full
 * (LZMA_OK, even if the stream's footer has not been read yet), a call that can make no progress
 * fails, and the stream's end before the output is full fails (xdelta3 knows each section's size).
 * The caller runs xz_crc32_init() and xz_crc64_init() once before the first decode. */

#ifndef AZVR_XD3_LZMA_SHIM_H
#define AZVR_XD3_LZMA_SHIM_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../xz/xz.h"

typedef enum {
    LZMA_OK = 0,
    LZMA_STREAM_END = 1,
    LZMA_NO_CHECK = 2,
    LZMA_MEM_ERROR = 5,
    LZMA_DATA_ERROR = 9,
    LZMA_BUF_ERROR = 10,
    LZMA_PROG_ERROR = 11
} lzma_ret;

typedef enum { LZMA_RUN = 0 } lzma_action;
typedef enum { LZMA_CHECK_NONE = 0 } lzma_check;
typedef uint64_t lzma_vli;

#define LZMA_VLI_UNKNOWN UINT64_MAX
#define LZMA_FILTER_LZMA2 0x21
#define LZMA_TELL_NO_CHECK 0x01

/* The largest LZMA2 dictionary a section may ask for. xdelta3's presets use at most 64 MiB. */
#define AZVR_XD3_LZMA_DICT_MAX (64u << 20)

typedef struct {
    uint32_t dict_size; /* unused: only the encoder reads options */
} lzma_options_lzma;

typedef struct {
    lzma_vli id;
    void* options;
} lzma_filter;

typedef struct {
    const uint8_t* next_in;
    size_t avail_in;
    uint8_t* next_out;
    size_t avail_out;
    struct xz_dec* azvr_dec; /* zeroed by xdelta3's memset before lzma_stream_decoder */
} lzma_stream;

static int lzma_lzma_preset(lzma_options_lzma* options, uint32_t preset) {
    (void)options;
    (void)preset;
    return 1; /* no encoder */
}

static lzma_ret lzma_stream_encoder(lzma_stream* strm, const lzma_filter* filters,
                                    lzma_check check) {
    (void)strm;
    (void)filters;
    (void)check;
    return LZMA_PROG_ERROR;
}

static lzma_ret lzma_stream_decoder(lzma_stream* strm, uint64_t memlimit, uint32_t flags) {
    (void)memlimit;
    (void)flags;
    strm->azvr_dec = xz_dec_init(XZ_DYNALLOC, AZVR_XD3_LZMA_DICT_MAX);
    return strm->azvr_dec != NULL ? LZMA_OK : LZMA_MEM_ERROR;
}

static lzma_ret lzma_code(lzma_stream* strm, lzma_action action) {
    struct xz_buf b;
    enum xz_ret r;
    (void)action;
    if (strm->azvr_dec == NULL) {
        return LZMA_PROG_ERROR;
    }
    if (strm->avail_out == 0) {
        return LZMA_OK;
    }
    b.in = strm->next_in;
    b.in_pos = 0;
    b.in_size = strm->avail_in;
    b.out = strm->next_out;
    b.out_pos = 0;
    b.out_size = strm->avail_out;
    r = xz_dec_run(strm->azvr_dec, &b);
    strm->next_in += b.in_pos;
    strm->avail_in -= b.in_pos;
    strm->next_out += b.out_pos;
    strm->avail_out -= b.out_pos;
    switch (r) {
    case XZ_OK:
    case XZ_UNSUPPORTED_CHECK: /* liblzma's LZMA_TELL_*_CHECK: not an error */
        if (b.in_pos == 0 && b.out_pos == 0) {
            return LZMA_BUF_ERROR; /* no progress: a cut-off section */
        }
        return LZMA_OK;
    case XZ_STREAM_END:
        /* The section's data is whole; xdelta3 asked for exactly its size. */
        return strm->avail_out == 0 ? LZMA_OK : LZMA_DATA_ERROR;
    case XZ_MEM_ERROR:
    case XZ_MEMLIMIT_ERROR:
        return LZMA_MEM_ERROR;
    case XZ_BUF_ERROR:
        return LZMA_BUF_ERROR;
    default:
        return LZMA_DATA_ERROR;
    }
}

static void lzma_end(lzma_stream* strm) {
    /* liblzma's lzma_end takes NULL: xdelta3 destroys streams it never allocated. */
    if (strm != NULL && strm->azvr_dec != NULL) {
        xz_dec_end(strm->azvr_dec);
        strm->azvr_dec = NULL;
    }
}

#endif /* AZVR_XD3_LZMA_SHIM_H */
