// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Spec 3.1, 4 and 11.1, on the fixed decoder and the float model alike.
//
// The first 80 samples of a frame hold the rising half of its sub-frame a
// and nothing of its sub-frame b. So two decodes from one state, of frames
// that differ only where sub-frame a should not care, must give the same
// first 80 samples: the measure tools/blackbox/x22_subframe_a.py applies to
// c2dec, applied here to this repository's decoders.
//
// 1. Voicing. After a voiced sub-frame b, (0,0) = (0,1) and (1,0) = (1,1);
//    after an unvoiced one and on a fresh decoder, (0,0) = (0,1) = (1,0) and
//    (1,1) differs.
// 2. Pitch. A (1,0) frame after a voiced sub-frame b has its first half at
//    the previous frame's pitch: the same whatever pitch index it carries,
//    equal to a (1,1) frame carrying the previous index, and not equal to
//    the (1,1) frame at its own index (the midpoint pitch).
// 3. An unvoiced sub-frame a does not depend on the frame's pitch index.
// 4. The estimate: a (1,0) frame after a voiced sub-frame b moves it by its
//    sub-frame b only, so less than a (0,0) frame does.
// 5. One draw per harmonic: the generator's state after a frame is the same
//    whatever the frame's energy and envelope, and whatever the estimate.
// 6. Locality (fixed decoder). The estimate is nudged by 0.024 dB before
//    one frame of a speech vector. Few frames may change: those in which a
//    harmonic lies between the two floors while the estimates still differ
//    (they converge slowly, so such a frame can come seconds later). Without
//    the fixed draw count one nudge changed up to 421 of the 540 frames of
//    ten_second_countdown, every frame after the first that differed.

#include "c2fx.h"
#include "c2m_frame.h"
#include "c2m_synth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HALF 80
#define RUN 12
/* Check 6: 8 counts of the Q11 log2 estimate is 0.024 dB. */
#define NUDGE_Q11 8
#define NUDGE_EVERY 7
#define NUDGE_CHANGED_MAX 8

typedef struct decoder {
    int fixed;
    c2fx_dec_t fx;
    c2m_decode model;
} decoder;

static c2fx_scratch_t scratch;

static const char *name_of(const decoder *d)
{
    return d->fixed ? "fixed" : "model";
}

static void start(decoder *d, int fixed)
{
    d->fixed = fixed;
    c2fx_dec_init(&d->fx);
    c2m_decode_init(&d->model);
}

static void decode(decoder *d, const c2m_indices *idx, int16_t *pcm)
{
    int16_t drop[C2FX_FRAME_LEN];
    uint8_t raw[C2M_FRAME_BYTES];

    if (pcm == NULL) {
        pcm = drop;
    }
    if (d->fixed) {
        (void)c2m_frame_pack(idx, raw);
        c2fx_decode(&d->fx, raw, pcm, &scratch);
    } else {
        c2m_decode_pcm(&d->model, idx, pcm);
    }
}

static uint32_t rng_of(const decoder *d)
{
    return d->fixed ? d->fx.rng : d->model.rng;
}

static double estimate(const decoder *d)
{
    return d->fixed ? (double)d->fx.bg_log2_q11 * 6.020599913279624 / 2048.0 : d->model.bg_db;
}

static const int envelopes[3][C2M_LSP_ORDER] = {
    {10, 10, 10, 10, 10, 10, 10, 10, 10, 10},
    {8, 12, 9, 11, 12, 10, 9, 10, 11, 10},
    {3, 20, 3, 20, 10, 10, 10, 10, 3, 10},
};

static c2m_indices frame(int v_a, int v_b, int w, int e, int envelope)
{
    c2m_indices idx;

    idx.v_a = v_a;
    idx.v_b = v_b;
    idx.i = w;
    idx.e = e;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        idx.d[j] = envelopes[envelope][j];
    }
    return idx;
}

/* 40 quiet unvoiced frames, then RUN frames with both bits set to voiced. */
static void prepare(decoder *d, int fixed, int voiced, int w, int e, int envelope)
{
    c2m_indices quiet = frame(0, 0, w, 2, envelope);
    c2m_indices run = frame(voiced, voiced, w, e, envelope);

    start(d, fixed);
    for (int k = 0; k < 40; k++) {
        decode(d, &quiet, NULL);
    }
    for (int k = 0; k < RUN; k++) {
        decode(d, &run, NULL);
    }
}

/* The first half of idx decoded from a copy of *from. */
static void first_half(const decoder *from, const c2m_indices *idx, int16_t out[HALF])
{
    static decoder copy;
    int16_t pcm[C2FX_FRAME_LEN];

    copy = *from;
    decode(&copy, idx, pcm);
    memcpy(out, pcm, HALF * sizeof out[0]);
}

static int same(const int16_t *a, const int16_t *b)
{
    return memcmp(a, b, HALF * sizeof a[0]) == 0;
}

/* state 0: after an unvoiced run. 1: after a voiced run. 2: fresh decoder. */
static int check_voicing(int fixed, int state, int w, int e, int envelope)
{
    static decoder d;
    int16_t h[4][HALF];

    if (state == 2) {
        start(&d, fixed);
    } else {
        prepare(&d, fixed, state, w, e, envelope);
    }
    for (int p = 0; p < 4; p++) {
        c2m_indices idx = frame(p >> 1, p & 1, w, e, envelope);

        first_half(&d, &idx, h[p]);
    }
    /* h[0] is (0,0), h[1] (0,1), h[2] (1,0), h[3] (1,1). */
    if (!same(h[0], h[1]) || same(h[0], h[3])) {
        return 1;
    }
    if (state == 1) {
        return !same(h[2], h[3]);
    }
    return !same(h[2], h[0]);
}

static int test_voicing(int fixed)
{
    static const int pitches[] = {5, 37, 64, 100, 127};
    static const int energies[] = {6, 12, 18, 24};
    int cases = 0;

    for (int state = 0; state < 3; state++) {
        for (size_t p = 0; p < sizeof pitches / sizeof pitches[0]; p++) {
            for (size_t e = 0; e < sizeof energies / sizeof energies[0]; e++) {
                for (int env = 0; env < 3; env++) {
                    if (check_voicing(fixed, state, pitches[p], energies[e], env) != 0) {
                        fprintf(stderr, "%s: wrong sub-frame a voicing, state %d, pitch index %d, energy index %d,"
                                " envelope %d\n", fixed ? "fixed" : "model", state, pitches[p], energies[e], env);
                        return 1;
                    }
                    cases += 1;
                }
            }
        }
    }
    printf("%s, sub-frame a voicing by equality of the first half-frame: %d cases\n", fixed ? "fixed" : "model", cases);
    return 0;
}

static int test_pitch(int fixed)
{
    static const int before[] = {20, 50, 80, 110};
    static const int carried[] = {30, 64, 100, 127};
    static const int others[] = {0, 37, 90};
    static decoder d;
    int cases = 0;

    for (size_t a = 0; a < 4; a++) {
        for (size_t b = 0; b < 4; b++) {
            int16_t h10[HALF];
            int16_t h[HALF];
            c2m_indices idx;

            prepare(&d, fixed, 1, before[a], 14, 1);
            idx = frame(1, 0, carried[b], 20, 2);
            first_half(&d, &idx, h10);
            for (size_t o = 0; o < 3; o++) {
                idx = frame(1, 0, others[o], 20, 2);
                first_half(&d, &idx, h);
                if (!same(h, h10)) {
                    fprintf(stderr, "%s: the first half of a (1,0) frame depends on its pitch index\n", name_of(&d));
                    return 1;
                }
            }
            idx = frame(1, 1, before[a], 20, 2);
            first_half(&d, &idx, h);
            if (!same(h, h10)) {
                fprintf(stderr, "%s: the first half of a (1,0) frame is not at the previous pitch (%d then %d)\n",
                        name_of(&d), before[a], carried[b]);
                return 1;
            }
            idx = frame(1, 1, carried[b], 20, 2);
            first_half(&d, &idx, h);
            if (same(h, h10)) {
                fprintf(stderr, "%s: (1,0) and (1,1) share a first half across a pitch change\n", name_of(&d));
                return 1;
            }
            cases += 1;
        }
    }
    printf("%s, a (1,0) frame after a voiced one starts at the previous pitch: %d cases\n", name_of(&d), cases);
    return 0;
}

static int test_unvoiced_pitch_free(int fixed)
{
    static const int carried[] = {0, 5, 37, 64, 100, 127};
    static decoder d;
    int cases = 0;

    for (int voiced = 0; voiced < 2; voiced++) {
        for (int env = 0; env < 3; env++) {
            int16_t first[HALF];

            prepare(&d, fixed, voiced, 64, 16, env);
            for (size_t c = 0; c < sizeof carried / sizeof carried[0]; c++) {
                int16_t h[HALF];
                c2m_indices idx = frame(0, 0, carried[c], 16, env);

                first_half(&d, &idx, h);
                if (c == 0) {
                    memcpy(first, h, sizeof first);
                } else if (!same(h, first)) {
                    fprintf(stderr, "%s: an unvoiced sub-frame a depends on the frame's pitch index\n", name_of(&d));
                    return 1;
                }
            }
            cases += 1;
        }
    }
    printf("%s, an unvoiced sub-frame a ignores the frame's pitch index: %d cases\n", name_of(&d), cases);
    return 0;
}

static int test_estimate(int fixed)
{
    static decoder d;
    static decoder copy;
    c2m_indices idx;
    double base;
    double moved[4];

    prepare(&d, fixed, 1, 80, 14, 0);
    base = estimate(&d);
    for (int p = 0; p < 4; p++) {
        idx = frame(p >> 1, p & 1, 80, 14, 0);
        copy = d;
        decode(&copy, &idx, NULL);
        moved[p] = estimate(&copy) - base;
    }
    printf("%s, estimate moved after a voiced frame by: (0,0) %.3f, (0,1) %.3f, (1,0) %.3f, (1,1) %.3f dB\n",
           name_of(&d), moved[0], moved[1], moved[2], moved[3]);
    /* (0,0): a and b. (0,1): a. (1,0): b only. (1,1): neither. */
    if (moved[3] != 0.0 || moved[1] <= 0.0 || moved[2] <= 0.0 || moved[2] >= moved[0] || moved[1] >= moved[0]) {
        fprintf(stderr, "%s: wrong sub-frames move the estimate after a voiced frame\n", name_of(&d));
        return 1;
    }
    return 0;
}

static int test_draw_count(int fixed)
{
    static decoder a;
    static decoder b;
    uint32_t lcg = 7u;

    start(&a, fixed);
    start(&b, fixed);
    for (int k = 0; k < 400; k++) {
        c2m_indices x;
        c2m_indices y;

        lcg = lcg * 1664525u + 1013904223u;
        x = frame((int)(lcg >> 9) & 1, (int)(lcg >> 10) & 1, (int)(lcg >> 16) % 128, (int)(lcg >> 24) % 32, 0);
        /* The same pitch and voicing bits; another level and envelope. */
        y = frame(x.v_a, x.v_b, x.i, (x.e + 13) % 32, 1 + k % 2);
        decode(&a, &x, NULL);
        decode(&b, &y, NULL);
        if (rng_of(&a) != rng_of(&b)) {
            fprintf(stderr, "%s: the generator's state depends on a level (frame %d)\n", name_of(&a), k);
            return 1;
        }
    }
    printf("%s, generator state independent of level and envelope over 400 random frames\n", name_of(&a));
    return 0;
}

static uint8_t *read_file(const char *path, long *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;

    if (fp == NULL) {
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

static int test_locality(const char *name)
{
    char path[128];
    long size = 0;
    uint8_t *bits;
    int16_t *ref;
    int frames;
    int trials = 0;
    int trials_changed = 0;
    int worst_changed = 0;
    int worst_span = 0;
    c2fx_dec_t dec;

    snprintf(path, sizeof path, "vectors/%s.c2", name);
    bits = read_file(path, &size);
    if (bits == NULL) {
        fprintf(stderr, "cannot read %s (run from the repository root)\n", path);
        return 1;
    }
    frames = (int)(size / C2FX_BITS_BYTES);
    ref = malloc((size_t)frames * C2FX_FRAME_LEN * sizeof ref[0]);
    if (ref == NULL) {
        free(bits);
        return 1;
    }
    c2fx_dec_init(&dec);
    for (int k = 0; k < frames; k++) {
        c2fx_decode(&dec, bits + k * C2FX_BITS_BYTES, ref + k * C2FX_FRAME_LEN, &scratch);
    }
    for (int at = 3; at < frames; at += NUDGE_EVERY) {
        int changed = 0;
        int last = at;

        c2fx_dec_init(&dec);
        for (int k = 0; k < frames; k++) {
            int16_t pcm[C2FX_FRAME_LEN];

            if (k == at) {
                dec.bg_log2_q11 = (int16_t)(dec.bg_log2_q11 + NUDGE_Q11);
            }
            c2fx_decode(&dec, bits + k * C2FX_BITS_BYTES, pcm, &scratch);
            if (memcmp(pcm, ref + k * C2FX_FRAME_LEN, sizeof pcm) != 0) {
                changed += 1;
                last = k;
            }
        }
        trials += 1;
        trials_changed += changed != 0;
        if (changed > worst_changed) {
            worst_changed = changed;
        }
        if (last - at > worst_span) {
            worst_span = last - at;
        }
    }
    free(ref);
    free(bits);
    printf("fixed, %s: estimate nudged by 0.024 dB at %d places; %d changed any sample; at most %d frames changed"
           " (of %d), the last of them %d frames after the nudge\n", name, trials, trials_changed, worst_changed, frames, worst_span);
    if (worst_changed > NUDGE_CHANGED_MAX) {
        fprintf(stderr, "%s: a nudge of the estimate changes more than %d frames\n", name, NUDGE_CHANGED_MAX);
        return 1;
    }
    return 0;
}

int main(void)
{
    int failed = 0;

    for (int fixed = 0; fixed < 2; fixed++) {
        failed |= test_voicing(fixed);
        failed |= test_pitch(fixed);
        failed |= test_unvoiced_pitch_free(fixed);
        failed |= test_estimate(fixed);
        failed |= test_draw_count(fixed);
    }
    failed |= test_locality("ten_second_countdown");
    failed |= test_locality("high_voice");
    if (failed) {
        return 1;
    }
    printf("sub-frame a and draw-count tests passed\n");
    return 0;
}
