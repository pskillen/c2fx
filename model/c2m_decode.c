// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors

#include "c2m_decode.h"

#include <stddef.h>

void c2m_decode_init(c2m_decode *st)
{
    st->has_prev = 0;
    st->prev_voiced = 0;
    st->prev_f0_hz = c2m_f0_hz(0);
    st->prev_w0 = c2m_w0_rad(0);
    st->prev_energy_db = 0.0;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        /* Spec 4 start-up: previous LSP i = i*pi/11 rad. */
        st->prev_lsp_hz[j] = (double)j * C2M_FS_HZ / 22.0;
    }
    st->prev_i = 0;
    st->prev_e = 0;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        st->prev_d[j] = 0;
    }
    st->lost_run = 0;
    st->phi1 = 0.0;
    st->rng = C2M_PHASE_SEED;
    st->bg_db = C2M_BG_INIT_DB;
    for (int n = 0; n < C2M_HOP; n++) {
        st->ola[n] = 0.0;
    }
    st->noise_floor = NULL;
    st->noise_floor_user = NULL;
}

static void copy_lsp(const double hz[C2M_LSP_ORDER], double dest[C2M_LSP_ORDER])
{
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        dest[j] = hz[j];
    }
}

void c2m_decode_frame(c2m_decode *st, const c2m_indices *idx, c2m_subframe out[2])
{
    c2m_params cur;

    c2m_dequant(idx, &cur);

    if (!st->has_prev) {
        /* Spec 4 start-up: previous voiced 0, energy index 0; LSPs stay at i*pi/11. */
        st->prev_voiced = 0;
        st->prev_energy_db = 0.0;
        st->prev_f0_hz = cur.f0_hz;
        st->prev_w0 = cur.w0;
    }

#if C2M_VOICING_BIT_PER_SUBFRAME
    /* Spec 3.1: bit 1 voices sub-frame b. Sub-frame a is voiced when bit 0
     * is set and a neighbor is voiced: this frame's sub-frame b or the
     * previous frame's (x22).
     */
    out[0].voiced = idx->v_a && (idx->v_b || st->prev_voiced);
    out[1].voiced = idx->v_b;
    out[0].index = 0;
    out[1].index = 1;
#else
#error "C2M_VOICING_BIT_PER_SUBFRAME is the only voicing rule implemented"
#endif

    out[1].f0_hz = cur.f0_hz;
    out[1].w0 = cur.w0;
    out[1].energy_db = cur.energy_db;
    copy_lsp(cur.lsp_hz, out[1].lsp_hz);
    copy_lsp(cur.lsp_rad, out[1].lsp_rad);

    out[0].energy_db = 0.5 * (st->prev_energy_db + cur.energy_db);
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        out[0].lsp_hz[j] = 0.5 * (st->prev_lsp_hz[j] + cur.lsp_hz[j]);
    }
    c2m_lsp_hz_to_rad(out[0].lsp_hz, out[0].lsp_rad);

#if C2M_W0_COPY_UNLESS_BOTH_VOICED
    /* Spec 4. A voiced sub-frame a takes its pitch from its voiced
     * neighbors: the midpoint of both, or the one there is. Unvoiced, it has
     * 80 harmonics 50 Hz apart whatever the frame carries.
     */
    if (!out[0].voiced) {
        out[0].f0_hz = c2m_f0_hz(0);
        out[0].w0 = c2m_w0_rad(0);
    } else if (!st->prev_voiced) {
        out[0].f0_hz = cur.f0_hz;
        out[0].w0 = cur.w0;
    } else if (!idx->v_b) {
        out[0].f0_hz = st->prev_f0_hz;
        out[0].w0 = st->prev_w0;
    } else {
        out[0].f0_hz = 0.5 * (st->prev_f0_hz + cur.f0_hz);
        out[0].w0 = 0.5 * (st->prev_w0 + cur.w0);
    }
#else
#error "C2M_W0_COPY_UNLESS_BOTH_VOICED is the only unvoiced w0 rule implemented"
#endif

    st->has_prev = 1;
    st->prev_voiced = idx->v_b;
    st->prev_f0_hz = cur.f0_hz;
    st->prev_w0 = cur.w0;
    st->prev_energy_db = cur.energy_db;
    copy_lsp(cur.lsp_hz, st->prev_lsp_hz);
    st->prev_i = idx->i;
    st->prev_e = idx->e;
    for (int j = 0; j < C2M_LSP_ORDER; j++) {
        st->prev_d[j] = idx->d[j];
    }
}
