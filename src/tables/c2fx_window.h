// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors

#ifndef C2FX_WINDOW_H
#define C2FX_WINDOW_H

#include "c2fx_types.h"

/* Symmetric 279-point Hann, Q38, scaled to sum of squares 1/512. */
void c2fx_hann_q38(int32_t half[C2FX_PRIV_ANALYSIS_CENTER + 1]);

#endif
