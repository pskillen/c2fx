// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The c2fx Authors
// c2fx: a fixed-point encoder and decoder for the Codec 2 3200 bit/s mode.
//
// This header is the whole API. docs/integration.md has the figures measured
// on radios; everything a caller must do or may rely on is stated here.

#ifndef C2FX_H
#define C2FX_H

#include <stdint.h>

/* ---------------------------------------------------------------------------
 * The promise, from 1.0.0
 *
 * 1. The frame format never changes: 8 bytes are one Codec 2 3200 frame.
 * 2. The API is exactly the names this header declares, and it is
 *    source-compatible across 1.x: code written against 1.0.0 compiles and
 *    behaves as documented here against every later 1.x.
 * 3. Decoded samples and encoder bits are bit-exact across platforms and
 *    compilers, and across the patch releases of one minor version: the same
 *    frames give the same samples, and the same samples the same frames, in
 *    1.2.0 and 1.2.7, on a Cortex-M4, a CK803S and a PC.
 * 4. A minor release (1.2 to 1.3) may change them, to improve quality. It
 *    then ships new CRCs in vectors/expected_crc.txt and
 *    vectors/expected_enc_crc.txt and says so in CHANGELOG.md.
 * 5. Object sizes do not grow within 1.x: see C2FX_DEC_BYTES below.
 * 6. The DSP seam is covered like the API. A build with -DC2FX_EXTERNAL_DSP
 *    supplies the five functions declared in src/dsp/c2fx_dsp.h; their
 *    names, prototypes and exact rounding do not change within 1.x.
 * 7. The list of source files to compile is in c2fx.mk, by configuration.
 *    Its variable names do not change within 1.x. The lists themselves may
 *    change in a minor release, so take them from that file.
 *
 * Unsuffixed names mean the 3200 bit/s mode, for good. If another mode is
 * ever added it gets suffixed names of its own.
 *
 * The prefixes c2fx_ and C2FX_ are reserved for this library, including the
 * names it does not declare here. Name your own glue with a prefix of your
 * own (not c2fx_port_..., for example).
 *
 * Before 1.0.0 none of this binds: 0.x releases change freely. A release
 * candidate (1.0.0-rc.N) is the freeze on trial. It is meant to bind as
 * 1.0.0 will, but if trial finds a fault the next candidate may change
 * anything here, and its CHANGELOG.md entry says what.
 * ------------------------------------------------------------------------ */

/* The version of this header and of the sources that came with it. */
#define C2FX_VERSION_MAJOR 1
#define C2FX_VERSION_MINOR 0
#define C2FX_VERSION_PATCH 0
#define C2FX_VERSION_STRING "1.0.0-rc.1"

/* One frame of PCM: 160 samples, 20 ms at 8 kHz, int16, mono. */
#define C2FX_FRAME_LEN 160

/* One codec frame: 64 bits, packed into 8 bytes, the first bit sent being
 * the most significant bit of byte 0. Bare frames, no file header.
 */
#define C2FX_BITS_BYTES 8

#ifdef __cplusplus
extern "C" {
#endif

/* The three objects. The caller declares them and passes pointers; their
 * members are private. c2fx_types.h defines them only so that sizeof works,
 * and every other name in it is private: do not use one, and do not include
 * that file yourself.
 *
 * c2fx_dec_t      one per receive stream, kept between calls
 * c2fx_enc_t      one per transmit stream, kept between calls
 * c2fx_scratch_t  working memory for one call; see "Scratch" below
 */
typedef struct c2fx_dec c2fx_dec_t;
typedef union c2fx_scratch c2fx_scratch_t;
#ifndef C2FX_NO_ENCODER
typedef struct c2fx_enc c2fx_enc_t;
#endif

#ifdef __cplusplus
}
#endif

#include "c2fx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Object sizes in bytes, as sizeof gives them on the target.
 *
 * Within 1.x they never exceed these figures, on any target whose int is 32
 * bits (the library does not compile where one would):
 *
 *   c2fx_dec_t        412
 *   c2fx_enc_t       1064
 *   c2fx_scratch_t   5392, or 4504 when built with C2FX_NO_ENCODER
 *
 * and no object needs an alignment above 8. A pool sized and aligned for
 * these holds every 1.x release. They may shrink.
 *
 * Alignment today: the scratch object holds 64-bit integers when the encoder
 * is compiled in, so it needs 8 on Arm and 4 on C-SKY; everything else needs
 * 4. Declare the objects with their types and the compiler gets it right. If
 * you carve them from a byte pool, align to 8.
 */
#define C2FX_DEC_BYTES (sizeof(c2fx_dec_t))
#define C2FX_SCRATCH_BYTES (sizeof(c2fx_scratch_t))
#ifndef C2FX_NO_ENCODER
#define C2FX_ENC_BYTES (sizeof(c2fx_enc_t))
#endif

/* ---------------------------------------------------------------------------
 * Rules for every call
 *
 * - No pointer may be null, except the bits argument of c2fx_decode.
 * - One call at a time per state object and per scratch object. The library
 *   has no locks and no globals; two calls that share an object must not
 *   overlap (two tasks, or a task and an interrupt handler).
 * - Scratch. Every call that takes a scratch object overwrites it and needs
 *   nothing from it afterwards: its contents need not survive between calls
 *   and need not be initialized. So one scratch object can serve an encoder
 *   and a decoder, and any number of streams, as long as their calls do not
 *   overlap.
 * - Stack. A call needs under 512 bytes of stack (about 440 for
 *   c2fx_decode and 425 for c2fx_encode on Cortex-M4). The large buffers
 *   are in the scratch object.
 * - The library uses no heap, no floating point and nothing from libm. At
 *   link time it needs memcpy, memset and memmove, and the compiler's own
 *   64-bit integer helpers where the core lacks the instructions.
 * - C2FX_NO_ENCODER removes the encoder and shrinks the scratch object. It
 *   changes sizeof(c2fx_scratch_t), so define it for every file that
 *   includes this header, or for none: a scratch object declared in a file
 *   built with it is too small for c2fx_encode.
 * - C-SKY with the HI/LO multiply unit (-mdsp): HI and LO are not saved
 *   across a context switch by a typical RTOS port. Put -mdsp on c2fx's own
 *   objects only, and make every c2fx call from one task. docs/integration.md
 *   has the rule in full.
 * ------------------------------------------------------------------------ */

/* The release, for example "1.0.0": C2FX_VERSION_STRING, unless the file
 * c2fx_version.c was compiled with -DC2FX_VERSION="\"...\"", which a
 * development build may do to name a commit. This repository's Makefile does.
 */
const char *c2fx_version(void);

/* ---------------------------------------------------------------------------
 * Decoder
 * ------------------------------------------------------------------------ */

/* Start-up state. Call it before the first c2fx_decode on an object.
 *
 * It sets every byte of the object to zero, and an object that is all zeros
 * (a static one, say) is a valid start-up state without the call.
 *
 * It also forgets the background level the decoder has learned from the
 * stream, which takes up to a second of speech to learn again. Between the
 * transmissions of one channel prefer c2fx_dec_flush, which keeps it.
 */
void c2fx_dec_init(c2fx_dec_t *d);

/* Decode one frame into 160 samples.
 *
 * bits   8 bytes, or NULL when the frame was lost. Any 8 bytes are a valid
 *        frame. Deciding that a frame is bad is the caller's job.
 * pcm    receives C2FX_FRAME_LEN samples, each within -32767 .. +32767.
 *        -32768 is never written.
 *
 * Delay. The decoder is an overlap-add synthesizer: the frame passed to
 * call k is centered on the last sample that call returns, and its second
 * half comes out with call k + 1. So 80 samples (10 ms) of the last frame
 * are still inside the decoder when the stream ends: see c2fx_dec_flush.
 * End to end. With the encoder's delay (below), and each frame decoded as
 * soon as c2fx_encode returns it, the decoded stream lags the encoder's
 * input by 320 samples (40 ms). Blocks of 160 are collected before
 * a call and played after it, so mouth to ear it is 60 ms, plus whatever
 * the transport adds.
 *
 * Lost frames. Counting the NULL calls of one run from 1:
 *   1 to 4   the previous frame again, 3.125 dB quieter each time;
 *   5        the 80 samples still inside the decoder, then 80 zeros;
 *   6 on     zeros.
 * After the fifth the decoder is back in its start-up state, except that it
 * keeps its noise generator's state and the background level. The next good
 * frame fades in as the first frame of a stream does. A NULL before any
 * good frame gives zeros.
 *
 * The same frames give the same samples on every platform (promise 3). The
 * samples of a frame depend on the frames before it, back to the last
 * c2fx_dec_init.
 */
void c2fx_decode(
    c2fx_dec_t *d,
    const uint8_t *bits,
    int16_t pcm[C2FX_FRAME_LEN],
    c2fx_scratch_t *scratch);

/* End of a stream: play out what is still inside the decoder.
 *
 * Writes exactly C2FX_FRAME_LEN samples: the 80 samples (10 ms) that finish
 * the last frame decoded, falling to zero, then 80 zeros. Play all 160 or
 * only the first 80. Without this call the audio of a transmission ends at
 * full level, 10 ms short.
 *
 * Afterwards the decoder is in its start-up state, ready for the next
 * stream, except that it keeps its noise generator's state and the
 * background level it has learned: exactly the state after the fifth lost
 * frame of a run, without the four repeats. So between the transmissions of
 * one channel, call this at the end of each and do not call c2fx_dec_init
 * again.
 *
 * On a decoder with nothing inside (start-up state, or flushed already) it
 * writes 160 zeros. It takes no scratch object.
 */
void c2fx_dec_flush(c2fx_dec_t *d, int16_t pcm[C2FX_FRAME_LEN]);

/* ---------------------------------------------------------------------------
 * Encoder
 * ------------------------------------------------------------------------ */

#ifndef C2FX_NO_ENCODER

/* Start-up state. Call it before the first c2fx_encode of each
 * transmission. It sets every byte of the object to zero, and an object
 * that is all zeros is a valid start-up state without the call.
 */
void c2fx_enc_init(c2fx_enc_t *e);

/* Encode: each call takes 160 samples and returns one 8-byte frame.
 *
 * Delay. The frame returned describes the 160 samples of the call before:
 * the voicing decision looks one frame ahead. Input before the first call
 * counts as zeros.
 *   - The first call after c2fx_enc_init returns a fixed frame that
 *     describes silence, 00 00 09 43 9c e4 21 08. Send it or drop it.
 *   - After the last frame of speech, call once more with 160 zeros and
 *     send what that returns, or the last 20 ms of speech is never sent.
 *
 * pcm may be any int16 values. The same samples since c2fx_enc_init give the
 * same frames on every platform (promise 3).
 */
void c2fx_encode(
    c2fx_enc_t *e,
    const int16_t pcm[C2FX_FRAME_LEN],
    uint8_t bits[C2FX_BITS_BYTES],
    c2fx_scratch_t *scratch);

#endif

#ifdef __cplusplus
}
#endif

#endif
