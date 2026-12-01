// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors

#include "c2fx_internal.h"
#include "tables/c2fx_window.h"
#include "c2m_analysis.h"
#include "c2m_pitch.h"
#include "c2m_voicing.h"

#include <glob.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int16_t *read_pcm(const char *path, int *count)
{
    FILE *file = fopen(path, "rb");
    int16_t *pcm = NULL;
    long bytes;

    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0 || (bytes = ftell(file)) <= 0 ||
        bytes > INT_MAX || bytes % (2 * C2FX_PRIV_HOP * 2) != 0 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    *count = (int)(bytes / 2);
    pcm = malloc((size_t)*count * sizeof *pcm);
    if (pcm != NULL) {
        for (int i = 0; i < *count; i++) {
            int lo = fgetc(file);
            int hi = fgetc(file);
            int sample;

            if (lo == EOF || hi == EOF) {
                free(pcm);
                pcm = NULL;
                break;
            }
            sample = hi * 256 + lo;
            pcm[i] = (int16_t)(sample > INT16_MAX ? sample - 65536 : sample);
        }
    }
    fclose(file);
    return pcm;
}

#define HZ_ONE INT32_C(1048576)
/* Interpolated power against its oracle: 0.1% of the row's peak, or 16
 * counts on a row too quiet for a ratio. Measured worst: 0.06% and 10.9.
 */
#define POWER_ABS_BOUND 16.0
#define POWER_REL_BOUND 0.001
#define POWER_LOUD 1e4

typedef struct pitch_stats {
    int identical;
    int worst;
    int octaves;
    double max_hz;
} pitch_stats;

static int base_voiced(const int16_t *pcm, int n, int center, double hz)
{
    return c2m_voicing_base(c2m_voicing_snr_db(pcm, n, center, hz), c2m_voicing_tilt(pcm, n, center));
}

static void compare(pitch_stats *stats, double model_hz, int32_t fixed_hz_q20)
{
    double hz = fixed_hz_q20 / (double)HZ_ONE;
    int ref = c2m_quant_w0_index(2.0 * C2M_PI * model_hz / C2M_FS_HZ);
    int fixed = c2fx_quant_w0_index(fixed_hz_q20);
    int diff = abs(ref - fixed);
    uint32_t ref_grid_hz = (uint32_t)(50 * 128 + 350 * ref);
    uint32_t fixed_grid_hz = (uint32_t)(50 * 128 + 350 * fixed);
    uint32_t larger = ref_grid_hz > fixed_grid_hz ? ref_grid_hz : fixed_grid_hz;
    uint32_t smaller = ref_grid_hz < fixed_grid_hz ? ref_grid_hz : fixed_grid_hz;

    stats->identical += diff == 0;
    if (diff > stats->worst) {
        stats->worst = diff;
    }
    stats->octaves += (uint64_t)larger * larger > 2 * (uint64_t)smaller * smaller;
    stats->max_hz = fmax(stats->max_hz, fabs(hz - model_hz));
}

static void print_stats(const char *path, const char *tracking, const pitch_stats *stats, int rows)
{
    printf("%s %-5s %4d rows %8.4f%% identical, max index diff %3d, max Hz error %10.5f, octaves %d\n",
           path, tracking, rows, 100.0 * stats->identical / rows, stats->worst, stats->max_hz, stats->octaves);
}

/* The analysis window as the float model computes it, in the fixed table's
 * Q38. The oracles below use this and not c2fx_hann_q38, so an error in the
 * library's table cannot hide in both sides of a comparison.
 */
static void model_hann_q38(double w[C2FX_PRIV_ANALYSIS_LEN])
{
    c2m_analysis_weights(w);
    for (int i = 0; i < C2FX_PRIV_ANALYSIS_LEN; i++) {
        w[i] = ldexp(w[i], 38);
    }
}

/* The library's half table against the model's window: within one Q38 count. */
static int check_hann(void)
{
    int32_t half[C2FX_PRIV_ANALYSIS_CENTER + 1];
    double w[C2FX_PRIV_ANALYSIS_LEN];
    double worst = 0;

    c2fx_hann_q38(half);
    model_hann_q38(w);
    for (int j = 0; j <= C2FX_PRIV_ANALYSIS_CENTER; j++) {
        worst = fmax(worst, fabs((double)half[j] - w[j]));
        worst = fmax(worst, fabs((double)half[j] - w[C2FX_PRIV_ANALYSIS_LEN - 1 - j]));
    }
    if (worst > 1.0) {
        fprintf(stderr, "Hann table differs from the model's window by %.3f Q38 counts\n", worst);
        return 1;
    }
    return 0;
}

static double power_worst_rel;
static double power_worst_abs;

/* Oracle for the interpolated power[] the refinement sums over: bins 0 to
 * 384 of a 2048-point grid. The library gets them from a 512-point FFT and
 * two interpolation filters. Here each is the DTFT of the windowed row,
 * evaluated directly. power[k] is |Z|^2 / 2^28 for Z in spectrum counts
 * (a 10-bit shift of each component, then 8 bits off the square). Run
 * right after c2fx_pitch_hz: LPC analysis overwrites power[].
 */
static int check_power(const int16_t *x, const struct c2fx_priv_enc_scratch *s, const char *name)
{
    static double cos_tab[2048], sin_tab[2048];
    static int tables_ready;
    double w[C2FX_PRIV_ANALYSIS_LEN], v[C2FX_PRIV_ANALYSIS_LEN], expected[C2FX_PRIV_PITCH_POWER_BINS];
    double scale = ldexp(1.0, -c2fx_pitch_spectrum_shift(s));
    const int32_t *power = s->work.refinement.power;
    double peak = 0, error = 0;

    if (!tables_ready) {
        for (int n = 0; n < 2048; n++) {
            cos_tab[n] = cos(2 * C2M_PI * n / 2048);
            sin_tab[n] = sin(2 * C2M_PI * n / 2048);
        }
        tables_ready = 1;
    }
    model_hann_q38(w);
    for (int i = 0; i < C2FX_PRIV_ANALYSIS_LEN; i++) {
        v[i] = x[C2FX_PRIV_PITCH_BEFORE - C2FX_PRIV_ANALYSIS_CENTER + i] * w[i] * scale;
    }
    for (int k = 0; k < C2FX_PRIV_PITCH_POWER_BINS; k++) {
        double re = 0, im = 0;

        for (int i = 0; i < C2FX_PRIV_ANALYSIS_LEN; i++) {
            int n = (k * (i - C2FX_PRIV_ANALYSIS_CENTER)) & 2047;

            re += v[i] * cos_tab[n];
            im -= v[i] * sin_tab[n];
        }
        expected[k] = ldexp(re * re + im * im, -28);
        peak = fmax(peak, expected[k]);
    }
    for (int k = 0; k < C2FX_PRIV_PITCH_POWER_BINS; k++) {
        error = fmax(error, fabs((double)power[k] - expected[k]));
    }
    if (peak > POWER_LOUD) {
        power_worst_rel = fmax(power_worst_rel, error / peak);
    } else {
        power_worst_abs = fmax(power_worst_abs, error);
    }
    if (error > fmax(POWER_ABS_BOUND, POWER_REL_BOUND * peak)) {
        fprintf(stderr, "%s: interpolated power failed (error %.1f, peak %.1f)\n", name, error, peak);
        return 1;
    }
    return 0;
}

/* Compare complex bins against the centered Q38 Hann DFT. For very weak
 * in-band rows, 4096 FFT counts is an absolute floor on the 2% bound.
 */
static int check_spectrum(const int16_t *x, struct c2fx_priv_enc_scratch *s, const char *name)
{
    double hann[C2FX_PRIV_ANALYSIS_LEN];
    double expected_re[90], expected_im[90], peak = 0, error = 0;
    double scale = ldexp(1.0, -c2fx_pitch_spectrum_shift(s));
    const int32_t *spectrum = s->work.refinement.spectrum;
    c2fx_enc_row row;

    model_hann_q38(hann);
    for (int k = 0; k <= 89; k++) {
        double re = 0, im = 0;
        for (int i = 0; i < C2FX_PRIV_ANALYSIS_LEN; i++) {
            double phase = 2 * C2M_PI * k * (i - C2FX_PRIV_ANALYSIS_CENTER) / 512;
            double v = x[C2FX_PRIV_PITCH_BEFORE - C2FX_PRIV_ANALYSIS_CENTER + i] * hann[i] * scale;
            re += v * cos(phase);
            im -= v * sin(phase);
        }
        expected_re[k] = re;
        expected_im[k] = im;
        peak = fmax(peak, hypot(re, im));
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k <= 89; k++) {
            double re = spectrum[2 * k];
            double im = k ? spectrum[2 * k + 1] : 0;
            error = fmax(error, hypot(re - expected_re[k], im - expected_im[k]));
        }
        if (error > fmax(96.0, 0.00005 * peak)) {
            fprintf(stderr, "%s: spectrum DFT failed (error %.1f, peak %.1f, pass %d)\n", name, error, peak, pass);
            return 1;
        }
        if (pass == 0) {
            c2fx_lpc_analyze(x + C2FX_PRIV_PITCH_BEFORE - C2FX_PRIV_ANALYSIS_CENTER, &row, s);
        }
    }
    return 0;
}

static int run_file(const char *path)
{
    int n;
    int16_t *pcm = read_pcm(path, &n);
    struct c2fx_priv_enc_scratch scratch;
    pitch_stats model_tracking = {0};
    pitch_stats own_tracking = {0};
    double prev_model = 0;
    int32_t prev_fixed = 0;
    int rows = 0;

    if (pcm == NULL) {
        fprintf(stderr, "cannot read whole PCM frames from %s\n", path);
        return 1;
    }
    /* c2m_encode starts at center -160 and analyzes through n + 80. */
    for (int center = -2 * C2FX_PRIV_HOP; center <= n + C2FX_PRIV_HOP; center += C2FX_PRIV_HOP) {
        int16_t x[C2FX_PRIV_PITCH_SPAN];
        double model = c2m_pitch_hz(pcm, n, center, prev_model);
        int32_t fixed_with_model;
        int32_t fixed_with_own;
        int32_t prev_model_q20 = (int32_t)lround(prev_model * HZ_ONE);

        for (int j = 0; j < C2FX_PRIV_PITCH_SPAN; j++) {
            int i = center - C2FX_PRIV_PITCH_BEFORE + j;

            x[j] = i >= 0 && i < n ? pcm[i] : 0;
        }
        fixed_with_model = c2fx_pitch_hz(x, prev_model_q20, &scratch);
        if (check_power(x, &scratch, path) || check_spectrum(x, &scratch, path)) {
            free(pcm);
            return 1;
        }
        fixed_with_own = prev_fixed == prev_model_q20 ? fixed_with_model : c2fx_pitch_hz(x, prev_fixed, &scratch);
        compare(&model_tracking, model, fixed_with_model);
        compare(&own_tracking, model, fixed_with_own);
        prev_model = base_voiced(pcm, n, center, model) ? model : 0;
        /* Until fixed voicing is implemented, use model base voicing
         * evaluated at the fixed estimator's own pitch.
         */
        prev_fixed = base_voiced(pcm, n, center, fixed_with_own / (double)HZ_ONE) ? fixed_with_own : 0;
        rows++;
    }
    free(pcm);
    print_stats(path, "model", &model_tracking, rows);
    print_stats(path, "own", &own_tracking, rows);
    if ((long)model_tracking.identical * 100 < (long)rows * 98 || model_tracking.worst > 1) {
        fprintf(stderr, "%s: pitch E4 failed (%d/%d identical, worst index difference %d)\n",
                path, model_tracking.identical, rows, model_tracking.worst);
        return 1;
    }
    return 0;
}

static int run_group(const char *pattern, size_t expected)
{
    glob_t paths = {0};
    int failed = 0;

    if (glob(pattern, 0, NULL, &paths) != 0 || paths.gl_pathc != expected) {
        fprintf(stderr, "expected %zu PCM inputs matching %s\n", expected, pattern);
        globfree(&paths);
        return 1;
    }
    for (size_t i = 0; i < paths.gl_pathc; i++) {
        failed |= run_file(paths.gl_pathv[i]);
    }
    globfree(&paths);
    return failed;
}

static int check_edge(const char *name, const int16_t *x)
{
    struct c2fx_priv_enc_scratch scratch;
    int32_t pitch = c2fx_pitch_hz(x, 0, &scratch);

    if (check_power(x, &scratch, name) || check_spectrum(x, &scratch, name)) {
        return 1;
    }
    if (pitch < 50 * HZ_ONE || pitch > 400 * HZ_ONE) {
        fprintf(stderr, "%s: pitch %.6f Hz outside [50, 400]\n", name, pitch / (double)HZ_ONE);
        return 1;
    }
    return 0;
}

static int edge_rows(void)
{
    int16_t x[C2FX_PRIV_PITCH_SPAN] = {0};
    const int rates[] = {50, 400, 3999};
    uint32_t rng = UINT32_C(0xC2F32001);
    int failed = check_edge("silence", x);

    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        for (int j = 0; j < C2FX_PRIV_PITCH_SPAN; j++) {
            x[j] = (j * 2 * rates[i] / 8000) % 2 == 0 ? INT16_MIN : INT16_MAX;
        }
        failed |= check_edge("full-scale square wave", x);
    }
    for (int j = 0; j < C2FX_PRIV_PITCH_SPAN; j++) {
        int32_t value;

        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        value = (int32_t)(rng >> 16);
        x[j] = (int16_t)(value > INT16_MAX ? value - 65536 : value);
    }
    failed |= check_edge("full-scale noise", x);
    for (int j = 0; j < C2FX_PRIV_PITCH_SPAN; j++) {
        x[j] = j % 160 == 0 ? INT16_MAX : 0;
    }
    return failed | check_edge("50 Hz impulse train", x);
}

static int quantizer_boundaries(void)
{
    const int32_t width = 350 * (HZ_ONE / 128);
    int failed = 0;

    for (int k = 0; k < 127; k++) {
        int32_t mid = 50 * HZ_ONE + k * width + width / 2;

        if (c2fx_quant_w0_index(mid - 1) != k || c2fx_quant_w0_index(mid) != k + 1) {
            fprintf(stderr, "w0 midpoint %d: expected the upper index at the tie\n", k);
            failed = 1;
        }
    }
    return failed;
}

int main(void)
{
    int failed = quantizer_boundaries() | check_hann();

    failed |= edge_rows();
    failed |= run_group("tests/data/voice/*.pcm", 4);
    failed |= run_group("tests/data/signals/*.pcm", 10);
    printf("interpolated power: worst error %.4f%% of the row's peak on loud rows, %.1f counts on quiet rows\n",
           100 * power_worst_rel, power_worst_abs);
    return failed;
}
