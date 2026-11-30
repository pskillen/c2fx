// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors

#include "c2m_synth.h"

#include "c2m_lpc.h"

#include <math.h>
#include <stddef.h>

/* int16 saturation. The positive clip observed on speech is +32767. */
#define C2M_SAMPLE_MAX 32767.0
#define C2M_SAMPLE_MIN (-32767.0)

/* [c2fx design] Bias so floor(bin + 0.5) does not fall short on an exact
 * half. On a quantizer w0 the unrounded bin is m*(128 + 7*i)/40 (a grid
 * index) or m*(256 + 7*(i_prev + i_cur))/80 (a midpoint). A value that is
 * not an exact half is therefore at least 1/80 from the next half. The
 * double product stays within one ulp of that rational, about 1e-13, on
 * either side. 1e-9 is larger than that error and far smaller than 1/80,
 * so it cannot move a bin that is not tied. An exact half that the double
 * rounds up already takes the half-up bin; the bias only repairs a shortfall.
 */
#define C2M_HARM_BIN_BIAS 1e-9

int c2m_harm_bin(int m, double w0)
{
    double bin_f = (double)m * w0 * (double)C2M_DFT_SIZE / (2.0 * C2M_PI);

    return (int)floor(bin_f + 0.5 + C2M_HARM_BIN_BIAS);
}

void c2m_ola_hop(double ola[C2M_HOP], const double block[C2M_FRAME_SAMPLES], double out[C2M_HOP])
{
    for (int n = 0; n < C2M_HOP; n++) {
        double rise = (double)n / (double)C2M_HOP;
        double fall = 2.0 - (double)(n + C2M_HOP) / (double)C2M_HOP;

        out[n] = ola[n] + rise * block[n];
        ola[n] = fall * block[n + C2M_HOP];
    }
}

void c2m_synth_block(c2m_decode *st, const c2m_subframe *sub, double block[C2M_FRAME_SAMPLES])
{
    double a[C2M_LPC_ORDER + 1];
    double lpc_power[C2M_SPECTRUM_BINS];
    c2m_envelope env;
    double minphase[C2M_SPECTRUM_BINS + 1];
    double y[C2M_DFT_SIZE];
    double gain;
    double floor_amp;

    c2m_lsp_to_lpc(sub->lsp_rad, a);
    c2m_lpc_power(a, lpc_power);
    c2m_min_phase(lpc_power, minphase);
    c2m_envelope_sample(a, sub->w0, sub->energy_db, &env);
    st->phi1 = c2m_advance_excitation(st->phi1, sub->w0, sub->voiced);
    /* Peak of one harmonic is A_m * 10^(gain/20). That is the spec 6.3
     * sinusoid peak; the gain already includes the one-sided factor of about 2.
     */
    gain = pow(10.0, C2M_SYNTH_GAIN_DB / 20.0);
    /* Spec 7.1. The level is the mean harmonic power. [c2fx design] An
     * unvoiced sub-frame a is averaged over 80 harmonics, the count c2dec
     * gives it, using the harmonics this model has for it. A lost frame
     * does not move the estimate.
     */
    if (sub->bg_unvoiced && st->lost_run == 0) {
        double power = 0.0;

        for (int m = 0; m < env.count; m++) {
            power += env.amp[m] * env.amp[m];
        }
        if (power > 0.0) {
            double level = 10.0 * log10(power / (double)(sub->index == 0 ? C2M_BG_A_HARMONICS : env.count));

            if (level < C2M_BG_THRESH_DB) {
                st->bg_db += C2M_BG_STEP * (level - st->bg_db);
            }
        }
    }
    floor_amp = C2M_BG_MARGIN * pow(10.0, st->bg_db / 20.0);
    for (int n = 0; n < C2M_DFT_SIZE; n++) {
        y[n] = 0.0;
    }
    for (int m = 1; m <= env.count; m++) {
        int bin = c2m_harm_bin(m, sub->w0);
        int random_phase = !sub->voiced;
        double exc;
        double theta;
        double amp;
        double omega;
        double c;
        double s;
        double wc;
        double ws;

        if (sub->voiced) {
            /* A voiced harmonic under the background floor is noise. */
            random_phase = env.amp[m - 1] < floor_amp;
            if (st->noise_floor != NULL) {
                double margin_db = env.amp[m - 1] > 0.0 ? 20.0 * log10(env.amp[m - 1] / floor_amp) : -999.0;

                random_phase = st->noise_floor(sub->index, m, random_phase, margin_db, st->noise_floor_user) != 0;
            }
        }
        if (random_phase) {
            exc = c2m_random_phase(&st->rng);
        } else {
            exc = (double)m * st->phi1;
        }
        if (bin < 1 || bin > C2M_SPECTRUM_BINS) {
            continue;
        }
        theta = exc + minphase[bin];
        amp = env.amp[m - 1] * gain;
        omega = 2.0 * C2M_PI * (double)bin / (double)C2M_DFT_SIZE;
        c = cos(theta);
        s = sin(theta);
        wc = cos(omega);
        ws = sin(omega);
        for (int n = 0; n < C2M_DFT_SIZE; n++) {
            double next_c = c * wc - s * ws;

            y[n] += amp * c;
            s = c * ws + s * wc;
            c = next_c;
        }
    }
    /* Block centered on index 0: rising half from the end, falling half from the start. */
    for (int n = 0; n < C2M_HOP; n++) {
        block[n] = y[C2M_DFT_SIZE - C2M_HOP + n];
        block[C2M_HOP + n] = y[n];
    }
}

static int16_t sat_round(double x)
{
    if (x > C2M_SAMPLE_MAX) {
        x = C2M_SAMPLE_MAX;
    } else if (x < C2M_SAMPLE_MIN) {
        x = C2M_SAMPLE_MIN;
    }
    return (int16_t)round(x);
}

/* After the repeat limit, play the stored overlap tail out once (zero block). */
static void flush_lost_tail(c2m_decode *st, int16_t out[C2M_FRAME_SAMPLES])
{
    double block[C2M_FRAME_SAMPLES];
    double hop[C2M_HOP];

    for (int n = 0; n < C2M_FRAME_SAMPLES; n++) {
        block[n] = 0.0;
    }
    for (int s = 0; s < 2; s++) {
        c2m_ola_hop(st->ola, block, hop);
        for (int n = 0; n < C2M_HOP; n++) {
            out[s * C2M_HOP + n] = sat_round(hop[n]);
        }
    }
}

static void write_silence(c2m_decode *st, int16_t out[C2M_FRAME_SAMPLES])
{
    for (int n = 0; n < C2M_FRAME_SAMPLES; n++) {
        out[n] = 0;
    }
    for (int n = 0; n < C2M_HOP; n++) {
        st->ola[n] = 0.0;
    }
}

/* After the repeat limit, the next good frame fades in on the start-up path. */
static void restore_startup(c2m_decode *st)
{
    uint32_t rng = st->rng;
    c2m_noise_floor_fn hook = st->noise_floor;
    void *hook_user = st->noise_floor_user;
    double bg_db = st->bg_db;

    c2m_decode_init(st);
    st->rng = rng;
    st->bg_db = bg_db;
    st->noise_floor = hook;
    st->noise_floor_user = hook_user;
}

static const c2m_indices *lost_frame(c2m_decode *st, c2m_indices *rep)
{
    int energy;

    st->lost_run += 1;
    if (!st->has_prev || st->lost_run > C2M_LOST_MAX_FRAMES) {
        return NULL;
    }
    energy = st->prev_e - C2M_LOST_ENERGY_STEPS;
    if (energy < 0) {
        energy = 0;
    }
    rep->v_a = st->prev_voiced;
    rep->v_b = st->prev_voiced;
    rep->i = st->prev_i;
    rep->e = energy;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        rep->d[j] = st->prev_d[j];
    }
    return rep;
}

void c2m_decode_pcm(c2m_decode *st, const c2m_indices *idx, int16_t out[C2M_FRAME_SAMPLES])
{
    c2m_subframe sub[2];
    c2m_indices repeated;
    double block[C2M_FRAME_SAMPLES];
    double hop[C2M_HOP];

    if (idx == NULL) {
        idx = lost_frame(st, &repeated);
        if (idx == NULL) {
            if (st->lost_run == C2M_LOST_MAX_FRAMES + 1) {
                flush_lost_tail(st, out);
            } else {
                write_silence(st, out);
            }
            restore_startup(st);
            return;
        }
    } else {
        st->lost_run = 0;
    }

    c2m_decode_frame(st, idx, sub);
    for (int s = 0; s < 2; s++) {
        c2m_synth_block(st, &sub[s], block);
        c2m_ola_hop(st->ola, block, hop);
        for (int n = 0; n < C2M_HOP; n++) {
            out[s * C2M_HOP + n] = sat_round(hop[n]);
        }
    }
}
