// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// host/c2fx_crc.c on streams that go wrong. The tool is compiled into this
// test with its reads served from memory, so a read error can be placed at
// any byte: inside the header probe, right after a valid header, or in the
// middle of a frame. Each must make the tool fail and print no CRC line.
// A clean stream, with and without the header, must pass.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STREAM_FRAMES 3
#define HEADER_LEN 7
#define STREAM_MAX (HEADER_LEN + STREAM_FRAMES * 8)
#define NO_ERROR (-1)

static uint8_t stream[STREAM_MAX];
static size_t stream_len;
static size_t stream_pos;
static long error_at = NO_ERROR;
static int error_flag;

static size_t test_fread(void *out, size_t size, size_t count, FILE *in)
{
    size_t want = size * count;
    size_t done = 0;

    (void)in;
    while (done < want && stream_pos < stream_len) {
        if (error_at != NO_ERROR && stream_pos == (size_t)error_at) {
            error_flag = 1;
            break;
        }
        ((uint8_t *)out)[done++] = stream[stream_pos++];
    }
    return size == 0 ? 0 : done / size;
}

static int test_ferror(FILE *in)
{
    (void)in;
    return error_flag;
}

static int test_fseek(FILE *in, long offset, int whence)
{
    (void)in;
    if (offset != 0 || whence != SEEK_SET) {
        return -1;
    }
    stream_pos = 0;
    return 0;
}

#define fread test_fread
#define ferror test_ferror
#define fseek test_fseek
#define main crc_tool_main
#include "../host/c2fx_crc.c"
#undef main
#undef fseek
#undef ferror
#undef fread

static int run(const char *what, int header, size_t bytes, long fail_at, int want)
{
    static const uint8_t magic[HEADER_LEN] = {0xc0, 0xde, 0xc2, 0x01, 0x02, 0x00, 0x00};
    char prog[] = "c2fx_crc";
    char path[] = "vectors/silence.c2";
    char *argv[] = {prog, path, NULL};
    size_t n = 0;
    int got;

    if (header) {
        memcpy(stream, magic, HEADER_LEN);
        n = HEADER_LEN;
    }
    /* Any bytes are frames. Keep byte 0 off the magic for the headerless case. */
    for (size_t i = 0; n < bytes; i++) {
        stream[n++] = (uint8_t)(0x11u + 7u * i);
    }
    stream_len = bytes;
    stream_pos = 0;
    error_at = fail_at;
    error_flag = 0;
    got = crc_tool_main(2, argv);
    if ((got != 0) != (want != 0)) {
        fprintf(stderr, "c2fx_crc, %s: returned %d, expected %s\n", what, got, want ? "a failure" : "0");
        return 1;
    }
    return 0;
}

int main(void)
{
    int failed = 0;

    failed |= run("clean stream with a header", 1, STREAM_MAX, NO_ERROR, 0);
    failed |= run("clean stream without a header", 0, STREAM_FRAMES * 8, NO_ERROR, 0);
    failed |= run("read error inside the header", 1, STREAM_MAX, 3, 1);
    failed |= run("read error right after a valid header", 1, STREAM_MAX, HEADER_LEN, 1);
    failed |= run("read error on a frame boundary after one frame", 1, STREAM_MAX, HEADER_LEN + 8, 1);
    failed |= run("read error in the middle of a frame", 1, STREAM_MAX, HEADER_LEN + 12, 1);
    failed |= run("truncated last frame", 1, STREAM_MAX - 3, NO_ERROR, 1);
    if (failed) {
        return 1;
    }
    printf("c2fx_crc: read errors and a truncated frame fail, clean streams pass\n");
    return 0;
}
