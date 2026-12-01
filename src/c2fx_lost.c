// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// Spec 9. A null frame repeats the previous model with the energy index
// lowered by C2FX_LOST_ENERGY_STEPS, for C2FX_LOST_MAX_FRAMES frames. The
// next lost frame flushes: it plays the overlap tail and returns the decoder
// to its start-up state, keeping the noise generator's state and the
// background estimate of spec 7.1, which lost frames never move. Further
// lost frames flush again, which is then silence.

#include "c2fx_internal.h"

int c2fx_lost_take(c2fx_dec_t *st, c2fx_priv_indices *idx)
{
    st->lost_run = (uint8_t)(st->lost_run + 1u);
    if (!st->front.ready || st->lost_run > C2FX_LOST_MAX_FRAMES) {
        return 0;
    }

    /* The masks change nothing in a state the library wrote. They keep a
     * state that something else overwrote inside the tables.
     */
    idx->v_a = st->front.prev_voiced != 0;
    idx->v_b = idx->v_a;
    idx->i = st->prev_idx.i & 127;
    idx->e = st->prev_idx.e & 31;
    for (int j = 0; j < C2FX_PRIV_LSP_ORDER; j++) {
        idx->d[j] = st->prev_idx.d[j] & 31;
    }
    /* D4 guard: energy index steps down per lost frame. */
    if (idx->e >= C2FX_LOST_ENERGY_STEPS) {
        idx->e -= C2FX_LOST_ENERGY_STEPS;
    } else {
        idx->e = 0;
    }
    st->prev_idx = *idx;
    return 1;
}
