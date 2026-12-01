// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// C2FX_NO_ENCODER on one side only. This file is compiled with
// -DC2FX_NO_ENCODER and linked against a library built without it, so its
// scratch object is the smaller, decoder-only one. include/c2fx.h allows
// exactly this direction: such a file may decode. The decoder must stay
// inside the smaller object (guard words on both sides of it) and give the
// committed CRC. The other direction, encoding with this scratch object,
// overruns it and is what the header forbids.

#ifndef C2FX_NO_ENCODER
#error "compile this test with -DC2FX_NO_ENCODER"
#endif

#include "c2fx.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define GUARD UINT32_C(0xa5c3f00d)
#define GUARDS 64

static struct {
    uint32_t before[GUARDS];
    c2fx_scratch_t scratch;
    uint32_t after[GUARDS];
} arena;

static uint32_t crc32_byte(uint32_t crc, uint8_t byte)
{
    crc ^= byte;
    for (int bit = 0; bit < 8; bit++) {
        uint32_t mask = 0u - (crc & 1u);

        crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
    }
    return crc;
}

static int expected_crc(const char *name, uint32_t *crc)
{
    FILE *fp = fopen("vectors/expected_crc.txt", "r");
    char line[256];
    int found = 0;

    if (fp == NULL) {
        return 0;
    }
    while (!found && fgets(line, sizeof line, fp) != NULL) {
        char file[128];
        unsigned frames;
        uint32_t value;

        if (sscanf(line, "%127s %u %" SCNx32, file, &frames, &value) == 3 && strcmp(file, name) == 0) {
            *crc = value;
            found = 1;
        }
    }
    fclose(fp);
    return found;
}

int main(void)
{
    static c2fx_dec_t dec;
    FILE *in = fopen("vectors/ten_second_countdown.c2", "rb");
    uint8_t raw[C2FX_BITS_BYTES];
    uint32_t crc = UINT32_MAX;
    uint32_t want = 0;
    int frames = 0;

    if (in == NULL || !expected_crc("ten_second_countdown.c2", &want)) {
        fprintf(stderr, "cannot read the vector or its CRC (run from the repository root)\n");
        return 1;
    }
    for (int i = 0; i < GUARDS; i++) {
        arena.before[i] = GUARD;
        arena.after[i] = GUARD;
    }
    c2fx_dec_init(&dec);
    while (fread(raw, 1, sizeof raw, in) == sizeof raw) {
        int16_t pcm[C2FX_FRAME_LEN];

        c2fx_decode(&dec, raw, pcm, &arena.scratch);
        for (int i = 0; i < C2FX_FRAME_LEN; i++) {
            uint16_t sample = (uint16_t)pcm[i];

            crc = crc32_byte(crc, (uint8_t)sample);
            crc = crc32_byte(crc, (uint8_t)(sample >> 8));
        }
        frames++;
    }
    fclose(in);
    crc ^= UINT32_MAX;
    for (int i = 0; i < GUARDS; i++) {
        if (arena.before[i] != GUARD || arena.after[i] != GUARD) {
            fprintf(stderr, "the decoder wrote outside a decoder-only scratch object (%zu bytes)\n",
                    sizeof arena.scratch);
            return 1;
        }
    }
    if (crc != want) {
        fprintf(stderr, "decoder-only caller: CRC %08" PRIx32 ", expected %08" PRIx32 "\n", crc, want);
        return 1;
    }
    printf("decoder-only caller of a full library: %d frames, CRC %08" PRIx32 ", %zu-byte scratch untouched outside\n",
           frames, crc, sizeof arena.scratch);
    return 0;
}
