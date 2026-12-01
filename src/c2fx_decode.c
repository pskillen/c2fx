// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Public decoder. State that survives a call lives in c2fx_dec_t: the
// previous sub-frame, excitation phase, noise generator and the Q8
// overlap tail. Buffers that do not survive (two 512-point FFTs, the
// envelope spectra and the two sub-frames) come from the caller's scratch.

#include "c2fx.h"

#include "c2fx_internal.h"

#include <stddef.h>

/* The sizes c2fx.h promises not to exceed within 1.x. A change that grows
 * an object fails here, on every target.
 */
C2FX_STATIC_ASSERT(sizeof(c2fx_dec_t) <= 412, dec_size);
#ifdef C2FX_NO_ENCODER
C2FX_STATIC_ASSERT(sizeof(c2fx_scratch_t) <= 4504, scratch_size);
#else
C2FX_STATIC_ASSERT(sizeof(c2fx_scratch_t) <= 5392, scratch_size);
C2FX_STATIC_ASSERT(sizeof(c2fx_enc_t) <= 1064, enc_size);
#endif

/* What the code relies on beyond ISO C99 (docs/integration.md, "What the
 * compiler must do"): an int of at least 32 bits, two's complement, an
 * arithmetic right shift of negative values, and a conversion of an
 * out-of-range unsigned value to a signed type that wraps. All four are
 * implementation-defined in C99; GCC and Clang define them this way on
 * every target, and a compiler that does not fails here.
 */
C2FX_STATIC_ASSERT(sizeof(int) >= 4, int_32_bits);
C2FX_STATIC_ASSERT((-1 >> 1) == -1, arithmetic_right_shift);
C2FX_STATIC_ASSERT((-1 & 3) == 3, twos_complement);
C2FX_STATIC_ASSERT((int32_t)UINT32_C(0xffffffff) == -1, unsigned_to_signed_wraps);

void c2fx_dec_init(c2fx_dec_t *d)
{
    /* All zeros is the start-up state: c2fx.h says so. The start-up LSPs of
     * spec 4 are not stored; c2fx_dequant_frame makes them for the first
     * frame. The generator's seed is not stored either (c2fx_types.h).
     */
    *d = (c2fx_dec_t){0};
}

void c2fx_dec_flush(c2fx_dec_t *d, int16_t pcm[C2FX_FRAME_LEN])
{
    uint32_t rng = d->rng;
    int16_t bg = d->bg_log2_q11;

    c2fx_ola_tail(d->ola, pcm);
    for (int n = C2FX_PRIV_HOP; n < C2FX_FRAME_LEN; n++) {
        pcm[n] = 0;
    }
    /* Start-up state, keeping the noise generator and the background
     * estimate: the background has not changed because a stream ended.
     */
    c2fx_dec_init(d);
    d->rng = rng;
    d->bg_log2_q11 = bg;
}

static void synthesize_frame(c2fx_dec_t *st, struct c2fx_priv_dec_scratch *sc, int16_t *pcm, int lost)
{
    int32_t *log_den = sc->buffers.envelope.log_den;
    int32_t *log_num = sc->buffers.envelope.log_num;
    int32_t *log_p = sc->buffers.envelope.log_p;
    int32_t *work = sc->buffers.synth.work;
    int32_t *spec = sc->buffers.synth.spec;
    int32_t floor_q11;
    uint32_t rng = st->rng ^ C2FX_PHASE_SEED;

    /* Envelope then synthesis, one sub-frame at a time. The envelope leaves
     * log2(1 / (|A|^2 + 1e-6)) in log_den, which is work[0..255] (see
     * c2fx_priv_dec_scratch), and synthesis reads it from there. Synthesis then
     * overwrites the scratch, so the second envelope starts afresh.
     * Between the two, the background rule (spec 7.1) reads the harmonic
     * amplitudes and uses spec, which is dead until synthesis clears it.
     */
    c2fx_envelope(&sc->sub[0], log_den, log_num, log_p);
    floor_q11 = c2fx_bg_step(&st->bg_log2_q11, &sc->sub[0], lost, spec);
    c2fx_synth_hop(&sc->sub[0], work, spec, &st->phi1, &rng, floor_q11, st->ola, pcm);
    c2fx_envelope(&sc->sub[1], log_den, log_num, log_p);
    floor_q11 = c2fx_bg_step(&st->bg_log2_q11, &sc->sub[1], lost, spec);
    c2fx_synth_hop(&sc->sub[1], work, spec, &st->phi1, &rng, floor_q11, st->ola, pcm + C2FX_PRIV_HOP);
    st->rng = rng ^ C2FX_PHASE_SEED;
}

void c2fx_decode(c2fx_dec_t *d, const uint8_t *bits, int16_t pcm[C2FX_FRAME_LEN], c2fx_scratch_t *scratch)
{
    struct c2fx_priv_dec_scratch *sc = &scratch->dec;
    c2fx_priv_indices idx;

    if (bits == NULL) {
        if (!c2fx_lost_take(d, &idx)) {
            /* Spec 9: the tail once, then zeros, since a flushed decoder
             * has an empty overlap.
             */
            c2fx_dec_flush(d, pcm);
            return;
        }
    } else {
        d->lost_run = 0;
        c2fx_frame_unpack(bits, &idx);
        d->prev_idx = idx;
    }

    c2fx_dequant_frame(&d->front, &idx, sc->sub);
    synthesize_frame(d, sc, pcm, bits == NULL);
}
