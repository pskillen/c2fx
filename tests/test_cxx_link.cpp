// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// A C++ consumer: include/c2fx.h compiles as C++ and its functions link
// against the C library (extern "C").

#include "c2fx.h"

#include <cstdio>
#include <cstring>

static c2fx_dec_t dec;
static c2fx_scratch_t scratch;
#ifndef C2FX_NO_ENCODER
static c2fx_enc_t enc;
#endif

int main()
{
    static const uint8_t frame[C2FX_BITS_BYTES] = {0xd6, 0x75, 0xef, 0x7b, 0xde, 0xf7, 0xbd, 0xef};
    int16_t pcm[C2FX_FRAME_LEN];
    bool heard = false;

    c2fx_dec_init(&dec);
    c2fx_decode(&dec, frame, pcm, &scratch);
    c2fx_decode(&dec, frame, pcm, &scratch);
    c2fx_decode(&dec, NULL, pcm, &scratch);
    c2fx_dec_flush(&dec, pcm);
    for (int n = 0; n < C2FX_FRAME_LEN; n++) {
        heard = heard || pcm[n] != 0;
    }
    if (!heard) {
        std::fprintf(stderr, "C++ consumer: the decoder gave no tail\n");
        return 1;
    }
#ifndef C2FX_NO_ENCODER
    {
        static const uint8_t silence[C2FX_BITS_BYTES] = {0x00, 0x00, 0x09, 0x43, 0x9c, 0xe4, 0x21, 0x08};
        uint8_t bits[C2FX_BITS_BYTES];

        std::memset(pcm, 0, sizeof pcm);
        c2fx_enc_init(&enc);
        c2fx_encode(&enc, pcm, bits, &scratch);
        if (std::memcmp(bits, silence, sizeof bits) != 0) {
            std::fprintf(stderr, "C++ consumer: the encoder's first frame is not the documented one\n");
            return 1;
        }
    }
#endif
    std::printf("C++ consumer links: c2fx %s (header %d.%d.%d)\n", c2fx_version(), C2FX_VERSION_MAJOR,
                C2FX_VERSION_MINOR, C2FX_VERSION_PATCH);
    return 0;
}
