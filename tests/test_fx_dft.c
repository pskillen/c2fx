// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// dft_log_power2 works bins b and 256 - b out together. Here it is held
// against the plain method, one bin at a time, at all 256 bins: on every
// vector sub-frame, on random frames, and at the largest coefficients whose
// sums fit in int32.

#include "../src/c2fx_envelope.c" /* dft_log_power2 is static */

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Bins 0..128 are the plain method's sums, so they must be equal to its.
 * This is how far |A| of a bin above 128 may be from the plain method's: a
 * part of the value itself (the log and mantissa steps), plus a part of
 * sum |c[k]|, the size of the terms (the two methods round the rotations of
 * bin 256 - b differently, and in a deep null that is all there is to see).
 */
#define TOL_OF_VALUE 1.0e-3
#define TOL_OF_TERMS 2.0e-6

#define RANDOM_FRAMES 3000

static double worst_share;
static int cases;

/* The method of 1.0.1: each bin's own rotation. The sums are int64 so that
 * the test has no overflow of its own; the low 32 bits are what 1.0.1 kept.
 */
static void plain_log_power2(const int32_t den[11], const int32_t num[11], int q,
                             int32_t out_den[SPECTRUM_BINS], int32_t out_num[SPECTRUM_BINS])
{
    int32_t step_r = 1 << 30;
    int32_t step_i = 0;

    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        int32_t cis_r = 1 << 30;
        int32_t cis_i = 0;
        int64_t dr = den[0];
        int64_t di = 0;
        int64_t nr = num[0];
        int64_t ni = 0;

        for (int k = 1; k <= C2FX_PRIV_LSP_ORDER; k++) {
            rot_by(&cis_r, &cis_i, step_r, step_i);
            dr += c2fx_mulshr(den[k], cis_r, 30);
            di += c2fx_mulshr(den[k], cis_i, 30);
            nr += c2fx_mulshr(num[k], cis_r, 30);
            ni += c2fx_mulshr(num[k], cis_i, 30);
        }
        out_den[bin] = log_power_of((int32_t)(uint32_t)dr, (int32_t)(uint32_t)di, q, 1);
        out_num[bin] = log_power_of((int32_t)(uint32_t)nr, (int32_t)(uint32_t)ni, q, 0);
        rot_bin(&step_r, &step_i);
    }
}

static int compare(const char *what, const int32_t c[11], int q, const int32_t *got, const int32_t *want)
{
    double terms = 0.0;

    for (int k = 0; k <= C2FX_PRIV_LSP_ORDER; k++) {
        terms += fabs(ldexp((double)c[k], -q));
    }
    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        double a = sqrt(pow(2.0, (double)got[bin] / 2048.0));
        double b = sqrt(pow(2.0, (double)want[bin] / 2048.0));
        double share = fabs(a - b) / (TOL_OF_VALUE * b + TOL_OF_TERMS * terms);

        if (bin <= SPECTRUM_BINS / 2 && got[bin] != want[bin]) {
            fprintf(stderr, "%s bin %d: log2 Q11 %ld, one bin at a time %ld, and they must be equal\n",
                    what, bin, (long)got[bin], (long)want[bin]);
            return 1;
        }
        if (!(share <= 1.0)) {
            fprintf(stderr, "%s bin %d: |A| %.9g, one bin at a time %.9g (log2 Q11 %ld and %ld)\n",
                    what, bin, a, b, (long)got[bin], (long)want[bin]);
            return 1;
        }
        if (share > worst_share) {
            worst_share = share;
        }
    }
    return 0;
}

static int check(const char *what, const int32_t den[11], const int32_t num[11], int q)
{
    int32_t got_den[SPECTRUM_BINS];
    int32_t got_num[SPECTRUM_BINS];
    int32_t want_den[SPECTRUM_BINS];
    int32_t want_num[SPECTRUM_BINS];

    /* A bin the function leaves out must not pass. */
    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        got_den[bin] = INT32_C(1) << 20;
        got_num[bin] = INT32_C(1) << 20;
    }
    dft_log_power2(den, num, q, got_den, got_num);
    plain_log_power2(den, num, q, want_den, want_num);
    cases++;
    return compare(what, den, q, got_den, want_den) | compare(what, num, q, got_num, want_num);
}

/* den and num of one sub-frame, as c2fx_envelope makes them. */
static int check_subframe(const char *what, const c2fx_priv_subframe *sub)
{
    int32_t quad[3 * (C2FX_PRIV_LSP_ORDER + 3)];
    int32_t den[C2FX_PRIV_LSP_ORDER + 1];
    int32_t num[C2FX_PRIV_LSP_ORDER + 1];
    int q;

    c2fx_lsp_to_lpc(sub->lsp_q1, den, &q, quad);
    num[0] = den[0];
    for (int k = 1; k <= C2FX_PRIV_LSP_ORDER; k++) {
        num[k] = c2fx_mulshr(den[k], gamma_q15[k], 15);
    }
    return check(what, den, num, q);
}

static int check_frame(const char *what, c2fx_priv_front *st, const c2fx_priv_indices *idx)
{
    c2fx_priv_subframe sub[2];

    c2fx_dequant_frame(st, idx, sub);
    return check_subframe(what, &sub[0]) | check_subframe(what, &sub[1]);
}

static int check_vectors(void)
{
    DIR *dp = opendir("vectors");
    struct dirent *ent;
    int files = 0;

    if (dp == NULL) {
        fprintf(stderr, "cannot open vectors (run from the repository root)\n");
        return 1;
    }
    while ((ent = readdir(dp)) != NULL) {
        const char *dot = strrchr(ent->d_name, '.');
        char path[300];
        uint8_t bytes[8];
        c2fx_priv_front st;
        FILE *fp;

        if (dot == NULL || strcmp(dot, ".c2") != 0) {
            continue;
        }
        snprintf(path, sizeof path, "vectors/%s", ent->d_name);
        fp = fopen(path, "rb");
        if (fp == NULL) {
            fprintf(stderr, "cannot read %s\n", path);
            closedir(dp);
            return 1;
        }
        memset(&st, 0, sizeof st);
        while (fread(bytes, 1, 8, fp) == 8) {
            c2fx_priv_indices idx;

            c2fx_frame_unpack(bytes, &idx);
            if (check_frame(ent->d_name, &st, &idx) != 0) {
                fclose(fp);
                closedir(dp);
                return 1;
            }
        }
        fclose(fp);
        files++;
    }
    closedir(dp);
    if (files == 0) {
        fprintf(stderr, "no .c2 files in vectors\n");
        return 1;
    }
    return 0;
}

/* Every 8 bytes are a frame, so these reach LSP sets speech does not. */
static int check_random_frames(void)
{
    uint32_t x = UINT32_C(0x2545f491);
    c2fx_priv_front st;

    memset(&st, 0, sizeof st);
    for (int n = 0; n < RANDOM_FRAMES; n++) {
        uint8_t bytes[8];
        c2fx_priv_indices idx;

        for (int i = 0; i < 8; i++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            bytes[i] = (uint8_t)(x >> 24);
        }
        c2fx_frame_unpack(bytes, &idx);
        if (check_frame("random frame", &st, &idx) != 0) {
            return 1;
        }
    }
    return 0;
}

/* Sum |c[k]| just under 2^31: bin 0 is that sum when the signs agree, bin
 * 128 has its largest parts when they go + + - -, and alternating signs
 * make bin 1 and bin 255 as unlike as they can be.
 */
static int check_at_the_bound(void)
{
    const int32_t c = INT32_MAX / (C2FX_PRIV_LSP_ORDER + 1);
    int32_t same[C2FX_PRIV_LSP_ORDER + 1];
    int32_t alternate[C2FX_PRIV_LSP_ORDER + 1];
    int32_t pairs[C2FX_PRIV_LSP_ORDER + 1];
    int32_t negated[C2FX_PRIV_LSP_ORDER + 1];

    for (int k = 0; k <= C2FX_PRIV_LSP_ORDER; k++) {
        same[k] = c;
        alternate[k] = (k & 1) ? -c : c;
        pairs[k] = (k & 2) ? -c : c;
        negated[k] = -c;
    }
    return check("bound, same and alternating", same, alternate, 20) |
           check("bound, pairs and negated", pairs, negated, 27);
}

/* A frame whose bin sums pass int32 (c2fx_envelope.c): both methods keep the
 * low 32 bits.
 */
static int check_wrapping_frame(void)
{
    static const uint8_t bytes[8] = { 0xd1, 0x7a, 0x35, 0x7c, 0x21, 0x38, 0x48, 0x15 };
    c2fx_priv_front st;
    c2fx_priv_indices idx;

    memset(&st, 0, sizeof st);
    c2fx_frame_unpack(bytes, &idx);
    return check_frame("wrapping frame", &st, &idx);
}

int main(void)
{
    int failed = check_vectors() || check_random_frames() || check_at_the_bound() || check_wrapping_frame();

    if (!failed) {
        printf("paired DFT: %d coefficient sets, worst bin at %.0f %% of the tolerance\n", cases,
               100.0 * worst_share);
    }
    return failed;
}
