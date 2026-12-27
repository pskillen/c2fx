// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Spec 6, revision 5. |A|^2 at the 256 bins of a 512-point DFT, then the
// post filter in the log2 domain, the sum-preserving rescale, energy, bass
// boost, half-open band sums, square root and the first-harmonic scale.

#include "c2fx_internal.h"

#include "c2fx_dsp.h"
#include "c2fx_fxp.h"

#define SPECTRUM_BINS 256

/* dft_log_power2 takes the taps after the first in odd and even pairs. */
C2FX_STATIC_ASSERT(C2FX_PRIV_LSP_ORDER % 2 == 0, lsp_order_is_even);

/* 0.275 in Q15. round(0.275 * 32768) = 9011. */
#define C2FX_BETA_Q15 9011

/* log2(1.96) in Q11. round(log2(1.96) * 2048) = 1988. Real value 1.96. */
#define C2FX_BASS_LOG2_Q11 1988

/* log2(0.032) in Q11. round(log2(0.032) * 2048) = -10170. Real value 0.032. */
#define C2FX_HARM1_LOG2_Q11 (-10170)

/* 1e-6 = 1125899907 * 2^-50. Relative error about 1.4e-10. */
#define C2FX_POWER_FLOOR_MANT 1125899907u
#define C2FX_POWER_FLOOR_EXP (-50)

/* gamma = 0.6. gamma^k in Q15, k = 1..10. k = 0 is exactly 1 and is not
 * multiplied. round(0.6^k * 32768).
 */
static const int16_t gamma_q15[C2FX_PRIV_LSP_ORDER + 1] = {
    32767, 19661, 11796, 7078, 4247, 2548, 1529, 917, 550, 330, 198
};

/* cos(2*pi/512) and sin(2*pi/512) in Q30.
 * Real values 0.999924701839 and 0.012271538286.
 */
#define ROT_COS_Q30 1073660973
#define ROT_SIN_Q30 13176464

static uint32_t iabs32(int32_t x)
{
    if (x >= 0) {
        return (uint32_t)x;
    }
    return (uint32_t)(-(x + 1)) + 1u;
}

/* |X|^2 = mant * 2^exp, mant in [2^30, 2^31) or 0. */
static void mag2_norm(int32_t re, int32_t im, uint32_t *mant, int *exp)
{
    uint32_t ar = iabs32(re);
    uint32_t ai = iabs32(im);
    uint32_t peak = ar > ai ? ar : ai;
    int sh;
    uint32_t mag;
    int left;

    if (peak == 0u) {
        *mant = 0u;
        *exp = 0;
        return;
    }
    /* Bring the larger part into [2^14, 2^15) so the squares fit in 30 bits. */
    sh = 17 - c2fx_clz32(peak);
    if (sh > 0) {
        ar >>= sh;
        ai >>= sh;
    } else if (sh < 0) {
        ar <<= -sh;
        ai <<= -sh;
    }
    mag = ar * ar + ai * ai;
    left = c2fx_clz32(mag) - 1;
    *mant = mag << left;
    *exp = 2 * sh - left;
}

/* Both inputs normalized (or zero). Sum is normalized on output. */
static void add_norm(uint32_t *m0, int *e0, uint32_t m1, int e1)
{
    uint32_t a;
    uint32_t b;
    int ea;
    int eb;
    int d;
    uint64_t sum;
    int top;
    int sh;

    if (m1 == 0u) {
        return;
    }
    if (*m0 == 0u) {
        *m0 = m1;
        *e0 = e1;
        return;
    }
    a = *m0;
    ea = *e0;
    b = m1;
    eb = e1;
    if (eb > ea) {
        uint32_t tm = a;
        int te = ea;

        a = b;
        ea = eb;
        b = tm;
        eb = te;
    }
    d = ea - eb;
    if (d >= 32) {
        *m0 = a;
        *e0 = ea;
        return;
    }
    sum = (uint64_t)a + ((uint64_t)b >> d);
    top = 63 - c2fx_clz64(sum);
    sh = top - 30;
    if (sh > 0) {
        sum >>= sh;
    } else if (sh < 0) {
        sum <<= -sh;
    }
    *m0 = (uint32_t)sum;
    *e0 = ea + sh;
}

static int32_t log2_mag(uint32_t mant, int exp)
{
    if (mant == 0u) {
        return -(64 << 11);
    }
    return c2fx_log2_q11(mant) + exp * 2048;
}

/* 2^(delta/2048) as a Q20 fraction, for delta <= 0. 1.0 is 1<<20. */
static uint32_t exp2_neg_q20(int32_t delta)
{
    int32_t ip;
    uint32_t fr;
    uint32_t i;
    uint32_t f;
    uint32_t m;
    int shift;

    if (delta >= 0) {
        return 1u << 20;
    }
    if (delta <= -20 * 2048) {
        return 0u;
    }
    {
        uint32_t mag = (uint32_t)(-delta);
        uint32_t whole = mag >> 11;
        uint32_t rem = mag & 2047u;

        if (rem == 0u) {
            ip = -(int32_t)whole;
            fr = 0u;
        } else {
            ip = -(int32_t)whole - 1;
            fr = 2048u - rem;
        }
    }
    i = fr >> 5;
    f = fr & 31u;
    m = (uint32_t)c2fx_exp2_tab[i] +
        (((uint32_t)(c2fx_exp2_tab[i + 1] - c2fx_exp2_tab[i]) * f) >> 5);
    /* m is Q14 of 2^(fr/2048) in [1, 2). Result Q20 = m * 2^(ip + 6). */
    shift = ip + 6;
    if (shift >= 0) {
        return m << shift;
    }
    if (-shift >= 31) {
        return 0u;
    }
    return m >> -shift;
}

/* log2 of (sum 2^(v[k]/2048) + 2^(extra/2048)), in Q11. */
int32_t c2fx_log2_sum(const int32_t *v, int n, int32_t extra)
{
    int32_t maxv = extra;
    uint32_t acc = 0;

    for (int k = 0; k < n; k++) {
        if (v[k] > maxv) {
            maxv = v[k];
        }
    }
    acc += exp2_neg_q20(extra - maxv);
    for (int k = 0; k < n; k++) {
        acc += exp2_neg_q20(v[k] - maxv);
    }
    if (acc == 0u) {
        return maxv - 20 * 2048;
    }
    return maxv + c2fx_log2_q11(acc) - 20 * 2048;
}

/* Multiply (re, im) by cis(2*pi/512), both factors in Q30. */
static void rot_bin(int32_t *re, int32_t *im)
{
    int32_t r = *re;
    int32_t i = *im;

    *re = c2fx_mulshr(r, ROT_COS_Q30, 30) - c2fx_mulshr(i, ROT_SIN_Q30, 30);
    *im = c2fx_mulshr(r, ROT_SIN_Q30, 30) + c2fx_mulshr(i, ROT_COS_Q30, 30);
}

/* Multiply (re, im) by (cr, ci), all Q30. */
static void rot_by(int32_t *re, int32_t *im, int32_t cr, int32_t ci)
{
    int32_t r = *re;
    int32_t i = *im;

    *re = c2fx_mulshr(r, cr, 30) - c2fx_mulshr(i, ci, 30);
    *im = c2fx_mulshr(r, ci, 30) + c2fx_mulshr(i, cr, 30);
}

/* log2(|A|^2) or log2(|A|^2 + 1e-6) of one DFT bin, given the bin's
 * accumulated (re, im). |A|^2 = |acc|^2 * 2^(-2*q).
 */
static int32_t log_power_of(int32_t re, int32_t im, int q, int floored)
{
    uint32_t mant;
    int exp;
    int true_exp;

    mag2_norm(re, im, &mant, &exp);
    true_exp = exp - 2 * q;
    if (floored) {
        add_norm(&mant, &true_exp, C2FX_POWER_FLOOR_MANT, C2FX_POWER_FLOOR_EXP);
    }
    return log2_mag(mant, true_exp);
}

/* A C-SKY build for size (-Os, with or without -mdsp) calls add_tap from its
 * two places instead of inlining it: without the DSP multiply unit that saves
 * 132 B of decoder flash. It is left to every other build to inline it. The
 * code, and so the output, is the same.
 */
#if defined(__csky__) && defined(__OPTIMIZE_SIZE__)
#define C2FX_TAP static __attribute__((noinline))
#else
#define C2FX_TAP static inline
#endif

/* Step cis on by the bin's angle, then add den * cis and num * cis into
 * acc = { den re, den im, num re, num im }, modulo 2^32.
 */
C2FX_TAP void add_tap(uint32_t acc[4], int32_t cis[2], int32_t step_r, int32_t step_i,
                      int32_t den, int32_t num)
{
    rot_by(&cis[0], &cis[1], step_r, step_i);
    acc[0] += (uint32_t)c2fx_mulshr(den, cis[0], 30);
    acc[1] += (uint32_t)c2fx_mulshr(den, cis[1], 30);
    acc[2] += (uint32_t)c2fx_mulshr(num, cis[0], 30);
    acc[3] += (uint32_t)c2fx_mulshr(num, cis[1], 30);
}

/* log2(|A|^2 + 1e-6) of den and log2(|A|^2) of num, at bins 0..255 of a
 * 512-point DFT. Not an FFT: the other 501 samples are zero, so each bin is
 * the 11-tap polynomial at that frequency. A Q15 FFT loses the cancellation
 * on sharp frames (the residual is a few thousand counts, the same size as
 * the twiddle error). This rotation is Q30, and coeff[k] / 2^q is the
 * coefficient. Both polynomials are evaluated in one pass because the
 * rotations cis(k * bin) depend on the bin alone.
 *
 * Bins b and 256 - b are worked out together. cis(x) is exp(i * x), and
 * the step of bin b is t = 2 * pi * b / 512, so bin 256 - b has the step
 * pi - t and
 *     cis(k * (pi - t)) = (-1)^k * conj(cis(k * t)).
 * With E the sum of c[k] * cis(k * t) over even k and O the sum over odd k,
 * bin b is E + O and, the c[k] being real, bin 256 - b is conj(E - O). Only
 * |.|^2 is kept, so E - O serves as it is. Bins 1..127 pair with 255..129.
 * Bin 0 pairs with bin 256, which has no output, and bin 128 with itself:
 * for those two the mirror is written first, at index 0 and 128, and the
 * bin then overwrites it.
 *
 * Range. |cis| <= 1 to within its rounding, so each term is at most
 * |c[k]| <= 2^29 and fits. The sums are taken in uint32_t, so E and O may
 * pass the int32 range on the way without harm, and every result is defined.
 * Bins 0..128 are 1.0.1's sums exactly. Bins 129..255 use the mirrored
 * rotations of bins 127..1 and differ from 1.0.1's by rounding (a few
 * thousand counts in 2^31), so a sum right at the int32 edge may wrap in one
 * version and not the other. A bin's sum can reach about 1.1 * 2^31 for LSPs
 * a frame can carry but speech does not give, and then wraps, as it has
 * since 1.0.0.
 */
static void dft_log_power2(const int32_t den[11], const int32_t num[11], int q,
                           int32_t out_den[SPECTRUM_BINS], int32_t out_num[SPECTRUM_BINS])
{
    int32_t step_r = 1 << 30;
    int32_t step_i = 0;

    for (int bin = 0; bin <= SPECTRUM_BINS / 2; bin++) {
        int mirror = (SPECTRUM_BINS - bin) & (SPECTRUM_BINS - 1);
        int32_t cis[2] = { 1 << 30, 0 };
        /* sum[0] has the even taps, E, and sum[1] the odd taps, O. */
        uint32_t sum[2][4] = { { (uint32_t)den[0], 0, (uint32_t)num[0], 0 }, { 0, 0, 0, 0 } };
        const uint32_t *even = sum[0];
        const uint32_t *odd = sum[1];

        for (int k = 1; k < C2FX_PRIV_LSP_ORDER; k += 2) {
            add_tap(sum[1], cis, step_r, step_i, den[k], num[k]);
            add_tap(sum[0], cis, step_r, step_i, den[k + 1], num[k + 1]);
        }
        out_den[mirror] = log_power_of((int32_t)(even[0] - odd[0]), (int32_t)(even[1] - odd[1]), q, 1);
        out_num[mirror] = log_power_of((int32_t)(even[2] - odd[2]), (int32_t)(even[3] - odd[3]), q, 0);
        out_den[bin] = log_power_of((int32_t)(even[0] + odd[0]), (int32_t)(even[1] + odd[1]), q, 1);
        out_num[bin] = log_power_of((int32_t)(even[2] + odd[2]), (int32_t)(even[3] + odd[3]), q, 0);
        rot_bin(&step_r, &step_i);
    }
}

/* trunc((m ± 0.5) * w0 / r + 0.5) on the exact rational.
 * Grid: w0 scale = (128 + 7*index) / 40, and numer = 2*(m ± 0.5),
 * so the edge is (numer * (128 + 7*index) + 40) / 80.
 * Midpoint of two indices uses their sum: scale (256 + 7*sum) / 80,
 * edge (numer * (256 + 7*sum) + 80) / 160.
 * An exact integer stays that integer.
 */
static int band_edge(int numer, int key, int midpoint)
{
    int num = midpoint ? 256 + 7 * key : 128 + 7 * key;
    int div = midpoint ? 160 : 80;
    int edge = (numer * num + div / 2) / div;

    if (edge < 0) {
        return 0;
    }
    if (edge > SPECTRUM_BINS) {
        return SPECTRUM_BINS;
    }
    return edge;
}

static int harmonic_count(int key, int midpoint)
{
    if (!midpoint) {
        return 10240 / (128 + 7 * key);
    }
    return 20480 / (256 + 7 * key);
}

static int harm1_scaled(int key, int midpoint)
{
    /* Strictly below 150 Hz. Index 36 is 148.4 Hz, 37 is 151.2 Hz.
     * A midpoint sum of 73 is still under 150 Hz; 74 is over.
     */
    if (!midpoint) {
        return key <= 36;
    }
    return key <= 73;
}

static int16_t sat_q11(int32_t x)
{
    if (x > 32767) {
        return 32767;
    }
    if (x < -32768) {
        return -32768;
    }
    return (int16_t)x;
}

static int32_t half_q11(int32_t x)
{
    if (x >= 0) {
        return (x + 1) / 2;
    }
    return -((-x + 1) / 2);
}

void c2fx_envelope(
    c2fx_priv_subframe *sub,
    int32_t log_den[SPECTRUM_BINS],
    int32_t log_num[SPECTRUM_BINS],
    int32_t log_p[SPECTRUM_BINS])
{
    int32_t wide[C2FX_PRIV_LSP_ORDER + 1];
    int32_t gamma[C2FX_PRIV_LSP_ORDER + 1];
    int q;
    int32_t log_scale;
    int count;
    int scale_h1;

    for (int m = 0; m < C2FX_PRIV_MAX_HARMONICS; m++) {
        sub->amp_log2_q11[m] = 0;
    }
    /* log_den is not live until the DFT below. The LSP step borrows its
     * first 39 words for P, Q and the quadratic product.
     */
    c2fx_lsp_to_lpc(sub->lsp_q1, wide, &q, log_den);
    gamma[0] = wide[0];
    for (int k = 1; k <= C2FX_PRIV_LSP_ORDER; k++) {
        gamma[k] = c2fx_mulshr(wide[k], gamma_q15[k], 15);
    }

    dft_log_power2(wide, gamma, q, log_den, log_num);

    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        int32_t diff = log_num[bin] - log_den[bin];
        /* mulshr16 gives the value of mulshr for a 16-bit factor
         * (c2fx_fxp.h), without a 64-bit product on a core that has none.
         */
        int32_t beta_term = c2fx_mulshr16(diff, C2FX_BETA_Q15, 15);

        /* log2(P') = -log2(|A|^2+eps) + beta * (log2(|Ag|^2) - log2(|A|^2+eps)). */
        log_p[bin] = -log_den[bin] + beta_term;
    }

    /* log2(P) = -log2(|A|^2 + eps). Rescale so sum(P') matches sum(P),
     * with 1e-4 added to each sum.
     */
    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        log_den[bin] = -log_den[bin];
    }
    log_scale = c2fx_log2_sum(log_den, SPECTRUM_BINS, C2FX_SUM_EPS_LOG2_Q11) -
                c2fx_log2_sum(log_p, SPECTRUM_BINS, C2FX_SUM_EPS_LOG2_Q11);
    for (int bin = 0; bin < SPECTRUM_BINS; bin++) {
        log_p[bin] += log_scale;
        log_p[bin] += sub->energy_log2_q11;
    }
    for (int bin = 0; bin < 64; bin++) {
        log_p[bin] += C2FX_BASS_LOG2_Q11;
    }

    count = harmonic_count(sub->pitch_key, sub->pitch_mid);
    if (count > C2FX_PRIV_MAX_HARMONICS) {
        count = C2FX_PRIV_MAX_HARMONICS;
    }
    sub->count = count;
    scale_h1 = harm1_scaled(sub->pitch_key, sub->pitch_mid);
    for (int m = 1; m <= count; m++) {
        int lo = band_edge(2 * m - 1, sub->pitch_key, sub->pitch_mid);
        int hi = band_edge(2 * m + 1, sub->pitch_key, sub->pitch_mid);
        int32_t log_amp;

        if (hi <= lo) {
            sub->amp_log2_q11[m - 1] = -32768;
            continue;
        }
        log_amp = half_q11(c2fx_log2_sum(log_p + lo, hi - lo, -(64 << 11)));
        if (m == 1 && scale_h1) {
            log_amp += C2FX_HARM1_LOG2_Q11;
        }
        sub->amp_log2_q11[m - 1] = sat_q11(log_amp);
    }
}
