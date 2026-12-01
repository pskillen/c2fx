// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// A DSP kernel that is nearly right, for `make test-external-dsp`: the
// library's own cosine, one count off on one of its 1024 table intervals.
// A port check that passed with this kernel would be worth nothing, so the
// decoder CRCs computed with it must differ from the committed ones.

#include <stdint.h>

/* src/dsp/c2fx_math.c, compiled with -Dc2fx_cos=c2fx_cos_right. */
int32_t c2fx_cos_right(uint32_t phase);

int32_t c2fx_cos(uint32_t phase);

int32_t c2fx_cos(uint32_t phase)
{
    int32_t right = c2fx_cos_right(phase);

    /* The top 10 bits of the phase select the interval. */
    if ((phase >> 22) == 300u) {
        return right + 1;
    }
    return right;
}
