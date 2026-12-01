// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// D3. Every frame of every vectors/*.c2 file, fixed decoder against the
// float model, same bits, both running free: neither is handed the other's
// estimate or choices. Whole-file SNR at least 35 dB, and the same bar on
// each 20 ms frame above -50 dBFS. Frames 10 through 16 are then dropped
// through both decoders and the bar is applied again.
//
// The background rule (spec 7.1) makes a yes/no choice per voiced harmonic.
// The two decoders hold the estimate and the amplitudes to about 0.01 dB of
// each other, so on a harmonic that sits on the floor they can choose
// differently: one plays it with the pulse-train phase, the other with a
// random one. That is a tie, not a fault, and since each harmonic draws
// whether it uses the draw or not (spec 11.1) it changes nothing afterwards.
// The frame that holds such a harmonic, and the next one when it was in
// sub-frame b (its overlap tail), cannot meet the frame bar and are left out
// of it. What the test asserts about them instead:
// - every differing choice is within BG_TIE_DB of the floor;
// - the two estimates stay within BG_EST_DB of each other, all file long;
// - they are at most TIE_FRAMES_MAX of a file's frames;
// - they still count in the whole-file SNR.
// The choices are read, never set: the model's through its test hook, which
// here returns the rule's own answer, and the fixed decoder's by replaying
// c2fx_bg_step on the sub-frames it left in the scratch.

#include "c2fx.h"
#include "c2fx_internal.h"
#include "c2m_frame.h"
#include "c2m_synth.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SETS 32
#define NAME_LEN 64
#define SNR_BAR 35.0
#define BG_TIE_DB 0.05
#define BG_EST_DB 0.05
/* Share of a file's frames that may hold a tie or its overlap tail. */
#define TIE_FRAMES_MAX 0.02
/* dB per unit of a log2 amplitude in Q11: 20 log10(2) / 2048. */
#define DB_PER_Q11 (6.020599913279624 / 2048.0)

typedef struct bg_check {
    /* This frame. 1 is a random phase; a harmonic that is not there is 1. */
    unsigned char fx_random[2][C2FX_PRIV_MAX_HARMONICS];
    unsigned char model_random[2][C2FX_PRIV_MAX_HARMONICS];
    double model_margin_db[2][C2FX_PRIV_MAX_HARMONICS];
    /* All files. */
    long choices;
    long differ;
    long tie_frames;
    double worst_tie_db;
    double worst_est_db;
    double worst_tie_snr;
    char worst_tie_where[NAME_LEN + 32];
} bg_check;

/* The fixed decoder's choices for the frame it just decoded, replayed from
 * the estimate it started with and the sub-frames left in its scratch.
 */
static void fx_choices(int16_t bg, const c2fx_scratch_t *scratch, int lost, bg_check *chk)
{
    int32_t v[C2FX_PRIV_MAX_HARMONICS];

    for (int s = 0; s < 2; s++) {
        const c2fx_priv_subframe *sub = &scratch->dec.sub[s];
        int32_t floor_q11 = c2fx_bg_step(&bg, sub, lost, v);

        for (int m = 1; m <= C2FX_PRIV_MAX_HARMONICS; m++) {
            chk->fx_random[s][m - 1] = (unsigned char)(m > sub->count || !c2fx_bg_coherent(sub, m, floor_q11));
        }
    }
}

/* The model's hook, as an observer: it returns the rule's own choice. */
static int note_model_choice(int subframe, int harmonic, int rule_random, double margin_db, void *user)
{
    bg_check *chk = user;

    chk->choices += 1;
    chk->model_random[subframe][harmonic - 1] = (unsigned char)(rule_random != 0);
    chk->model_margin_db[subframe][harmonic - 1] = margin_db;
    return rule_random;
}

/* Bit 0: a choice differs in sub-frame a. Bit 1: in sub-frame b. */
static int compare_choices(bg_check *chk)
{
    int where = 0;

    for (int s = 0; s < 2; s++) {
        for (int m = 0; m < C2FX_PRIV_MAX_HARMONICS; m++) {
            if (chk->fx_random[s][m] != chk->model_random[s][m]) {
                double tie = fabs(chk->model_margin_db[s][m]);

                where |= 1 << s;
                chk->differ += 1;
                if (tie > chk->worst_tie_db) {
                    chk->worst_tie_db = tie;
                }
            }
        }
    }
    return where;
}

static int ends_with(const char *name, const char *suffix)
{
    size_t n = strlen(name);
    size_t s = strlen(suffix);

    return n >= s && memcmp(name + n - s, suffix, s) == 0;
}

static int name_less(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/* rms above -50 dBFS, full scale 32767. */
static int above_floor(double sumsq)
{
    const double full = 32767.0;

    return sumsq > 160.0 * full * full * 1e-5;
}

static double snr_db(double sig, double err)
{
    if (err <= 0.0) {
        return 99.0;
    }
    if (sig <= 0.0) {
        return -99.0;
    }
    return 10.0 * log10(sig / err);
}

/* drop_lo..drop_hi inclusive are passed as lost frames. drop_lo < 0 disables.
 * worst_snr and worst_frame are over the frames above the level floor that
 * hold no tie. ties counts the frames left out for one.
 */
static int run_file(const char *name, int drop_lo, int drop_hi, double *file_snr, double *worst_snr,
                    int *worst_frame, int *max_abs, int *ties, int dump_pcm, bg_check *chk)
{
    char path[128];
    FILE *fp;
    c2fx_dec_t dec;
    c2m_decode md;
    c2fx_scratch_t scratch;
    double sig = 0.0;
    double err = 0.0;
    double worst = 99.0;
    int worst_at = -1;
    int max_ad = 0;
    int tie_tail = 0;
    int tie_count = 0;
    int n = 0;

    snprintf(path, sizeof path, "vectors/%s", name);
    fp = fopen(path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "cannot open %s\n", path);
        return 1;
    }
    c2fx_dec_init(&dec);
    c2m_decode_init(&md);
    md.noise_floor = note_model_choice;
    md.noise_floor_user = chk;
    for (;;) {
        uint8_t raw[C2M_FRAME_BYTES];
        c2m_indices idx;
        int16_t model[C2M_FRAME_SAMPLES];
        int16_t fx[C2FX_FRAME_LEN];
        double fs = 0.0;
        double fe = 0.0;
        int16_t bg_before = dec.bg_log2_q11;
        int lost = n >= drop_lo && n <= drop_hi;
        int differ = 0;
        int tie;
        double est_diff;
        size_t got = fread(raw, 1, C2M_FRAME_BYTES, fp);

        if (got == 0) {
            break;
        }
        if (got != C2M_FRAME_BYTES) {
            fprintf(stderr, "%s: truncated frame %d\n", name, n);
            fclose(fp);
            return 1;
        }
        memset(chk->model_random, 1, sizeof chk->model_random);
        memset(chk->model_margin_db, 0, sizeof chk->model_margin_db);
        c2fx_decode(&dec, lost ? NULL : raw, fx, &scratch);
        if (lost) {
            c2m_decode_pcm(&md, NULL, model);
        } else {
            c2m_frame_unpack(raw, &idx);
            c2m_decode_pcm(&md, &idx, model);
        }
        /* The tail and the silence of a long loss synthesize nothing, and
         * leave the model at start-up.
         */
        if (!lost || md.has_prev) {
            fx_choices(bg_before, &scratch, lost, chk);
            differ = compare_choices(chk);
        }
        tie = differ != 0 || tie_tail;
        tie_tail = (differ & 2) != 0;
        est_diff = fabs(md.bg_db - (double)dec.bg_log2_q11 * DB_PER_Q11);
        if (est_diff > chk->worst_est_db) {
            chk->worst_est_db = est_diff;
        }
        if (dump_pcm && fwrite(fx, sizeof fx[0], C2FX_FRAME_LEN, stdout) != C2FX_FRAME_LEN) {
            fprintf(stderr, "%s: cannot write frame %d PCM\n", name, n);
            fclose(fp);
            return 1;
        }
        for (int i = 0; i < C2FX_FRAME_LEN; i++) {
            double d = (double)model[i] - (double)fx[i];
            int ad = (int)model[i] - (int)fx[i];

            if (ad < 0) {
                ad = -ad;
            }
            if (ad > max_ad && !tie) {
                max_ad = ad;
            }
            fs += (double)model[i] * (double)model[i];
            fe += d * d;
        }
        sig += fs;
        err += fe;
        if (tie) {
            double sn = snr_db(fs, fe);

            tie_count += 1;
            chk->tie_frames += 1;
            if (above_floor(fs) && sn < chk->worst_tie_snr) {
                chk->worst_tie_snr = sn;
                snprintf(chk->worst_tie_where, sizeof chk->worst_tie_where, "%s frame %d%s", name, n,
                         drop_lo >= 0 ? " (drop run)" : "");
            }
        } else if (above_floor(fs)) {
            double sn = snr_db(fs, fe);

            if (worst_at < 0 || sn < worst) {
                worst = sn;
                worst_at = n;
            }
        }
        n += 1;
    }
    fclose(fp);
    if (n == 0) {
        fprintf(stderr, "%s: no frames\n", name);
        return 1;
    }
    if ((double)tie_count > TIE_FRAMES_MAX * (double)n) {
        fprintf(stderr, "%s: %d of %d frames hold a tie\n", name, tie_count, n);
        return 1;
    }
    *file_snr = snr_db(sig, err);
    *worst_snr = worst_at >= 0 ? worst : 99.0;
    *worst_frame = worst_at;
    *max_abs = max_ad;
    *ties = tie_count;
    return 0;
}

int main(int argc, char **argv)
{
    int dump_pcm = argc == 2 && strcmp(argv[1], "--pcm") == 0;
    FILE *report = dump_pcm ? stderr : stdout;
    DIR *dp;
    struct dirent *ent;
    char names[MAX_SETS][NAME_LEN];
    int count = 0;
    int failed = 0;
    bg_check chk;

    if (argc != 1 && !dump_pcm) {
        fprintf(stderr, "usage: test_fx_decode [--pcm]\n");
        return 2;
    }
    dp = opendir("vectors");
#ifdef C2M_POSTFILTER_PDF
    fprintf(report, "SNR comparison skipped: libc2fx implements only the default post-filter pair\n");
#endif
    if (dp == NULL) {
        fprintf(stderr, "cannot open vectors (run from the repository root)\n");
        return 1;
    }
    while ((ent = readdir(dp)) != NULL) {
        if (!ends_with(ent->d_name, ".c2")) {
            continue;
        }
        if (count >= MAX_SETS || strlen(ent->d_name) >= NAME_LEN) {
            fprintf(stderr, "too many bitstreams in vectors\n");
            closedir(dp);
            return 1;
        }
        memcpy(names[count], ent->d_name, strlen(ent->d_name) + 1);
        count += 1;
    }
    closedir(dp);
    if (count == 0) {
        fprintf(stderr, "no .c2 files in vectors\n");
        return 1;
    }
    qsort(names, (size_t)count, NAME_LEN, name_less);
    memset(&chk, 0, sizeof chk);
    chk.worst_tie_snr = 99.0;
    for (int s = 0; s < count; s++) {
        double file_snr = 0.0;
        double worst = 0.0;
        double drop_snr = 0.0;
        double drop_worst = 0.0;
        int worst_frame = 0;
        int drop_frame = 0;
        int max_abs = 0;
        int drop_abs = 0;
        int ties = 0;
        int drop_ties = 0;

        if (run_file(names[s], -1, -1, &file_snr, &worst, &worst_frame, &max_abs, &ties, dump_pcm, &chk) != 0 ||
            run_file(names[s], 10, 16, &drop_snr, &drop_worst, &drop_frame, &drop_abs, &drop_ties, dump_pcm, &chk) != 0) {
            return 1;
        }
        fprintf(report, "%-24s file %6.2f dB  worst %6.2f dB (frame %3d)  maxabs %3d  ties %d"
                "  drop %6.2f dB  drop-worst %6.2f (frame %3d)  drop-maxabs %3d  ties %d\n",
                names[s], file_snr, worst, worst_frame, max_abs, ties, drop_snr, drop_worst, drop_frame, drop_abs,
                drop_ties);
#ifndef C2M_POSTFILTER_PDF
        if (file_snr < SNR_BAR || worst < SNR_BAR || drop_snr < SNR_BAR || drop_worst < SNR_BAR) {
            fprintf(stderr, "%s: SNR below %.0f dB\n", names[s], SNR_BAR);
            failed = 1;
        }
#endif
    }
    fprintf(report, "background rule, both decoders running free: %ld voiced harmonics, %ld choices differ"
            " (furthest from the floor %.4f dB), estimates within %.4f dB\n",
            chk.choices, chk.differ, chk.worst_tie_db, chk.worst_est_db);
    fprintf(report, "frames left out of the frame bar for a tie or its overlap tail: %ld; the worst of them %.2f dB (%s)\n",
            chk.tie_frames, chk.worst_tie_snr, chk.tie_frames ? chk.worst_tie_where : "none");
    if (chk.worst_tie_db > BG_TIE_DB || chk.worst_est_db > BG_EST_DB) {
        fprintf(stderr, "background rule: fixed point and the model disagree beyond a tie\n");
        failed = 1;
    }
    if (dump_pcm && fflush(stdout) != 0) {
        fprintf(stderr, "cannot flush D3 PCM\n");
        return 1;
    }
    return failed ? 1 : 0;
}
