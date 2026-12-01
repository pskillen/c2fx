// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// The calling contract that include/c2fx.h states, one check per sentence.
//
// 1. A zero-filled decoder or encoder state is a valid start-up state: it
//    gives the samples and frames that an initialized one gives.
// 2. c2fx_dec_flush writes the overlap tail and then 80 zeros; it equals the
//    fifth lost frame of a run; it leaves the decoder in its start-up state
//    with the noise generator and the background level kept; a second flush
//    and a flush of a fresh decoder give zeros.
// 3. A lost frame before any good frame gives zeros.
// 4. A decoder state whose stored indices were overwritten stays inside its
//    tables (run under the sanitizers) and inside the output range.
// 5. The object sizes are the promised ones, and the version macros agree
//    with each other.
// 6. One scratch object serves two decoders and an encoder whose calls
//    alternate, and its contents need not survive: filled with garbage
//    before every call, it gives what three private, clean ones give.
// 7. The lost-frame sequence: four repeats, each 3.125 dB under the one
//    before, then the tail, then zeros, for as long as frames stay lost
//    (past 255, where an 8-bit count would wrap), then a fade-in.

#include "c2fx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static c2fx_scratch_t scratch;

static uint32_t xorshift(uint32_t *s)
{
    uint32_t x = *s;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static void random_frame(uint32_t *s, uint8_t raw[C2FX_BITS_BYTES])
{
    uint32_t a = xorshift(s);
    uint32_t b = xorshift(s);

    for (int j = 0; j < 4; j++) {
        raw[j] = (uint8_t)(a >> (8 * j));
        raw[4 + j] = (uint8_t)(b >> (8 * j));
    }
}

static uint8_t *read_file(const char *path, long *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;

    if (fp == NULL) {
        fprintf(stderr, "cannot open %s (run from the repository root)\n", path);
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (*size = ftell(fp)) <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    buf = malloc((size_t)*size);
    if (buf != NULL && fread(buf, 1, (size_t)*size, fp) != (size_t)*size) {
        free(buf);
        buf = NULL;
    }
    fclose(fp);
    return buf;
}

static int all_zero(const int16_t *pcm, int n)
{
    for (int i = 0; i < n; i++) {
        if (pcm[i] != 0) {
            return 0;
        }
    }
    return 1;
}

static int has_rail(const int16_t *pcm, int n)
{
    for (int i = 0; i < n; i++) {
        if (pcm[i] == -32768) {
            return 1;
        }
    }
    return 0;
}

static int test_zero_decoder(void)
{
    long size = 0;
    uint8_t *bits = read_file("vectors/ten_second_countdown.c2", &size);
    int frames = (int)(size / C2FX_BITS_BYTES);
    c2fx_dec_t init;
    c2fx_dec_t zero;

    if (bits == NULL) {
        return 1;
    }
    c2fx_dec_init(&init);
    memset(&zero, 0, sizeof zero);
    for (int k = 0; k < frames; k++) {
        int16_t a[C2FX_FRAME_LEN];
        int16_t b[C2FX_FRAME_LEN];
        /* Some lost frames too, through the repeats and the restore. */
        const uint8_t *frame = (k % 97 >= 90) ? NULL : bits + k * C2FX_BITS_BYTES;

        c2fx_decode(&init, frame, a, &scratch);
        c2fx_decode(&zero, frame, b, &scratch);
        if (memcmp(a, b, sizeof a) != 0) {
            fprintf(stderr, "zero-filled decoder differs from an initialized one at frame %d\n", k);
            free(bits);
            return 1;
        }
    }
    free(bits);
    printf("zero-filled decoder state: %d frames identical to an initialized one\n", frames);
    return 0;
}

#ifndef C2FX_NO_ENCODER
static int test_zero_encoder(void)
{
    long size = 0;
    uint8_t *pcm = read_file("tests/data/voice/test_transmission.pcm", &size);
    int frames = (int)(size / (2 * C2FX_FRAME_LEN));
    c2fx_enc_t init;
    c2fx_enc_t zero;

    if (pcm == NULL) {
        return 1;
    }
    c2fx_enc_init(&init);
    memset(&zero, 0, sizeof zero);
    for (int k = 0; k < frames; k++) {
        int16_t in[C2FX_FRAME_LEN];
        uint8_t a[C2FX_BITS_BYTES];
        uint8_t b[C2FX_BITS_BYTES];

        for (int i = 0; i < C2FX_FRAME_LEN; i++) {
            const uint8_t *p = pcm + 2 * (k * C2FX_FRAME_LEN + i);

            in[i] = (int16_t)(uint16_t)(p[0] | (p[1] << 8));
        }
        c2fx_encode(&init, in, a, &scratch);
        c2fx_encode(&zero, in, b, &scratch);
        if (memcmp(a, b, sizeof a) != 0) {
            fprintf(stderr, "zero-filled encoder differs from an initialized one at frame %d\n", k);
            free(pcm);
            return 1;
        }
    }
    free(pcm);
    printf("zero-filled encoder state: %d frames identical to an initialized one\n", frames);
    return 0;
}
#endif

/* A loud voiced frame: voicing (1,1), w0 index 55, energy index 22, every
 * LSP index 10 (the worked example of spec 2.1).
 */
static const uint8_t voiced[C2FX_BITS_BYTES] = {0xd6, 0x75, 0xef, 0x7b, 0xde, 0xf7, 0xbd, 0xef};
/* The same frame with both voicing bits clear. */
static const uint8_t unvoiced[C2FX_BITS_BYTES] = {0x16, 0x75, 0xef, 0x7b, 0xde, 0xf7, 0xbd, 0xef};

static int16_t q8_round(int32_t x)
{
    int32_t mag = x < 0 ? -x : x;
    int32_t y = (mag + 128) >> 8;

    if (y > 32767) {
        y = 32767;
    }
    return (int16_t)(x < 0 ? -y : y);
}

static int test_flush(void)
{
    c2fx_dec_t d;
    c2fx_dec_t before;
    c2fx_dec_t fresh;
    int16_t pcm[C2FX_FRAME_LEN];
    int16_t tail[C2FX_FRAME_LEN];
    int16_t again[C2FX_FRAME_LEN];
    long energy = 0;

    /* A fresh decoder has nothing inside. */
    c2fx_dec_init(&d);
    memset(tail, 0x55, sizeof tail);
    c2fx_dec_flush(&d, tail);
    if (!all_zero(tail, C2FX_FRAME_LEN)) {
        fprintf(stderr, "flush of a fresh decoder is not silence\n");
        return 1;
    }

    /* Background, then speech: something in the overlap and a learned level. */
    c2fx_dec_init(&d);
    for (int k = 0; k < 30; k++) {
        c2fx_decode(&d, unvoiced, pcm, &scratch);
    }
    for (int k = 0; k < 10; k++) {
        c2fx_decode(&d, voiced, pcm, &scratch);
    }
    before = d;
    if (before.bg_log2_q11 == 0) {
        fprintf(stderr, "test set-up: the background level did not move\n");
        return 1;
    }
    memset(tail, 0x55, sizeof tail);
    c2fx_dec_flush(&d, tail);
    for (int n = 0; n < C2FX_FRAME_LEN / 2; n++) {
        /* The stored overlap, in Q8, rounded half away from zero. */
        if (tail[n] != q8_round(before.ola[n])) {
            fprintf(stderr, "flush sample %d is %d, the overlap tail has %d\n", n, tail[n], q8_round(before.ola[n]));
            return 1;
        }
        energy += (long)tail[n] * tail[n] / 64;
    }
    if (energy == 0 || !all_zero(tail + C2FX_FRAME_LEN / 2, C2FX_FRAME_LEN / 2)) {
        fprintf(stderr, "flush did not write a tail and then 80 zeros\n");
        return 1;
    }
    if (d.bg_log2_q11 != before.bg_log2_q11 || d.rng != before.rng) {
        fprintf(stderr, "flush did not keep the background level and the noise generator\n");
        return 1;
    }
    /* Start-up state otherwise: it decodes as a fresh decoder given those two. */
    c2fx_dec_init(&fresh);
    fresh.bg_log2_q11 = before.bg_log2_q11;
    fresh.rng = before.rng;
    for (int k = 0; k < 6; k++) {
        const uint8_t *frame = k < 3 ? voiced : unvoiced;

        c2fx_decode(&d, frame, pcm, &scratch);
        c2fx_decode(&fresh, frame, again, &scratch);
        if (memcmp(pcm, again, sizeof pcm) != 0) {
            fprintf(stderr, "after a flush the decoder is not in its start-up state (frame %d)\n", k);
            return 1;
        }
    }
    /* A second flush right after the first gives zeros. */
    c2fx_dec_flush(&d, tail);
    c2fx_dec_flush(&d, again);
    if (!all_zero(again, C2FX_FRAME_LEN)) {
        fprintf(stderr, "a second flush is not silence\n");
        return 1;
    }

    /* The flush is the fifth lost frame of a run, state and samples. */
    d = before;
    for (int k = 0; k < 4; k++) {
        c2fx_decode(&d, NULL, pcm, &scratch);
    }
    fresh = d;
    c2fx_decode(&d, NULL, pcm, &scratch);
    c2fx_dec_flush(&fresh, tail);
    if (memcmp(pcm, tail, sizeof pcm) != 0) {
        fprintf(stderr, "the fifth lost frame is not the flush\n");
        return 1;
    }
    for (int k = 0; k < 4; k++) {
        c2fx_decode(&d, k == 0 ? NULL : voiced, pcm, &scratch);
        c2fx_decode(&fresh, k == 0 ? NULL : voiced, again, &scratch);
        if (memcmp(pcm, again, sizeof pcm) != 0 || (k == 0 && !all_zero(pcm, C2FX_FRAME_LEN))) {
            fprintf(stderr, "after the fifth lost frame the decoder is not as after a flush (call %d)\n", k);
            return 1;
        }
    }
    printf("flush: the tail then 80 zeros, equal to the fifth lost frame; level and generator kept\n");
    return 0;
}

static int test_lost_first(void)
{
    c2fx_dec_t d;
    int16_t pcm[C2FX_FRAME_LEN];

    c2fx_dec_init(&d);
    for (int k = 0; k < 300; k++) {
        memset(pcm, 0x55, sizeof pcm);
        c2fx_decode(&d, NULL, pcm, &scratch);
        if (!all_zero(pcm, C2FX_FRAME_LEN)) {
            fprintf(stderr, "lost frame %d on a fresh decoder is not silence\n", k + 1);
            return 1;
        }
    }
    c2fx_decode(&d, voiced, pcm, &scratch);
    c2fx_decode(&d, voiced, pcm, &scratch);
    if (all_zero(pcm, C2FX_FRAME_LEN)) {
        fprintf(stderr, "decoder silent after 300 lost frames and two good ones\n");
        return 1;
    }
    printf("lost frames before any good frame: 300 frames of zeros, then it decodes\n");
    return 0;
}

static int test_overwritten_indices(void)
{
    uint32_t s = 0x1234abcdu;
    c2fx_dec_t d;
    int16_t pcm[C2FX_FRAME_LEN];

    c2fx_dec_init(&d);
    for (int k = 0; k < 20000; k++) {
        uint8_t raw[C2FX_BITS_BYTES];
        uint32_t r = xorshift(&s);

        if (k % 7 == 0) {
            /* Everything the decoder later uses as a table index. */
            d.front.ready = (uint8_t)xorshift(&s);
            d.front.prev_voiced = (uint8_t)xorshift(&s);
            d.front.prev_i = (uint8_t)xorshift(&s);
            d.front.prev_e = (uint8_t)xorshift(&s);
            d.prev_idx.v_a = (int)xorshift(&s);
            d.prev_idx.v_b = (int)xorshift(&s);
            d.prev_idx.i = (int)xorshift(&s);
            d.prev_idx.e = (int)xorshift(&s);
            for (int j = 0; j < 10; j++) {
                d.prev_idx.d[j] = (int)xorshift(&s);
            }
            d.lost_run = (uint8_t)xorshift(&s);
        }
        random_frame(&s, raw);
        c2fx_decode(&d, (r & 3u) == 0 ? NULL : raw, pcm, &scratch);
        if (has_rail(pcm, C2FX_FRAME_LEN)) {
            fprintf(stderr, "-32768 written after the stored indices were overwritten (call %d)\n", k);
            return 1;
        }
    }
    printf("stored indices overwritten with random values: 20000 calls stayed in range\n");
    return 0;
}

static void fill_garbage(c2fx_scratch_t *sc, uint32_t *s)
{
    uint8_t *p = (uint8_t *)sc;

    for (size_t i = 0; i < sizeof *sc; i++) {
        p[i] = (uint8_t)(xorshift(s) >> 11);
    }
}

static int test_shared_scratch(void)
{
    static c2fx_scratch_t shared;
    static c2fx_scratch_t own[3];
    long size = 0;
    uint8_t *bits = read_file("vectors/high_voice.c2", &size);
    int frames = (int)(size / C2FX_BITS_BYTES);
    c2fx_dec_t a1;
    c2fx_dec_t a2;
    c2fx_dec_t b1;
    c2fx_dec_t b2;
    uint32_t s = 0xfeedbeefu;

    if (bits == NULL) {
        return 1;
    }
    memset(own, 0, sizeof own);
    c2fx_dec_init(&a1);
    c2fx_dec_init(&a2);
    c2fx_dec_init(&b1);
    c2fx_dec_init(&b2);
#ifndef C2FX_NO_ENCODER
    c2fx_enc_t e1;
    c2fx_enc_t e2;

    c2fx_enc_init(&e1);
    c2fx_enc_init(&e2);
#endif
    for (int k = 0; k < frames; k++) {
        /* Decoder a reads the file forwards with losses, b backwards. */
        const uint8_t *fa = (xorshift(&s) % 5u == 0) ? NULL : bits + k * C2FX_BITS_BYTES;
        const uint8_t *fb = bits + (frames - 1 - k) * C2FX_BITS_BYTES;
        int16_t p1[C2FX_FRAME_LEN];
        int16_t p2[C2FX_FRAME_LEN];
        int16_t q1[C2FX_FRAME_LEN];
        int16_t q2[C2FX_FRAME_LEN];

        fill_garbage(&shared, &s);
        c2fx_decode(&a1, fa, p1, &shared);
        fill_garbage(&shared, &s);
        c2fx_decode(&b1, fb, q1, &shared);
        c2fx_decode(&a2, fa, p2, &own[0]);
        c2fx_decode(&b2, fb, q2, &own[1]);
        if (memcmp(p1, p2, sizeof p1) != 0 || memcmp(q1, q2, sizeof q1) != 0) {
            fprintf(stderr, "a shared, garbage-filled scratch changed a decoder's samples at frame %d\n", k);
            free(bits);
            return 1;
        }
#ifndef C2FX_NO_ENCODER
        {
            uint8_t x1[C2FX_BITS_BYTES];
            uint8_t x2[C2FX_BITS_BYTES];

            /* The encoder takes decoder a's output as its input. */
            fill_garbage(&shared, &s);
            c2fx_encode(&e1, p1, x1, &shared);
            c2fx_encode(&e2, p1, x2, &own[2]);
            if (memcmp(x1, x2, sizeof x1) != 0) {
                fprintf(stderr, "a shared, garbage-filled scratch changed the encoder's frame %d\n", k);
                free(bits);
                return 1;
            }
        }
#endif
    }
    free(bits);
    printf("one garbage-filled scratch shared by two decoders and an encoder: %d rounds identical\n", frames);
    return 0;
}

static double rms_db(const int16_t *pcm, int n)
{
    double sum = 0.0;

    for (int i = 0; i < n; i++) {
        sum += (double)pcm[i] * (double)pcm[i];
    }
    return sum > 0.0 ? 10.0 * log10(sum / (double)n) : -99.0;
}

static int test_lost_sequence(void)
{
    c2fx_dec_t d;
    int16_t pcm[C2FX_FRAME_LEN];
    double level[6];

    /* A steady voiced frame on a fresh decoder: every harmonic that counts
     * keeps its pulse-train phase, so the level follows the energy index.
     */
    c2fx_dec_init(&d);
    for (int k = 0; k < 8; k++) {
        c2fx_decode(&d, voiced, pcm, &scratch);
    }
    level[0] = rms_db(pcm, C2FX_FRAME_LEN);
    for (int k = 1; k <= 5; k++) {
        c2fx_decode(&d, NULL, pcm, &scratch);
        level[k] = rms_db(pcm, C2FX_FRAME_LEN);
    }
    printf("lost run, dB under the last good frame: %.2f %.2f %.2f %.2f, tail %.2f\n", level[0] - level[1],
           level[0] - level[2], level[0] - level[3], level[0] - level[4], level[0] - level[5]);
    /* Each repeat is 2 energy steps, 3.125 dB, under the frame before it;
     * the first repeat's first half is interpolated, so it is between.
     */
    if (level[0] - level[1] < 1.5 || level[0] - level[1] > 3.2) {
        fprintf(stderr, "the first repeat is %.2f dB down, expected 1.5 to 3.2\n", level[0] - level[1]);
        return 1;
    }
    for (int k = 2; k <= 4; k++) {
        double step = level[k - 1] - level[k];

        if (step < 2.9 || step > 3.35) {
            fprintf(stderr, "repeat %d is %.2f dB under repeat %d, expected 3.125\n", k, step, k - 1);
            return 1;
        }
    }
    if (!(level[5] < level[4]) || all_zero(pcm, C2FX_FRAME_LEN / 2) ||
        !all_zero(pcm + C2FX_FRAME_LEN / 2, C2FX_FRAME_LEN / 2)) {
        fprintf(stderr, "the fifth lost frame is not a quieter tail followed by 80 zeros\n");
        return 1;
    }
    for (int k = 6; k <= 600; k++) {
        c2fx_decode(&d, NULL, pcm, &scratch);
        if (!all_zero(pcm, C2FX_FRAME_LEN)) {
            fprintf(stderr, "lost frame %d is not silence\n", k);
            return 1;
        }
    }
    /* The fade-in: the first good frame starts from nothing. */
    c2fx_decode(&d, voiced, pcm, &scratch);
    if (all_zero(pcm, C2FX_FRAME_LEN) || rms_db(pcm, C2FX_FRAME_LEN / 4) > level[0] - 6.0) {
        fprintf(stderr, "the first good frame after a long loss does not fade in\n");
        return 1;
    }
    for (int k = 0; k < 8; k++) {
        c2fx_decode(&d, voiced, pcm, &scratch);
    }
    if (fabs(rms_db(pcm, C2FX_FRAME_LEN) - level[0]) > 0.5) {
        fprintf(stderr, "after a long loss the level does not come back (%.2f dB, was %.2f)\n",
                rms_db(pcm, C2FX_FRAME_LEN), level[0]);
        return 1;
    }
    printf("lost run of 600: silence from the sixth frame on, then a fade-in back to the level\n");
    return 0;
}

static int test_sizes_and_version(void)
{
    char expect[64];

    if (C2FX_DEC_BYTES > 412) {
        fprintf(stderr, "c2fx_dec_t is %zu bytes, promised at most 412\n", C2FX_DEC_BYTES);
        return 1;
    }
#ifdef C2FX_NO_ENCODER
    if (C2FX_SCRATCH_BYTES > 4504) {
        fprintf(stderr, "c2fx_scratch_t is %zu bytes, promised at most 4504\n", C2FX_SCRATCH_BYTES);
        return 1;
    }
#else
    if (C2FX_SCRATCH_BYTES > 5392 || C2FX_ENC_BYTES > 1064) {
        fprintf(stderr, "c2fx_scratch_t is %zu bytes (at most 5392), c2fx_enc_t %zu (at most 1064)\n",
                C2FX_SCRATCH_BYTES, C2FX_ENC_BYTES);
        return 1;
    }
#endif
    snprintf(expect, sizeof expect, "%d.%d.%d", C2FX_VERSION_MAJOR, C2FX_VERSION_MINOR, C2FX_VERSION_PATCH);
    /* A release candidate's string has -rc.N after the three numbers. */
    {
        const char *header = C2FX_VERSION_STRING;
        const char *rest = &header[strlen(expect)];

        if (strlen(header) < strlen(expect) || strncmp(header, expect, strlen(expect)) != 0 ||
            (*rest != '\0' && strncmp(rest, "-rc.", 4) != 0)) {
            fprintf(stderr, "C2FX_VERSION_STRING \"%s\" does not match the numbers %s\n", header, expect);
            return 1;
        }
    }
    printf("sizes: decoder %zu, scratch %zu; header version %s\n", C2FX_DEC_BYTES, C2FX_SCRATCH_BYTES,
           C2FX_VERSION_STRING);
    return 0;
}

int main(void)
{
    int failed = 0;

    failed |= test_zero_decoder();
#ifndef C2FX_NO_ENCODER
    failed |= test_zero_encoder();
#endif
    failed |= test_flush();
    failed |= test_lost_first();
    failed |= test_overwritten_indices();
    failed |= test_sizes_and_version();
    failed |= test_shared_scratch();
    failed |= test_lost_sequence();
    if (failed) {
        return 1;
    }
    printf("calling-contract tests passed\n");
    return 0;
}
