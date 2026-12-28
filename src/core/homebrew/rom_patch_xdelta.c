/* Copyright 2026 AzaharVR contributors
 * Licensed under GPLv2 or any later version
 * Refer to the misc/licenses/gplv2.txt file included.
 *
 * AzaharVR dsmods: the one translation unit that compiles xdelta3 3.1.0 (decoder only, all three
 * secondary compressors: DJW, FGK and LZMA over XZ Embedded). */

/* xdelta3.h reads these instead of a configure script's config.h. No system header comes before
 * xdelta3.c: it sets the feature macros (_POSIX_SOURCE...) the system headers read. */
#if defined(_WIN64) || (defined(__SIZEOF_SIZE_T__) && __SIZEOF_SIZE_T__ == 8)
#define SIZEOF_SIZE_T 8
#else
#define SIZEOF_SIZE_T 4
#endif
#define SIZEOF_UNSIGNED_INT 4
#if defined(_WIN32) || (defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 4)
#define SIZEOF_UNSIGNED_LONG 4
#else
#define SIZEOF_UNSIGNED_LONG 8
#endif
#define SIZEOF_UNSIGNED_LONG_LONG 8

#define XD3_ENCODER 0
#define XD3_MAIN 0
#define REGRESSION_TEST 0
#define VCDIFF_TOOLS 0
#define XD3_DEBUG 0
#define SECONDARY_DJW 1
#define SECONDARY_FGK 1
#define SECONDARY_LZMA 1

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define PRINTF_ATTRIBUTE(x, y) /* the default is GCC's __attribute__ */
#endif

#include "xdelta3/xdelta3.c"

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "rom_patch_xdelta.h"

static void azvr_set_error(char* error, size_t error_size, const char* what, const char* detail) {
    if (error == NULL || error_size == 0) {
        return;
    }
    if (detail != NULL && detail[0] != '\0') {
        snprintf(error, error_size, "%s: %s", what, detail);
    } else {
        snprintf(error, error_size, "%s", what);
    }
}

int azvr_xd3_decode(const uint8_t* source, size_t source_size, const uint8_t* patch,
                    size_t patch_size, azvr_xd3_write_fn write, void* ctx, uint64_t max_output,
                    char* error, size_t error_size) {
    xd3_stream stream;
    xd3_config config;
    xd3_source src;
    uint64_t written = 0;
    int windows = 0;
    int ret;
    int result = -1;

    if (error != NULL && error_size > 0) {
        error[0] = '\0';
    }
    if (patch == NULL || patch_size == 0 || write == NULL) {
        azvr_set_error(error, error_size, "The patch is empty", NULL);
        return -1;
    }
    if ((uint64_t)source_size > (uint64_t)(usize_t)-1) {
        azvr_set_error(error, error_size, "The game is too big", NULL);
        return -1;
    }

    memset(&stream, 0, sizeof(stream));
    memset(&config, 0, sizeof(config));
    memset(&src, 0, sizeof(src));

    if ((ret = xd3_config_stream(&stream, &config)) != 0) {
        azvr_set_error(error, error_size, "Could not start the patcher", stream.msg);
        xd3_free_stream(&stream);
        return -1;
    }

    /* The whole base file is one block, so the decoder never asks for another. */
    if (source != NULL && source_size > 0) {
        src.blksize = (usize_t)source_size;
        src.onblk = (usize_t)source_size;
        src.curblk = source;
        src.curblkno = 0;
        src.max_winsize = (usize_t)source_size;
        if ((ret = xd3_set_source_and_size(&stream, &src, (xoff_t)source_size)) != 0) {
            azvr_set_error(error, error_size, "Could not read the game", stream.msg);
            goto done;
        }
    }

    /* All of the patch at once; XD3_FLUSH says no more follows. */
    xd3_set_flags(&stream, stream.flags | XD3_FLUSH);
    xd3_avail_input(&stream, patch, (usize_t)patch_size);

    for (;;) {
        ret = xd3_decode_input(&stream);
        switch (ret) {
        case XD3_INPUT:
            /* The patch is used up: it must end between windows. */
            if (xd3_close_stream(&stream) != 0) {
                azvr_set_error(error, error_size, "The patch is cut off", stream.msg);
                goto done;
            }
            if (windows == 0) {
                azvr_set_error(error, error_size, "The patch is empty", NULL);
                goto done;
            }
            result = 0;
            goto done;
        case XD3_OUTPUT:
            if (stream.avail_out > 0) {
                written += stream.avail_out;
                if (written > max_output) {
                    azvr_set_error(error, error_size, "The patched game would be too big", NULL);
                    goto done;
                }
                if (write(ctx, stream.next_out, stream.avail_out) != 0) {
                    azvr_set_error(error, error_size, "Could not write the patched game", NULL);
                    goto done;
                }
            }
            xd3_consume_output(&stream);
            break;
        case XD3_GETSRCBLK:
            /* Only a patch that reads past the base file's end asks for another block. */
            azvr_set_error(error, error_size, "The patch is for a different game",
                           "it reads past the end of the game");
            goto done;
        case XD3_GOTHEADER:
        case XD3_WINSTART:
            break;
        case XD3_WINFINISH:
            windows++;
            break;
        default:
            azvr_set_error(error, error_size, "The patch did not apply", stream.msg);
            goto done;
        }
    }

done:
    xd3_free_stream(&stream);
    return result;
}
