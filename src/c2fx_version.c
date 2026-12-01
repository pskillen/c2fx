// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors

#include "c2fx.h"

/* The header's version, unless whoever compiles this file names another
 * (a development build naming its commit, for example).
 */
#ifndef C2FX_VERSION
#define C2FX_VERSION C2FX_VERSION_STRING
#endif

const char *c2fx_version(void)
{
    return C2FX_VERSION;
}
