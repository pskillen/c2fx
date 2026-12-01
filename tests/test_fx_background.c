// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Spec 7.1, the background-level rule, on the fixed decoder and the float
// model alike.
//
// 1. Quiet voiced frames. After 60 unvoiced frames (w0 index 80, energy index
//    16, every LSP index 10), 60 voiced frames at energy index 20 must decode
//    with harmonics 1 to 4 steady and 5 to 14 random: what c2dec does with
//    the same frames (tools/blackbox/x20_background_level.py part A, the row
//    "after unvoiced e=16"). The same voiced frames on a fresh decoder keep
//    harmonics 1 to 11 steady. Without the rule the first check fails.
// 2. Voiced frames at the level of the background, with a pitch that jumps
//    every frame, decode as noise: the median peak over rms of the 10 ms
//    blocks stays under CREST_BAR. c2dec gives 2.81 on these frames, the
//    model 2.71 and the fixed decoder 2.72; without the rule both give 3.97
//    (tools/blackbox/x21_background_decoders.py part C).
// 3. Lost frames leave the estimate alone, and the restore after a long
//    loss keeps it: the frames of check 1 decode the same after the loss.
// 4. Which sub-frames move the estimate, the threshold and the initial value.
// 5. The decoder state did not grow.
//
// A harmonic is steady when coherence, |mean z_k| / sqrt(mean |z_k|^2) over
// 40 ms Hann blocks z_k of the output demodulated at m * f0, is above 0.9,
// and random when it is under 0.6.

#include "c2fx.h"
#include "c2m_frame.h"
#include "c2m_synth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK 320
#define STEADY 0.9
#define RANDOM 0.6
#define W0_INDEX 80
#define HARMONICS 14
#define RUN 60
#define SKIP 10
#define CREST_BAR 3.2

/* The state as it was in 0.2.1, for the size check. */
struct dec_0_2_1 {
    c2fx_priv_front front;
    c2fx_priv_indices prev_idx;
    uint32_t phi1;
    uint32_t rng;
    int32_t ola[C2FX_PRIV_HOP];
    uint8_t lost_run;
};

typedef struct decoder {
    int fixed;
    c2fx_dec_t fx;
    c2fx_scratch_t scratch;
    c2m_decode model;
} decoder;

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

/* The estimate in dB. */
static double estimate(const decoder *d)
{
    if (d->fixed) {
        return (double)d->fx.bg_log2_q11 * 6.020599913279624 / 2048.0;
    }
    return d->model.bg_db;
}

/* idx NULL is a lost frame. pcm may be NULL. */
static void decode(decoder *d, const c2m_indices *idx, int16_t *pcm)
{
    int16_t drop[C2FX_FRAME_LEN];
    uint8_t raw[C2M_FRAME_BYTES];

    if (pcm == NULL) {
        pcm = drop;
    }
    if (d->fixed) {
        if (idx != NULL) {
            (void)c2m_frame_pack(idx, raw);
        }
        c2fx_decode(&d->fx, idx != NULL ? raw : NULL, pcm, &d->scratch);
    } else {
        c2m_decode_pcm(&d->model, idx, pcm);
    }
}

static c2m_indices frame(int v_a, int v_b, int w, int e)
{
    c2m_indices idx;

    idx.v_a = v_a;
    idx.v_b = v_b;
    idx.i = w;
    idx.e = e;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        idx.d[j] = 10;
    }
    return idx;
}

static void repeat(decoder *d, const c2m_indices *idx, int count, int16_t *pcm)
{
    for (int k = 0; k < count; k++) {
        decode(d, idx, pcm != NULL ? pcm + k * C2FX_FRAME_LEN : NULL);
    }
}

static double coherence(const int16_t *pcm, int samples, double f_hz)
{
    const double pi = 3.14159265358979323846;
    int blocks = samples / BLOCK;
    double sum_re = 0.0;
    double sum_im = 0.0;
    double power = 0.0;

    for (int k = 0; k < blocks; k++) {
        double re = 0.0;
        double im = 0.0;

        for (int n = 0; n < BLOCK; n++) {
            int t = k * BLOCK + n;
            double w = 0.5 - 0.5 * cos(2.0 * pi * (double)n / (double)(BLOCK - 1));
            double ph = 2.0 * pi * f_hz * (double)t / 8000.0;

            re += w * (double)pcm[t] * cos(ph);
            im -= w * (double)pcm[t] * sin(ph);
        }
        sum_re += re;
        sum_im += im;
        power += re * re + im * im;
    }
    if (power <= 0.0) {
        return 0.0;
    }
    return sqrt(sum_re * sum_re + sum_im * sum_im) / sqrt(power * (double)blocks);
}

/* Decode RUN voiced frames at energy index 20 and require harmonics
 * 1..steady to be steady and steady+1..last random.
 */
static int voiced_pattern(decoder *d, int steady, int last, const char *what)
{
    static int16_t pcm[RUN * C2FX_FRAME_LEN];
    c2m_indices v = frame(1, 1, W0_INDEX, 20);
    double f0 = 50.0 + 350.0 * (double)W0_INDEX / 128.0;
    int failed = 0;

    repeat(d, &v, RUN, pcm);
    printf("%s, %s:", name_of(d), what);
    for (int m = 1; m <= HARMONICS; m++) {
        double c = coherence(pcm + SKIP * C2FX_FRAME_LEN, (RUN - SKIP) * C2FX_FRAME_LEN, (double)m * f0);

        printf(" %.2f", c);
        if (m <= steady && c < STEADY) {
            failed = 1;
        }
        if (m > steady && m <= last && c > RANDOM) {
            failed = 1;
        }
    }
    printf("\n");
    if (failed) {
        fprintf(stderr, "%s, %s: want harmonics 1..%d steady and %d..%d random\n",
                name_of(d), what, steady, steady + 1, last);
    }
    return failed;
}

static int test_quiet_voiced(int fixed)
{
    static decoder d;
    c2m_indices u = frame(0, 0, W0_INDEX, 16);
    int failed = 0;

    start(&d, fixed);
    failed |= voiced_pattern(&d, 11, 11, "fresh decoder");
    start(&d, fixed);
    repeat(&d, &u, RUN, NULL);
    failed |= voiced_pattern(&d, 4, HARMONICS, "after the background");
    return failed;
}

static int by_value(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;

    return (x > y) - (x < y);
}

static int test_jumping_pitch(int fixed)
{
    enum { FRAMES = 100, BLOCKS = FRAMES * 2 };
    static decoder d;
    static int16_t pcm[FRAMES * C2FX_FRAME_LEN];
    static double crest[BLOCKS];
    c2m_indices u = frame(0, 0, 40, 8);
    uint32_t lcg = 1u;
    int used = 0;

    start(&d, fixed);
    repeat(&d, &u, 40, NULL);
    for (int k = 0; k < FRAMES; k++) {
        c2m_indices v;

        lcg = lcg * 1664525u + 1013904223u;
        v = frame(1, 1, 10 + (int)((lcg >> 16) % 101u), 8);
        decode(&d, &v, pcm + k * C2FX_FRAME_LEN);
    }
    for (int b = 0; b < BLOCKS; b++) {
        double peak = 0.0;
        double sum = 0.0;

        for (int n = 0; n < C2FX_PRIV_HOP; n++) {
            double x = (double)pcm[b * C2FX_PRIV_HOP + n];

            sum += x * x;
            if (fabs(x) > peak) {
                peak = fabs(x);
            }
        }
        if (sum > 0.0) {
            crest[used++] = peak / sqrt(sum / (double)C2FX_PRIV_HOP);
        }
    }
    qsort(crest, (size_t)used, sizeof crest[0], by_value);
    printf("%s, quiet voiced frames with a jumping pitch: median peak over rms %.2f (%d blocks)\n",
           name_of(&d), crest[used / 2], used);
    if (used < BLOCKS / 2 || crest[used / 2] > CREST_BAR) {
        fprintf(stderr, "%s: quiet voiced frames are not noise-like, bar %.1f\n", name_of(&d), CREST_BAR);
        return 1;
    }
    return 0;
}

static int test_lost_keeps_level(int fixed)
{
    static decoder d;
    c2m_indices u = frame(0, 0, W0_INDEX, 16);
    double before;
    int failed = 0;

    start(&d, fixed);
    repeat(&d, &u, RUN, NULL);
    before = estimate(&d);
    /* The repeated frames are unvoiced and quieter each time: they would
     * pull the estimate down if lost frames counted.
     */
    for (int k = 1; k <= C2M_LOST_MAX_FRAMES + 3; k++) {
        decode(&d, NULL, NULL);
        if (estimate(&d) != before) {
            fprintf(stderr, "%s: lost frame %d moved the estimate from %.3f to %.3f dB\n",
                    name_of(&d), k, before, estimate(&d));
            return 1;
        }
    }
    printf("%s, estimate %.2f dB held across %d lost frames and the restore\n",
           name_of(&d), before, C2M_LOST_MAX_FRAMES + 3);
    failed |= voiced_pattern(&d, 4, HARMONICS, "after the loss");
    return failed;
}

static int test_updates(int fixed)
{
    static decoder d;
    c2m_indices f;
    double uu;
    double uv;
    double vu;
    double once;

    start(&d, fixed);
    if (estimate(&d) != 0.0) {
        fprintf(stderr, "%s: initial estimate %.3f dB\n", name_of(&d), estimate(&d));
        return 1;
    }
    f = frame(1, 1, W0_INDEX, 10);
    repeat(&d, &f, 3, NULL);
    if (estimate(&d) != 0.0) {
        fprintf(stderr, "%s: voiced frames moved the estimate to %.3f dB\n", name_of(&d), estimate(&d));
        return 1;
    }
    start(&d, fixed);
    f = frame(0, 0, W0_INDEX, 10);
    decode(&d, &f, NULL);
    uu = estimate(&d);
    start(&d, fixed);
    f = frame(0, 1, W0_INDEX, 10);
    decode(&d, &f, NULL);
    uv = estimate(&d);
    start(&d, fixed);
    f = frame(1, 0, W0_INDEX, 10);
    decode(&d, &f, NULL);
    vu = estimate(&d);
    printf("%s, estimate after one frame: (0,0) %.3f, (0,1) %.3f, (1,0) %.3f dB\n", name_of(&d), uu, uv, vu);
    /* On a fresh decoder the previous sub-frame b is unvoiced, so sub-frame
     * a of (1,0) is unvoiced too (spec 3.1): (1,0) moves the estimate as
     * (0,0) does and (0,1) moves it once. After a voiced frame it is
     * different: tests/test_fx_subframe_a.c.
     */
    if (uv == 0.0 || fabs(vu - uu) > 0.01 || fabs(uv - uu) < 0.05) {
        fprintf(stderr, "%s: wrong sub-frames move the estimate\n", name_of(&d));
        return 1;
    }
    /* Over the 40 dB threshold nothing moves. The first frame's sub-frame a
     * is interpolated from the start-up state, so compare frames 2 and 3.
     */
    start(&d, fixed);
    f = frame(0, 0, W0_INDEX, 31);
    repeat(&d, &f, 2, NULL);
    once = estimate(&d);
    decode(&d, &f, NULL);
    if (estimate(&d) != once) {
        fprintf(stderr, "%s: a frame over the threshold moved the estimate\n", name_of(&d));
        return 1;
    }
    return 0;
}

int main(void)
{
    int failed = 0;

    if (sizeof(c2fx_dec_t) != sizeof(struct dec_0_2_1)) {
        fprintf(stderr, "decoder state grew: %zu bytes, was %zu\n", sizeof(c2fx_dec_t), sizeof(struct dec_0_2_1));
        failed = 1;
    }
    printf("decoder state %zu bytes, scratch %zu bytes\n", sizeof(c2fx_dec_t), sizeof(c2fx_scratch_t));
    for (int fixed = 0; fixed < 2; fixed++) {
        failed |= test_quiet_voiced(fixed);
        failed |= test_jumping_pitch(fixed);
        failed |= test_lost_keeps_level(fixed);
        failed |= test_updates(fixed);
    }
    if (failed) {
        return 1;
    }
    printf("background rule tests passed\n");
    return 0;
}
