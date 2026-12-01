// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Private. This file exists so that sizeof(c2fx_dec_t), sizeof(c2fx_enc_t)
// and sizeof(c2fx_scratch_t) work in the caller's code. Nothing in it is
// API: not the macros, not the helper types, not a single member. All of it
// may change in any release, patch releases included; only the sizes are
// promised (c2fx.h). Include c2fx.h, never this file.

#ifndef C2FX_TYPES_H
#define C2FX_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define C2FX_PRIV_LSP_ORDER 10
#define C2FX_PRIV_MAX_HARMONICS 80

typedef struct c2fx_priv_indices {
    int v_a; /* 1 = sub-frame a voiced */
    int v_b; /* 1 = sub-frame b voiced */
    int i;   /* w0 index, 0..127 */
    int e;   /* energy index, 0..31 */
    int d[C2FX_PRIV_LSP_ORDER]; /* LSP delta indices, d[0] is d1 */
} c2fx_priv_indices;

/* One sub-frame after dequant and the envelope.
 * lsp_q1 is Hz times 2 (the 0.5 Hz unit). w0 is the phase step, 2^32 = one
 * turn. energy_log2_q11 is log2 of the linear power. amp_log2_q11[m - 1] is
 * log2 of harmonic m's amplitude in Q11; int16 saturation caps near 2^16
 * linear (about 96 dB), below waveform clip. pitch_key is the w0 index,
 * or the sum of the two indices when w0 was averaged. pitch_mid says which.
 * Band edges and the harmonic bin are exact rationals of that key.
 */
typedef struct c2fx_priv_subframe {
    int voiced;
    uint32_t w0;
    int count;
    int pitch_key;
    int pitch_mid;
    int16_t energy_log2_q11;
    int16_t lsp_q1[C2FX_PRIV_LSP_ORDER];
    int16_t amp_log2_q11[C2FX_PRIV_MAX_HARMONICS];
} c2fx_priv_subframe;

/* Previous sub-frame b. 24 bytes on this ABI (four flags, ten int16 LSPs). */
typedef struct c2fx_priv_front {
    uint8_t ready;
    uint8_t prev_voiced;
    uint8_t prev_i;
    uint8_t prev_e;
    int16_t prev_lsp_q1[C2FX_PRIV_LSP_ORDER];
} c2fx_priv_front;

#define C2FX_PRIV_HOP 80
#define C2FX_PRIV_DFT 512

/* Persistent decoder state. ola[] is Q8 (linear sample times 256). All
 * zeros is the start-up state, which is why rng holds the noise generator's
 * state XOR its seed (C2FX_PHASE_SEED): a generator at zero never moves.
 */
struct c2fx_dec {
    c2fx_priv_front front;
    c2fx_priv_indices prev_idx;
    uint32_t phi1;
    uint32_t rng;
    int32_t ola[C2FX_PRIV_HOP];
    uint8_t lost_run;
    /* Background estimate (spec 7.1): log2 of an amplitude, Q11. It sits in
     * what was tail padding after lost_run, so the struct did not grow.
     */
    int16_t bg_log2_q11;
};

/* Temporary decoder buffers. */
struct c2fx_priv_dec_scratch {
    /* Envelope(k) runs, then synthesis(k). log_den is work[0..255], so the
     * envelope's log spectrum is the input of synthesis and no third DFT is
     * needed. log_num and log_p (work[256..511], spec[0..255]) are dead once
     * the envelope returns; their results live in sub. The union keeps its
     * size: nothing was added.
     */
    union {
        struct {
            int32_t work[C2FX_PRIV_DFT];
            int32_t spec[C2FX_PRIV_DFT];
        } synth;
        struct {
            int32_t log_den[256];
            int32_t log_num[256];
            int32_t log_p[256];
        } envelope;
    } buffers;
    c2fx_priv_subframe sub[2];
};

#define C2FX_PRIV_ANALYSIS_CENTER 139
#define C2FX_PRIV_ANALYSIS_LEN (2 * C2FX_PRIV_ANALYSIS_CENTER + 1)

#define C2FX_PRIV_PITCH_BEFORE 260
#define C2FX_PRIV_PITCH_AFTER 160
#define C2FX_PRIV_PITCH_SPAN (C2FX_PRIV_PITCH_BEFORE + C2FX_PRIV_PITCH_AFTER)
#define C2FX_PRIV_PITCH_MAX_LAG 160
#define C2FX_PRIV_PITCH_POWER_BINS 385
/* Original FFT grid, including the interpolation filter's guard bins. */
#define C2FX_PRIV_PITCH_GRID_GUARD 8
#define C2FX_PRIV_PITCH_GRID_LAST 104

#ifndef C2FX_NO_ENCODER
struct c2fx_enc {
    int16_t pcm[C2FX_PRIV_PITCH_SPAN + C2FX_PRIV_HOP];
    c2fx_priv_indices pending;
    int32_t prev_hz_q20;
    uint8_t ready;
    uint8_t prev_odd_base;
    uint8_t even_base;
    uint8_t even_tilt;
};
#endif

/* LPC and pitch use the workspace sequentially. */
struct c2fx_priv_enc_scratch {
    union {
        struct {
            int32_t windowed[C2FX_PRIV_ANALYSIS_LEN];
            int64_t r[C2FX_PRIV_LSP_ORDER + 1];
            int64_t a[C2FX_PRIV_LSP_ORDER + 1];
            int64_t poly[C2FX_PRIV_LSP_ORDER / 2 + 1];
        } lpc;
        struct {
            union {
                int32_t fft[C2FX_PRIV_DFT];
                int64_t energy_by_lag[C2FX_PRIV_PITCH_MAX_LAG + 1];
            } transform;
            int32_t notch[367];
            union {
                int64_t fir[64];
                uint32_t power[130];
            } stage;
        } coarse;
        struct {
            int32_t power[C2FX_PRIV_PITCH_POWER_BINS];
            union {
                int32_t hann[C2FX_PRIV_ANALYSIS_CENTER + 1];
                int32_t grid[4 * (C2FX_PRIV_PITCH_GRID_GUARD + C2FX_PRIV_PITCH_GRID_LAST) + 2];
            } interp;
            int32_t spectrum[C2FX_PRIV_DFT];
            int spectrum_shift;
        } refinement;
    } work;
};

union c2fx_scratch {
    struct c2fx_priv_dec_scratch dec;
#ifndef C2FX_NO_ENCODER
    struct c2fx_priv_enc_scratch enc;
#endif
};

#ifdef __cplusplus
}
#endif

#endif
